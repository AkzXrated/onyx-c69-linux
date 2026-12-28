// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal crash-safe TPS6518x HV power-sequencing & shutoff guard driver
 * for Onyx Boox C69HD (ED060XH7).
 *
 * Owns I2C0 0x68 and GPIOs 46 (wakeup), 47 (pwrgood), 48 (vcom_ctrl),
 * and 99 (v3p3). Exposes an exclusive misc device /dev/tps6518x:
 *   - write "1": run verified TPS6518x HV-on sequence, require
 *                pwrgood == 1 && reg0x0f == 0xfa, arm 5 s max-on timer.
 *   - write "0": run clean HV-off sequence.
 *   - read:      report live active/rev/vcom/reg01/reg0f/pg/timeouts.
 *
 * Guarantees HV shuts off on:
 *   - probe()
 *   - release() (covers normal close, process crash, and SIGKILL)
 *   - 5 s delayed_work hard max-on timeout
 *   - reboot / poweroff (shutdown)
 *   - suspend (pm_ops)
 *   - remove()
 */

#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pm.h>
#include <linux/regulator/consumer.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>

#define TPS6518X_REG_ENABLE		0x01
#define TPS6518X_REG_VCOM1		0x03
#define TPS6518X_REG_UPSEQ0		0x09
#define TPS6518X_REG_UPSEQ1		0x0a
#define TPS6518X_REG_DWNSEQ0		0x0b
#define TPS6518X_REG_DWNSEQ1		0x0c
#define TPS6518X_REG_PG			0x0f
#define TPS6518X_REG_REVID		0x10

#define TPS6518X_EXPECTED_REVID		0x66
#define TPS6518X_EXPECTED_PG		0xfa
#define TPS6518X_MAX_ON_MS		5000
#define TPS6518X_PG_POLL_TRIES		72

struct onyx_tps {
	struct i2c_client *client;
	struct device *dev;
	struct miscdevice miscdev;
	struct gpio_desc *wakeup_gpio;
	struct gpio_desc *pwrgood_gpio;
	struct gpio_desc *vcom_ctrl_gpio;
	struct gpio_desc *v3p3_gpio;
	struct regulator *vdd1v8;
	bool vdd1v8_held;
	struct mutex lock;
	struct delayed_work timeout_work;
	atomic_t opened;
	bool active;
	u8 revid;
	u8 vcom1;
	u32 timeouts;
};

static int tps_wr(struct onyx_tps *tps, u8 reg, u8 val)
{
	int ret = i2c_smbus_write_byte_data(tps->client, reg, val);

	if (ret < 0)
		dev_err(tps->dev, "i2c write reg 0x%02x=0x%02x failed: %d\n",
			reg, val, ret);
	return ret;
}

static int tps_rd(struct onyx_tps *tps, u8 reg, u8 *val)
{
	int ret = i2c_smbus_read_byte_data(tps->client, reg);

	if (ret < 0)
		return ret;
	*val = (u8)ret;
	return 0;
}

static void tps_bus_hold(struct onyx_tps *tps)
{
	if (tps->vdd1v8 && !tps->vdd1v8_held) {
		if (regulator_enable(tps->vdd1v8) == 0) {
			tps->vdd1v8_held = true;
			usleep_range(1000, 2000);
		}
	}
}

static void tps_bus_release(struct onyx_tps *tps)
{
	if (tps->vdd1v8 && tps->vdd1v8_held) {
		regulator_disable(tps->vdd1v8);
		tps->vdd1v8_held = false;
	}
}

static void tps_hv_off_locked(struct onyx_tps *tps, bool force_i2c)
{
	if (!tps->active && !force_i2c)
		return;

	gpiod_set_value_cansleep(tps->vcom_ctrl_gpio, 0);
	gpiod_set_value_cansleep(tps->v3p3_gpio, 0);
	tps_bus_hold(tps);
	gpiod_set_value_cansleep(tps->wakeup_gpio, 1);
	usleep_range(1000, 2000);
	tps_wr(tps, TPS6518X_REG_ENABLE, 0x40);
	msleep(30);
	tps_wr(tps, TPS6518X_REG_ENABLE, 0x00);
	gpiod_set_value_cansleep(tps->wakeup_gpio, 0);
	tps_bus_release(tps);
	tps->active = false;
}

