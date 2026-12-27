// SPDX-License-Identifier: GPL-2.0-only
/*
 * Minimal SMBLite charge-hold & telemetry driver for Onyx Boox C69HD (PM2250).
 *
 * Exposes a read-only power_supply interface backed by PM2250 VADC (adc@3100)
 * plus a writable `charging_enabled` sysfs attribute that toggles SMBLite
 * CHGR_CHARGING_ENABLE_CMD (0x1046 bit 0) while leaving USBIN_CMD_IL (0x1340)
 * untouched so wall power continues feeding VPH_PWR without battery cycling.
 *
 * Verified against stock kernel smblite_lib_chg_disable_vote_callback() and
 * smblite_lib_get_prop_batt_status() on C69_M_STAR.
 */

#include <linux/bits.h>
#include <linux/device.h>
#include <linux/iio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/sysfs.h>

#define SMBLITE_CHGR_TYPE_REG		0x1004
#define SMBLITE_CHGR_SUBTYPE_REG	0x1005
#define SMBLITE_CHGR_STATUS_1_REG	0x1006
#define SMBLITE_CHGR_STATUS_2_REG	0x1007
#define SMBLITE_CHGR_ENABLE_CMD_REG	0x1046
#define SMBLITE_CHGR_ENABLE_BIT		BIT(0)

#define SMBLITE_USB_STATUS_REG		0x1306
#define SMBLITE_USB_CMD_IL_REG		0x1340

#define SMBLITE_CHGR_TYPE_VAL		0x02
#define SMBLITE_CHGR_SUBTYPE_VAL	0xa0
#define SMBLITE_CHGR_STS_MASK		GENMASK(2, 0)

#define SMBLITE_VBUS_ONLINE_UV		3500000

struct onyx_c69_chg {
	struct device *dev;
	struct regmap *regmap;
	struct power_supply *psy;
	struct iio_channel *vbat_chan;
	struct iio_channel *vbus_chan;
	struct iio_channel *temp_chan;
};

static int onyx_c69_chg_read_iio(struct iio_channel *chan, int *val)
{
	int ret;

	if (IS_ERR_OR_NULL(chan))
		return -ENODATA;

	ret = iio_read_channel_processed(chan, val);
	return ret < 0 ? ret : 0;
}

static int onyx_c69_chg_get_online(struct onyx_c69_chg *chg, int *online)
{
	int vbus_uv, ret;
	unsigned int reg;

	ret = onyx_c69_chg_read_iio(chg->vbus_chan, &vbus_uv);
	if (!ret) {
		*online = (vbus_uv > SMBLITE_VBUS_ONLINE_UV) ? 1 : 0;
		return 0;
	}

	ret = regmap_read(chg->regmap, SMBLITE_USB_STATUS_REG, &reg);
	if (ret)
		return ret;

	*online = !!(reg & BIT(0));
	return 0;
}

static int onyx_c69_chg_get_status(struct onyx_c69_chg *chg, int *status)
{
	unsigned int sts1, cmd;
	int online, ret;
	unsigned int chg_sts;

	ret = onyx_c69_chg_get_online(chg, &online);
	if (ret)
		return ret;

	if (!online) {
		*status = POWER_SUPPLY_STATUS_DISCHARGING;
		return 0;
	}

	ret = regmap_read(chg->regmap, SMBLITE_CHGR_ENABLE_CMD_REG, &cmd);
	if (ret)
		return ret;

	if (!(cmd & SMBLITE_CHGR_ENABLE_BIT)) {
		*status = POWER_SUPPLY_STATUS_NOT_CHARGING;
		return 0;
	}

	ret = regmap_read(chg->regmap, SMBLITE_CHGR_STATUS_1_REG, &sts1);
	if (ret)
		return ret;

	chg_sts = sts1 & SMBLITE_CHGR_STS_MASK;
	/* Matches stock smblite_lib_get_prop_batt_status(): */
	if (BIT(chg_sts) & 0x1e)
		*status = POWER_SUPPLY_STATUS_CHARGING;
	else if (BIT(chg_sts) & 0x21)
		*status = POWER_SUPPLY_STATUS_FULL;
	else
		*status = POWER_SUPPLY_STATUS_NOT_CHARGING;

	return 0;
}

