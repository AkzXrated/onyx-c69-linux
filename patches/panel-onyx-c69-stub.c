// SPDX-License-Identifier: GPL-2.0
/*
 * Minimal MIPI-DSI video-mode stub panel driver for Onyx Boox C69HD
 * (C69_M_STAR / Lattice MachXO3-4300 + ED060XH7).
 *
 * Matches DTBO dsi_epdc_cmd:
 *   - 301x769 @ 90 Hz, 2 lanes, RGB888, porches all 2
 *   - NON_BURST_SYNCH_EVENT traffic mode (no SYNC_PULSE / BURST flag)
 *   - Optional reset-gpios (GPIO 82): 1 (10ms) -> 0 (10ms) -> 1 (10ms)
 *   - LP DCS init: [0x3a, 0x07] (stock qcom,mdss-dsi-on-command)
 *
 * SAFETY: Strictly does NOT drive TPS6518x high-voltage rails or GPIOs.
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/workqueue.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>

extern void msm_dsi_host_c69_resync(struct mipi_dsi_host *host);

struct onyx_c69_stub {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *fpga_core_en_gpio;
	struct gpio_desc *fpga_prog_en_gpio;
	struct gpio_desc *fpga_standby_gpio;
	struct gpio_desc *fpga_reset_gpio;
	struct regulator *vdd1v8;
	bool vdd1v8_enabled;
	struct delayed_work resync_work;
};

static void onyx_c69_stub_resync_work(struct work_struct *work)
{
	struct onyx_c69_stub *ctx =
		container_of(to_delayed_work(work), struct onyx_c69_stub, resync_work);

	if (ctx->dsi && ctx->dsi->host)
		msm_dsi_host_c69_resync(ctx->dsi->host);
}

static inline struct onyx_c69_stub *to_onyx_c69_stub(struct drm_panel *panel)
{
	return container_of(panel, struct onyx_c69_stub, panel);
}

static const struct drm_display_mode onyx_c69_stub_mode = {
	/*
	 * v17diag: keep stock h=301+2+2+2=307 and stock 21,413 kHz link/line rate,
	 * raise vertical porches to vfp=20, vpw=2, vbp=20 (vtotal=811, ~86.0 Hz)
	 * so DPU has >24 lines for QCM2290 worst-case prefetch.
	 */
	.clock = (307 * 775 * 90) / 1000,
	.hdisplay = 301,
	.hsync_start = 301 + 2,
	.hsync_end = 301 + 2 + 2,
	.htotal = 301 + 2 + 2 + 2,
	.vdisplay = 769,
	.vsync_start = 769 + 20,
	.vsync_end = 769 + 20 + 2,
	.vtotal = 769 + 20 + 2 + 20,
	.width_mm = 90,
	.height_mm = 122,
	.type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED,
};

static int onyx_c69_stub_prepare(struct drm_panel *panel)
{
	struct onyx_c69_stub *ctx = to_onyx_c69_stub(panel);
	struct device *dev = &ctx->dsi->dev;
	int ret;

	if (ctx->vdd1v8 && !ctx->vdd1v8_enabled) {
		ret = regulator_enable(ctx->vdd1v8);
		if (ret) {
			dev_err(dev, "failed to enable MXO4300 vdd1v8: %d\n", ret);
			return ret;
		}
		ctx->vdd1v8_enabled = true;
		usleep_range(2000, 3000);
	}

	/*
	 * Power up & release MXO4300 FPGA BEFORE DCS [3a 07] and HS video mode!
	 * DTS specifies GPIO_ACTIVE_HIGH so value 1 = physical HIGH (run mode,
	 * matching mxo_power_ctrl / sleep_store verified from stock Image).
	 */
	if (ctx->fpga_core_en_gpio)
		gpiod_set_value_cansleep(ctx->fpga_core_en_gpio, 1);
	if (ctx->fpga_prog_en_gpio)
		dev_info(dev, "MXO4300 prog_en (GPIO 28) input level = %d\n",
			 gpiod_get_value_cansleep(ctx->fpga_prog_en_gpio));
	if (ctx->fpga_standby_gpio)
		gpiod_set_value_cansleep(ctx->fpga_standby_gpio, 1);
	if (ctx->fpga_reset_gpio) {
		gpiod_set_value_cansleep(ctx->fpga_reset_gpio, 0);
		msleep(15);
		gpiod_set_value_cansleep(ctx->fpga_reset_gpio, 1);
		msleep(50);
		dev_info(dev, "MXO4300 FPGA powered & released (50 ms wait) before DCS/HS video\n");
	}

	/* Match qcom,mdss-dsi-reset-sequence = <1 10, 0 10, 1 10> */
	if (ctx->reset_gpio) {
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		msleep(10);
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
		msleep(10);
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		msleep(10);
	}

	/* Match qcom,mdss-dsi-on-command = [15 01 00 00 09 00 02 3a 07] (LP short write) */
	ret = mipi_dsi_dcs_set_pixel_format(ctx->dsi, 0x07);
	if (ret < 0)
		dev_warn(dev, "DCS [3a 07] failed (%d) — continuing\n", ret);
	else
		dev_info(dev, "Sent LP DCS [3a 07] OK\n");
	msleep(9);

	return 0;
}

static int onyx_c69_stub_enable(struct drm_panel *panel)
{
	struct onyx_c69_stub *ctx = to_onyx_c69_stub(panel);

	/* Allow DPU INTF1 and HS video to settle, then resync DSI0 once for MXO4300 */
	schedule_delayed_work(&ctx->resync_work, msecs_to_jiffies(200));
	return 0;
}