static void tps_hv_off(struct onyx_tps *tps, bool force_i2c)
{
	/* Cancel outside mutex to avoid deadlock if timeout_work is waiting. */
	cancel_delayed_work_sync(&tps->timeout_work);
	mutex_lock(&tps->lock);
	tps_hv_off_locked(tps, force_i2c);
	mutex_unlock(&tps->lock);
}

static int tps_hv_on_locked(struct onyx_tps *tps)
{
	u8 rev = 0, vc = 0, pg = 0;
	int i, ret;

	if (tps->active) {
		/* Refresh max-on timer when already active. */
		mod_delayed_work(system_wq, &tps->timeout_work,
				 msecs_to_jiffies(TPS6518X_MAX_ON_MS));
		return 0;
	}

	gpiod_set_value_cansleep(tps->vcom_ctrl_gpio, 0);
	gpiod_set_value_cansleep(tps->v3p3_gpio, 0);
	tps_bus_hold(tps);
	gpiod_set_value_cansleep(tps->wakeup_gpio, 1);
	msleep(5);

	ret = tps_rd(tps, TPS6518X_REG_REVID, &rev);
	if (ret || rev != TPS6518X_EXPECTED_REVID) {
		dev_err(tps->dev, "unexpected revId 0x%02x (ret=%d)\n", rev, ret);
		goto err_off;
	}
	ret = tps_rd(tps, TPS6518X_REG_VCOM1, &vc);
	if (ret)
		goto err_off;

	tps->revid = rev;
	tps->vcom1 = vc;
	tps->active = true;

	ret = tps_wr(tps, TPS6518X_REG_UPSEQ0, 0xe1);
	if (!ret)
		ret = tps_wr(tps, TPS6518X_REG_UPSEQ1, 0x00);
	if (!ret)
		ret = tps_wr(tps, TPS6518X_REG_DWNSEQ0, 0x1e);
	if (!ret)
		ret = tps_wr(tps, TPS6518X_REG_DWNSEQ1, 0x00);
	if (!ret)
		ret = tps_wr(tps, TPS6518X_REG_ENABLE, 0x20);
	if (ret)
		goto err_off;
	msleep(5);

	gpiod_set_value_cansleep(tps->v3p3_gpio, 1);
	usleep_range(2000, 3000);
	ret = tps_wr(tps, TPS6518X_REG_ENABLE, 0x3f);
	if (ret)
		goto err_off;
	usleep_range(2000, 3000);
	ret = tps_wr(tps, TPS6518X_REG_ENABLE, 0xbf);
	if (ret)
		goto err_off;

	for (i = 0; i < TPS6518X_PG_POLL_TRIES; i++) {
		int gpio_pg;

		usleep_range(1000, 1500);
		gpio_pg = gpiod_get_value_cansleep(tps->pwrgood_gpio);
		if (tps_rd(tps, TPS6518X_REG_PG, &pg) < 0)
			continue;
		if (gpio_pg == 1 && pg == TPS6518X_EXPECTED_PG) {
			gpiod_set_value_cansleep(tps->vcom_ctrl_gpio, 1);
			schedule_delayed_work(&tps->timeout_work,
					      msecs_to_jiffies(TPS6518X_MAX_ON_MS));
			return 0;
		}
	}

	dev_err(tps->dev, "pwrgood timeout (gpio=%d reg0f=0x%02x) — forcing HV off\n",
		gpiod_get_value_cansleep(tps->pwrgood_gpio), pg);
	ret = -ETIMEDOUT;

err_off:
	tps_hv_off_locked(tps, true);
	return ret ? ret : -EIO;
}