static int onyx_c69_chg_get_property(struct power_supply *psy,
				     enum power_supply_property psp,
				     union power_supply_propval *val)
{
	struct onyx_c69_chg *chg = power_supply_get_drvdata(psy);
	int raw, ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		return onyx_c69_chg_get_online(chg, &val->intval);
	case POWER_SUPPLY_PROP_STATUS:
		return onyx_c69_chg_get_status(chg, &val->intval);
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		return onyx_c69_chg_read_iio(chg->vbat_chan, &val->intval);
	case POWER_SUPPLY_PROP_TEMP:
		ret = onyx_c69_chg_read_iio(chg->temp_chan, &raw);
		if (ret)
			return ret;
		/* ADC5 reports m°C; power_supply ABI expects tenths of °C. */
		val->intval = raw / 100;
		return 0;
	default:
		return -EINVAL;
	}
}

static enum power_supply_property onyx_c69_chg_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_TEMP,
};

static ssize_t charging_enabled_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct onyx_c69_chg *chg = power_supply_get_drvdata(psy);
	unsigned int val;
	int ret;

	ret = regmap_read(chg->regmap, SMBLITE_CHGR_ENABLE_CMD_REG, &val);
	if (ret)
		return ret;

	return sysfs_emit(buf, "%d\n", !!(val & SMBLITE_CHGR_ENABLE_BIT));
}

static ssize_t charging_enabled_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t count)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct onyx_c69_chg *chg = power_supply_get_drvdata(psy);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	ret = regmap_update_bits(chg->regmap, SMBLITE_CHGR_ENABLE_CMD_REG,
				 SMBLITE_CHGR_ENABLE_BIT,
				 enable ? SMBLITE_CHGR_ENABLE_BIT : 0);
	if (ret)
		return ret;

	dev_info(chg->dev, "charging_enabled set to %d (0x%04x bit0)\n",
		 enable, SMBLITE_CHGR_ENABLE_CMD_REG);
	power_supply_changed(chg->psy);
	return count;
}
static DEVICE_ATTR_RW(charging_enabled);

static ssize_t charge_status_raw_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct onyx_c69_chg *chg = power_supply_get_drvdata(psy);
	unsigned int s1, s2, cmd, usb_s, usb_il;
	int ret;

	ret = regmap_read(chg->regmap, SMBLITE_CHGR_STATUS_1_REG, &s1);
	if (ret)
		return ret;
	ret = regmap_read(chg->regmap, SMBLITE_CHGR_STATUS_2_REG, &s2);
	if (ret)
		return ret;
	ret = regmap_read(chg->regmap, SMBLITE_CHGR_ENABLE_CMD_REG, &cmd);
	if (ret)
		return ret;
	ret = regmap_read(chg->regmap, SMBLITE_USB_STATUS_REG, &usb_s);
	if (ret)
		return ret;
	ret = regmap_read(chg->regmap, SMBLITE_USB_CMD_IL_REG, &usb_il);
	if (ret)
		return ret;

	return sysfs_emit(buf,
			  "1006=0x%02x 1007=0x%02x 1046=0x%02x 1306=0x%02x 1340=0x%02x\n",
			  s1, s2, cmd, usb_s, usb_il);
}
static DEVICE_ATTR_RO(charge_status_raw);

static struct attribute *onyx_c69_chg_attrs[] = {
	&dev_attr_charging_enabled.attr,
	&dev_attr_charge_status_raw.attr,
	NULL,
};
ATTRIBUTE_GROUPS(onyx_c69_chg);

static const struct power_supply_desc onyx_c69_chg_desc = {
	.name = "onyx-c69-charger",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = onyx_c69_chg_props,
	.num_properties = ARRAY_SIZE(onyx_c69_chg_props),
	.get_property = onyx_c69_chg_get_property,
};