static int onyx_c69_stub_disable(struct drm_panel *panel)
{
	struct onyx_c69_stub *ctx = to_onyx_c69_stub(panel);

	cancel_delayed_work_sync(&ctx->resync_work);
	return 0;
}

static int onyx_c69_stub_unprepare(struct drm_panel *panel)
{
	struct onyx_c69_stub *ctx = to_onyx_c69_stub(panel);
	struct device *dev = &ctx->dsi->dev;

	/*
	 * Place MXO4300 FPGA into full low-power sleep/off (matching stock
	 * freeze-disable-core-voltage / mxo_power_ctrl(0)).
	 */
	if (ctx->reset_gpio)
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	if (ctx->fpga_reset_gpio)
		gpiod_set_value_cansleep(ctx->fpga_reset_gpio, 0);
	if (ctx->fpga_standby_gpio)
		gpiod_set_value_cansleep(ctx->fpga_standby_gpio, 0);
	if (ctx->fpga_core_en_gpio)
		gpiod_set_value_cansleep(ctx->fpga_core_en_gpio, 0);
	if (ctx->vdd1v8 && ctx->vdd1v8_enabled) {
		regulator_disable(ctx->vdd1v8);
		ctx->vdd1v8_enabled = false;
	}

	dev_info(dev, "MXO4300 FPGA powered down (idle sleep)\n");
	return 0;
}

static int onyx_c69_stub_get_modes(struct drm_panel *panel,
				   struct drm_connector *connector)
{
	return drm_connector_helper_get_modes_fixed(connector,
						    &onyx_c69_stub_mode);
}

static const struct drm_panel_funcs onyx_c69_stub_funcs = {
	.prepare = onyx_c69_stub_prepare,
	.enable = onyx_c69_stub_enable,
	.disable = onyx_c69_stub_disable,
	.unprepare = onyx_c69_stub_unprepare,
	.get_modes = onyx_c69_stub_get_modes,
};

static int onyx_c69_stub_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct onyx_c69_stub *ctx;
	int ret;

	ctx = devm_drm_panel_alloc(dev, struct onyx_c69_stub, panel,
				   &onyx_c69_stub_funcs,
				   DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	ctx->dsi = dsi;
	INIT_DELAYED_WORK(&ctx->resync_work, onyx_c69_stub_resync_work);
	ctx->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "failed to get reset gpio\n");

	ctx->fpga_core_en_gpio = devm_gpiod_get_optional(dev, "fpga-core-en", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->fpga_core_en_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->fpga_core_en_gpio),
				     "failed to get fpga-core-en gpio\n");
	ctx->fpga_prog_en_gpio = devm_gpiod_get_optional(dev, "fpga-prog-en", GPIOD_IN);
	if (IS_ERR(ctx->fpga_prog_en_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->fpga_prog_en_gpio),
				     "failed to get fpga-prog-en gpio\n");
	ctx->fpga_standby_gpio = devm_gpiod_get_optional(dev, "fpga-standby", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->fpga_standby_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->fpga_standby_gpio),
				     "failed to get fpga-standby gpio\n");
	ctx->fpga_reset_gpio = devm_gpiod_get_optional(dev, "fpga-reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->fpga_reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->fpga_reset_gpio),
				     "failed to get fpga-reset gpio\n");

	ctx->vdd1v8 = devm_regulator_get_optional(dev, "vdd1v8");
	if (IS_ERR(ctx->vdd1v8)) {
		if (PTR_ERR(ctx->vdd1v8) == -ENODEV)
			ctx->vdd1v8 = NULL;
		else
			return dev_err_probe(dev, PTR_ERR(ctx->vdd1v8),
					     "failed to get vdd1v8 regulator\n");
	}

	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 2;
	dsi->format = MIPI_DSI_FMT_RGB888;
	/* v16: VID_CFG0=0x9130 (NON_BURST_SYNCH_EVENT + BLLP_POWER_STOP) with spec 257 Mbps 14nm timings */
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO |
			  MIPI_DSI_MODE_LPM;

	/* Ensure msm_dsi_host_power_on() runs before prepare() so DCS [3a 07] succeeds */
	ctx->panel.prepare_prev_first = true;

	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return dev_err_probe(dev, ret, "failed to attach DSI\n");
	}

	dev_info(dev, "Onyx C69HD stub DSI panel ready (v23: 301x769 v=20/2/20 @ 21413 kHz, MXO4300 sleep/wake, HV OFF)\n");
	return 0;
}

static void onyx_c69_stub_remove(struct mipi_dsi_device *dsi)
{
	struct onyx_c69_stub *ctx = mipi_dsi_get_drvdata(dsi);

	cancel_delayed_work_sync(&ctx->resync_work);
	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id onyx_c69_stub_of_match[] = {
	{ .compatible = "onyx,c69-ed060xh7-stub" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, onyx_c69_stub_of_match);

static struct mipi_dsi_driver onyx_c69_stub_driver = {
	.probe = onyx_c69_stub_probe,
	.remove = onyx_c69_stub_remove,
	.driver = {
		.name = "panel-onyx-c69-stub",
		.of_match_table = onyx_c69_stub_of_match,
	},
};
module_mipi_dsi_driver(onyx_c69_stub_driver);

MODULE_DESCRIPTION("Onyx Boox C69HD (MXO4300) stub DSI video-mode panel");
MODULE_LICENSE("GPL");