static void tps_timeout_work(struct work_struct *work)
{
	struct onyx_tps *tps =
		container_of(to_delayed_work(work), struct onyx_tps, timeout_work);

	mutex_lock(&tps->lock);
	if (tps->active) {
		tps->timeouts++;
		dev_warn(tps->dev, "HV max-on timeout (%u ms) — forcing shutoff\n",
			 TPS6518X_MAX_ON_MS);
		tps_hv_off_locked(tps, true);
	}
	mutex_unlock(&tps->lock);
}

static int tps_open(struct inode *inode, struct file *file)
{
	struct onyx_tps *tps =
		container_of(file->private_data, struct onyx_tps, miscdev);

	if (atomic_cmpxchg(&tps->opened, 0, 1) != 0)
		return -EBUSY;

	file->private_data = tps;
	return 0;
}

static int tps_release(struct inode *inode, struct file *file)
{
	struct onyx_tps *tps = file->private_data;

	/* Unconditional shutoff on close, crash, or SIGKILL. */
	tps_hv_off(tps, true);
	atomic_set(&tps->opened, 0);
	return 0;
}

static ssize_t tps_read(struct file *file, char __user *buf,
			size_t count, loff_t *ppos)
{
	struct onyx_tps *tps = file->private_data;
	u8 reg01 = 0, reg0f = 0;
	int pg, len;
	char out[128];

	mutex_lock(&tps->lock);
	if (!tps->active) {
		tps_bus_hold(tps);
		gpiod_set_value_cansleep(tps->wakeup_gpio, 1);
		usleep_range(1000, 2000);
	}
	tps_rd(tps, TPS6518X_REG_ENABLE, &reg01);
	tps_rd(tps, TPS6518X_REG_PG, &reg0f);
	pg = gpiod_get_value_cansleep(tps->pwrgood_gpio);
	if (!tps->active) {
		gpiod_set_value_cansleep(tps->wakeup_gpio, 0);
		tps_bus_release(tps);
	}

	len = scnprintf(out, sizeof(out),
			"active=%d rev=0x%02x vcom=0x%02x reg01=0x%02x reg0f=0x%02x pg=%d timeouts=%u\n",
			tps->active, tps->revid, tps->vcom1, reg01, reg0f, pg,
			tps->timeouts);
	mutex_unlock(&tps->lock);

	return simple_read_from_buffer(buf, count, ppos, out, len);
}

static ssize_t tps_write(struct file *file, const char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct onyx_tps *tps = file->private_data;
	char kbuf[8];
	size_t n = min(count, sizeof(kbuf) - 1);
	int ret = 0;

	if (copy_from_user(kbuf, buf, n))
		return -EFAULT;
	kbuf[n] = '\0';

	if (kbuf[0] == '1') {
		mutex_lock(&tps->lock);
		ret = tps_hv_on_locked(tps);
		mutex_unlock(&tps->lock);
	} else if (kbuf[0] == '0') {
		tps_hv_off(tps, true);
	} else {
		return -EINVAL;
	}

	return ret ? ret : count;
}

static const struct file_operations tps_fops = {
	.owner = THIS_MODULE,
	.open = tps_open,
	.release = tps_release,
	.read = tps_read,
	.write = tps_write,
	.llseek = default_llseek,
};