static struct iio_channel *onyx_c69_chg_get_chan(struct device *dev,
						 const char *name)
{
	struct iio_channel *chan;

	chan = devm_iio_channel_get(dev, name);
	if (IS_ERR(chan)) {
		if (PTR_ERR(chan) == -EPROBE_DEFER)
			return chan;
		dev_warn(dev, "optional IIO channel '%s' unavailable: %ld\n",
			 name, PTR_ERR(chan));
		return NULL;
	}
	return chan;
}

static int onyx_c69_chg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct onyx_c69_chg *chg;
	struct power_supply_config psy_cfg = {};
	unsigned int type, subtype, cmd;
	int ret;

	chg = devm_kzalloc(dev, sizeof(*chg), GFP_KERNEL);
	if (!chg)
		return -ENOMEM;

	chg->dev = dev;
	chg->regmap = dev_get_regmap(dev->parent, NULL);
	if (!chg->regmap)
		return dev_err_probe(dev, -ENODEV, "failed to get parent regmap\n");

	ret = regmap_read(chg->regmap, SMBLITE_CHGR_TYPE_REG, &type);
	if (ret)
		return ret;
	ret = regmap_read(chg->regmap, SMBLITE_CHGR_SUBTYPE_REG, &subtype);
	if (ret)
		return ret;
	if (type != SMBLITE_CHGR_TYPE_VAL || subtype != SMBLITE_CHGR_SUBTYPE_VAL)
		return dev_err_probe(dev, -ENODEV,
				     "unexpected SMBLite ID: type=0x%02x subtype=0x%02x\n",
				     type, subtype);

	chg->vbat_chan = onyx_c69_chg_get_chan(dev, "vbat");
	if (IS_ERR(chg->vbat_chan))
		return dev_err_probe(dev, PTR_ERR(chg->vbat_chan), "waiting for vbat ADC\n");
	chg->vbus_chan = onyx_c69_chg_get_chan(dev, "vbus");
	if (IS_ERR(chg->vbus_chan))
		return dev_err_probe(dev, PTR_ERR(chg->vbus_chan), "waiting for vbus ADC\n");
	chg->temp_chan = onyx_c69_chg_get_chan(dev, "temp");
	if (IS_ERR(chg->temp_chan))
		return dev_err_probe(dev, PTR_ERR(chg->temp_chan), "waiting for temp ADC\n");

	psy_cfg.drv_data = chg;
	psy_cfg.fwnode = dev_fwnode(dev);
	psy_cfg.attr_grp = onyx_c69_chg_groups;

	chg->psy = devm_power_supply_register(dev, &onyx_c69_chg_desc, &psy_cfg);
	if (IS_ERR(chg->psy))
		return dev_err_probe(dev, PTR_ERR(chg->psy),
				     "failed to register power_supply\n");

	platform_set_drvdata(pdev, chg);

	ret = regmap_read(chg->regmap, SMBLITE_CHGR_ENABLE_CMD_REG, &cmd);
	if (!ret)
		dev_info(dev, "PM2250 SMBLite ready (0x1046=0x%02x, charging=%d)\n",
			 cmd, !!(cmd & SMBLITE_CHGR_ENABLE_BIT));

	return 0;
}

static const struct of_device_id onyx_c69_chg_of_match[] = {
	{ .compatible = "onyx,c69-smblite-chg" },
	{ }
};
MODULE_DEVICE_TABLE(of, onyx_c69_chg_of_match);

static struct platform_driver onyx_c69_chg_driver = {
	.probe = onyx_c69_chg_probe,
	.driver = {
		.name = "onyx-c69-smblite-chg",
		.of_match_table = onyx_c69_chg_of_match,
	},
};
module_platform_driver(onyx_c69_chg_driver);

MODULE_DESCRIPTION("Onyx Boox C69HD PM2250 SMBLite charge-hold driver");
MODULE_LICENSE("GPL");