static int onyx_tps_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct onyx_tps *tps;
	u8 rev = 0, vc = 0;
	int ret;

	tps = devm_kzalloc(dev, sizeof(*tps), GFP_KERNEL);
	if (!tps)
		return -ENOMEM;

	tps->client = client;
	tps->dev = dev;
	mutex_init(&tps->lock);
	INIT_DELAYED_WORK(&tps->timeout_work, tps_timeout_work);
	atomic_set(&tps->opened, 0);

	tps->wakeup_gpio = devm_gpiod_get(dev, "wakeup", GPIOD_OUT_LOW);
	if (IS_ERR(tps->wakeup_gpio))
		return dev_err_probe(dev, PTR_ERR(tps->wakeup_gpio),
				     "failed to get wakeup gpio\n");
	tps->pwrgood_gpio = devm_gpiod_get(dev, "pwrgood", GPIOD_IN);
	if (IS_ERR(tps->pwrgood_gpio))
		return dev_err_probe(dev, PTR_ERR(tps->pwrgood_gpio),
				     "failed to get pwrgood gpio\n");
	tps->vcom_ctrl_gpio = devm_gpiod_get(dev, "vcom-ctrl", GPIOD_OUT_LOW);
	if (IS_ERR(tps->vcom_ctrl_gpio))
		return dev_err_probe(dev, PTR_ERR(tps->vcom_ctrl_gpio),
				     "failed to get vcom-ctrl gpio\n");
	tps->v3p3_gpio = devm_gpiod_get(dev, "v3p3", GPIOD_OUT_LOW);
	if (IS_ERR(tps->v3p3_gpio))
		return dev_err_probe(dev, PTR_ERR(tps->v3p3_gpio),
				     "failed to get v3p3 gpio\n");

	tps->vdd1v8 = devm_regulator_get_optional(dev, "vdd1v8");
	if (IS_ERR(tps->vdd1v8)) {
		if (PTR_ERR(tps->vdd1v8) == -ENODEV)
			tps->vdd1v8 = NULL;
		else
			return dev_err_probe(dev, PTR_ERR(tps->vdd1v8),
					     "failed to get vdd1v8 regulator\n");
	}

	/* Force HV off and read identity unconditionally at probe. */
	tps_bus_hold(tps);
	gpiod_set_value_cansleep(tps->wakeup_gpio, 1);
	msleep(5);
	ret = tps_rd(tps, TPS6518X_REG_REVID, &rev);
	if (!ret)
		tps_rd(tps, TPS6518X_REG_VCOM1, &vc);
	tps->revid = rev;
	tps->vcom1 = vc;
	tps_hv_off_locked(tps, true);

	if (ret || rev != TPS6518X_EXPECTED_REVID)
		dev_warn(dev, "TPS6518x unexpected revId=0x%02x (ret=%d)\n", rev, ret);

	tps->miscdev.minor = MISC_DYNAMIC_MINOR;
	tps->miscdev.name = "tps6518x";
	tps->miscdev.fops = &tps_fops;
	tps->miscdev.mode = 0600;
	tps->miscdev.parent = dev;

	ret = misc_register(&tps->miscdev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register /dev/tps6518x\n");

	i2c_set_clientdata(client, tps);
	dev_info(dev, "TPS6518x HV guard ready (rev=0x%02x vcom=0x%02x, max_on=%ums, HV OFF)\n",
		 tps->revid, tps->vcom1, TPS6518X_MAX_ON_MS);
	return 0;
}

static void onyx_tps_remove(struct i2c_client *client)
{
	struct onyx_tps *tps = i2c_get_clientdata(client);

	tps_hv_off(tps, true);
	misc_deregister(&tps->miscdev);
}

static void onyx_tps_shutdown(struct i2c_client *client)
{
	struct onyx_tps *tps = i2c_get_clientdata(client);

	tps_hv_off(tps, true);
}

static int onyx_tps_suspend(struct device *dev)
{
	struct onyx_tps *tps = dev_get_drvdata(dev);

	tps_hv_off(tps, true);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(onyx_tps_pm_ops, onyx_tps_suspend, NULL);

static const struct of_device_id onyx_tps_of_match[] = {
	{ .compatible = "onyx,c69-tps6518x" },
	{ }
};
MODULE_DEVICE_TABLE(of, onyx_tps_of_match);

static struct i2c_driver onyx_tps_driver = {
	.driver = {
		.name = "onyx-c69-tps6518x",
		.of_match_table = onyx_tps_of_match,
		.pm = pm_sleep_ptr(&onyx_tps_pm_ops),
	},
	.probe = onyx_tps_probe,
	.remove = onyx_tps_remove,
	.shutdown = onyx_tps_shutdown,
};
module_i2c_driver(onyx_tps_driver);

MODULE_DESCRIPTION("Onyx Boox C69HD TPS6518x crash-safe HV shutoff guard");
MODULE_LICENSE("GPL");
