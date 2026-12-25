// SPDX-License-Identifier: GPL-2.0-only
/* Infinix Note 30 X6833B V908, MT6789 video-mode panels and LCD bias. */
#include <linux/delay.h>
#include <linux/device/driver.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/of_graph.h>
#include <linux/property.h>

#include <drm/drm_connector.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <video/mipi_display.h>

#include "mtk_drm_graphics_base.h"
#include "mtk_panel_ext.h"

/* One length byte per packet. Zero introduces a delay in milliseconds. */
#define WRITE_DSI(...) sizeof((u8[]){ __VA_ARGS__ }), __VA_ARGS__
#define WAIT_MS(ms) 0, (ms)
#define X6833B_MODE(clk, hs, he, ht, vs, ve, vt) { \
	.clock = (clk), .hdisplay = 1080, .vdisplay = 2460, \
	.hsync_start = (hs), .hsync_end = (he), .htotal = (ht), \
	.vsync_start = (vs), .vsync_end = (ve), .vtotal = (vt), \
}
#include "panel-v908.h"

struct x6833b_sequence {
	const u8 *bytes;
	size_t size;
};

#define SEQUENCE(seq) { .bytes = (seq), .size = sizeof(seq) }

struct x6833b_desc {
	struct x6833b_sequence init;
	struct x6833b_sequence suspend;
	const struct drm_display_mode *modes;
	const struct mtk_panel_params *params;
	unsigned int num_modes;
	unsigned long video_flags;
	u8 width_mm, height_mm;
	u8 bias_ms, reset_ms, last_reset_ms, off_ms;
};

static const struct x6833b_desc hx = {
	.init = SEQUENCE(nt36672e_init),
	.suspend = SEQUENCE(nt36672e_suspend),
	.modes = nt36672e_modes,
	.num_modes = ARRAY_SIZE(nt36672e_modes),
	.params = &nt36672e_params,
	.video_flags = MIPI_DSI_MODE_VIDEO_BURST,
	.width_mm = 64, .height_mm = 129,
	.bias_ms = 5, .reset_ms = 10, .last_reset_ms = 10, .off_ms = 101,
};

static const struct x6833b_desc txd = {
	.init = SEQUENCE(ili7807s_init),
	.suspend = SEQUENCE(ili7807s_suspend),
	.modes = ili7807s_modes,
	.num_modes = ARRAY_SIZE(ili7807s_modes),
	.params = &ili7807s_params,
	.video_flags = MIPI_DSI_MODE_VIDEO_SYNC_PULSE,
	.width_mm = 69, .height_mm = 157,
	.bias_ms = 3, .reset_ms = 5, .last_reset_ms = 10,
};

struct x6833b_panel {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	const struct x6833b_desc *desc;
	struct mtk_panel_params *params;
	struct i2c_client *bias;
	struct gpio_desc *reset;
	struct gpio_desc *rails[3];
	unsigned long next_power_on;
};

static inline struct x6833b_panel *to_x6833b(struct drm_panel *panel)
{
	return container_of(panel, struct x6833b_panel, panel);
}

/* The bias chip at 0x3e is separate from the RT4831 gate IC at 0x11. */
static int x6833b_bias_probe(struct i2c_client *client)
{
	if (client->addr != 0x3e || !i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;
	return 0;
}

static const struct of_device_id x6833b_bias_of_match[] = {
	{ .compatible = "infinix,x6833b-lcd-bias" },
	{}
};
MODULE_DEVICE_TABLE(of, x6833b_bias_of_match);

static struct i2c_driver x6833b_bias_driver = {
	.driver = {
		.name = "x6833b-lcd-bias",
		.of_match_table = x6833b_bias_of_match,
	},
	.probe = x6833b_bias_probe,
};

static void x6833b_put_bias(void *supplier)
{
	put_device(supplier);
}

static int x6833b_get_bias(struct x6833b_panel *ctx)
{
	struct device *dev = &ctx->dsi->dev;
	struct device_node *node;
	struct device *supplier;
	int ret;

	node = of_parse_phandle(dev->of_node, "infinix,lcd-bias", 0);
	if (!node || !of_device_is_available(node)) {
		of_node_put(node);
		return -ENODEV;
	}
	supplier = driver_find_device_by_of_node(&x6833b_bias_driver.driver, node);
	of_node_put(node);
	if (!supplier)
		return -EPROBE_DEFER;

	ret = devm_add_action_or_reset(dev, x6833b_put_bias, supplier);
	if (ret)
		return ret;
	if (!device_link_add(dev, supplier, DL_FLAG_AUTOREMOVE_CONSUMER))
		return -EINVAL;
	if (!device_is_bound(supplier))
		return -EPROBE_DEFER;
	ctx->bias = to_i2c_client(supplier);
	return 0;
}

static int x6833b_send(struct x6833b_panel *ctx, const struct x6833b_sequence *seq)
{
	const u8 *p = seq->bytes;
	const u8 *end = p + seq->size;
	ssize_t ret;

	while (p < end) {
		u8 len = *p++;

		if (p == end || len > end - p)
			return -EINVAL;
		if (!len) {
			msleep(*p++);
			continue;
		}
		if (*p < 0xb0)
			ret = mipi_dsi_dcs_write_buffer(ctx->dsi, p, len);
		else
			ret = mipi_dsi_generic_write(ctx->dsi, p, len);
		/* The MT6789 host reports zero on successful writes. */
		if (ret < 0 || (ret && ret != len)) {
			dev_err(ctx->panel.dev, "DSI command %#x failed (%zd)\n", *p, ret);
			return ret < 0 ? ret : -EIO;
		}
		p += len;
	}
	return 0;
}

static void x6833b_delay(unsigned int ms)
{
	usleep_range(ms * 1000, ms * 1000 + 500);
}

static void x6833b_rails_off(struct x6833b_panel *ctx)
{
	int i;

	for (i = ARRAY_SIZE(ctx->rails) - 1; i >= 0; i--) {
		if (gpiod_direction_output(ctx->rails[i], 0))
			dev_err(ctx->panel.dev, "could not disable bias GPIO %d\n", i);
		if (i)
			x6833b_delay(i == 2 ? 1 : ctx->desc->bias_ms);
	}
	ctx->next_power_on = jiffies + msecs_to_jiffies(ctx->desc->off_ms);
}

static int x6833b_power_on(struct x6833b_panel *ctx)
{
	static const u8 bias_regs[][2] = {
		{ 0x00, 0x0f }, { 0x01, 0x0f }, { 0x03, 0x33 }, { 0xff, 0x80 },
	};
	unsigned long now = jiffies;
	unsigned int i;
	int ret;

	if (time_before(now, ctx->next_power_on))
		msleep(jiffies_to_msecs(ctx->next_power_on - now) + 1);
	for (i = 0; i < ARRAY_SIZE(ctx->rails); i++) {
		ret = gpiod_direction_output(ctx->rails[i], 1);
		if (ret)
			return ret;
		if (i != 2)
			x6833b_delay(i ? 1 : ctx->desc->bias_ms);
	}
	for (i = 0; i < ARRAY_SIZE(bias_regs); i++) {
		ret = i2c_master_send(ctx->bias, bias_regs[i], 2);
		if (ret != 2)
			return ret < 0 ? ret : -EIO;
		x6833b_delay(1);
	}
	x6833b_delay(5);
	for (i = 0; i < 4; i++) {
		ret = gpiod_direction_output(ctx->reset, i & 1);
		if (ret)
			return ret;
		x6833b_delay(i == 3 ? ctx->desc->last_reset_ms : ctx->desc->reset_ms);
	}
	return 0;
}

static int x6833b_prepare(struct drm_panel *panel)
{
	struct x6833b_panel *ctx = to_x6833b(panel);
	int ret;

	ret = x6833b_power_on(ctx);
	if (!ret)
		ret = x6833b_send(ctx, &ctx->desc->init);
	if (ret) {
		gpiod_direction_output(ctx->reset, 0);
		x6833b_rails_off(ctx);
	}
	return ret;
}

static int x6833b_unprepare(struct drm_panel *panel)
{
	struct x6833b_panel *ctx = to_x6833b(panel);

	/* Once the rails are down the next prepare must run even after a DSI error. */
	if (x6833b_send(ctx, &ctx->desc->suspend))
		msleep(140);
	x6833b_rails_off(ctx);
	return 0;
}

static int x6833b_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	const struct x6833b_desc *desc = to_x6833b(panel)->desc;
	struct drm_display_mode *mode;
	unsigned int i;

	connector->display_info.width_mm = desc->width_mm;
	connector->display_info.height_mm = desc->height_mm;
	for (i = 0; i < desc->num_modes; i++) {
		mode = drm_mode_duplicate(connector->dev, &desc->modes[i]);
		if (!mode)
			return i ? (int)i : -ENOMEM;
		mode->type = DRM_MODE_TYPE_DRIVER;
		if (!i)
			mode->type |= DRM_MODE_TYPE_PREFERRED;
		drm_mode_set_name(mode);
		drm_mode_probed_add(connector, mode);
	}
	return desc->num_modes;
}

static const struct drm_panel_funcs x6833b_panel_funcs = {
	.prepare = x6833b_prepare,
	.unprepare = x6833b_unprepare,
	.get_modes = x6833b_get_modes,
};

static int x6833b_reset(struct drm_panel *panel, int level)
{
	return gpiod_direction_output(to_x6833b(panel)->reset, !!level);
}

static int x6833b_ata_check(struct drm_panel *panel)
{
	u8 status[3] = {};
	ssize_t ret;

	ret = mipi_dsi_dcs_read(to_x6833b(panel)->dsi, MIPI_DCS_GET_POWER_MODE,
				status, sizeof(status));
	return ret > 0 && status[0] == 0x9c;
}

/* All three modes on each panel share identical link and DSC parameters. */
static int x6833b_param_get(struct drm_panel *panel, struct drm_connector *connector,
			    struct mtk_panel_params **params, unsigned int mode)
{
	struct x6833b_panel *ctx = to_x6833b(panel);

	if (mode >= ctx->desc->num_modes)
		return -EINVAL;
	*params = ctx->params;
	return 0;
}

static int x6833b_param_set(struct drm_panel *panel, struct drm_connector *connector,
			    unsigned int mode)
{
	struct mtk_panel_ext *ext = find_panel_ext(panel);

	if (!ext)
		return -ENODEV;
	return x6833b_param_get(panel, connector, &ext->params, mode);
}

#if IS_ENABLED(CONFIG_USDM_PANEL_BIG_LOCK)
/* MediaTek v1 calls both unconditionally. These panels have no USDM instance. */
static int x6833b_no_usdm_lock(struct drm_panel *panel, int value)
{
	return 0;
}
#endif

static struct mtk_panel_funcs x6833b_ext_funcs = {
	.reset = x6833b_reset,
	.ata_check = x6833b_ata_check,
	.ext_param_get = x6833b_param_get,
	.ext_param_set = x6833b_param_set,
#if IS_ENABLED(CONFIG_USDM_PANEL_BIG_LOCK)
	.set_panel_lock = x6833b_no_usdm_lock,
	.set_panel_lock_pid = x6833b_no_usdm_lock,
#endif
};

static void x6833b_unregister_panel(struct drm_panel *panel)
{
	struct mtk_panel_ctx *ext = find_panel_ctx(panel);

	drm_panel_remove(panel);
	if (ext) {
		mtk_panel_detach(ext);
		mtk_panel_remove(ext);
	}
}

static int x6833b_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct device_node *remote;
	struct x6833b_panel *ctx;
	unsigned int i;
	int ret;

	/* The two SKUs share all four GPIOs. Only the wired endpoint can bind. */
	remote = of_graph_get_remote_node(dsi->host->dev->of_node, 0, 0);
	if (!remote || remote != dev->of_node) {
		of_node_put(remote);
		return -ENODEV;
	}
	of_node_put(remote);

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
	ctx->dsi = dsi;
	ctx->desc = device_get_match_data(dev);
	if (!ctx->desc)
		return -ENODEV;
	ctx->next_power_on = jiffies;
	ret = x6833b_get_bias(ctx);
	if (ret)
		return dev_err_probe(dev, ret, "LCD bias unavailable\n");

	/* Leave the logo intact. The DSI host owns the bootloader handoff. */
	ctx->reset = devm_gpiod_get(dev, "reset", GPIOD_ASIS);
	if (IS_ERR(ctx->reset))
		return dev_err_probe(dev, PTR_ERR(ctx->reset), "reset GPIO\n");
	for (i = 0; i < ARRAY_SIZE(ctx->rails); i++) {
		ctx->rails[i] = devm_gpiod_get_index(dev, "bias", i, GPIOD_ASIS);
		if (IS_ERR(ctx->rails[i]))
			return dev_err_probe(dev, PTR_ERR(ctx->rails[i]), "bias GPIO %u\n", i);
	}
	ctx->params = devm_kmemdup(dev, ctx->desc->params, sizeof(*ctx->params), GFP_KERNEL);
	if (!ctx->params)
		return -ENOMEM;
#if IS_ENABLED(CONFIG_DRM_PANEL_MCD_COMMON)
	ctx->params->drm_panel = &ctx->panel;
#endif
	mipi_dsi_set_drvdata(dsi, ctx);
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	/* v1 sends the prepare sequence before the high-speed clock is running. */
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_LPM | ctx->desc->video_flags;
	drm_panel_init(&ctx->panel, dev, &x6833b_panel_funcs, DRM_MODE_CONNECTOR_DSI);
	ret = mtk_panel_ext_create(dev, ctx->params, &x6833b_ext_funcs, &ctx->panel);
	if (ret)
		return ret;
	drm_panel_add(&ctx->panel);
	ret = mipi_dsi_attach(dsi);
	if (ret)
		x6833b_unregister_panel(&ctx->panel);
	return ret;
}

static void x6833b_shutdown(struct mipi_dsi_device *dsi)
{
	struct x6833b_panel *ctx = mipi_dsi_get_drvdata(dsi);

	if (ctx->panel.enabled)
		drm_panel_disable(&ctx->panel);
	if (ctx->panel.prepared)
		drm_panel_unprepare(&ctx->panel);
}

static void x6833b_remove(struct mipi_dsi_device *dsi)
{
	struct x6833b_panel *ctx = mipi_dsi_get_drvdata(dsi);

	x6833b_shutdown(dsi);
	mipi_dsi_detach(dsi);
	x6833b_unregister_panel(&ctx->panel);
}

static const struct of_device_id x6833b_panel_of_match[] = {
	{ .compatible = "nt36672e,fhdp,dsi,vdo,hx,hx,120hz,x6833b", .data = &hx },
	{ .compatible = "ili7807s,fhdp,dsi,vdo,txd,boe,120hz,x6833b", .data = &txd },
	{}
};
MODULE_DEVICE_TABLE(of, x6833b_panel_of_match);

static struct mipi_dsi_driver x6833b_panel_driver = {
	.driver = {
		.name = "panel-x6833b",
		.of_match_table = x6833b_panel_of_match,
	},
	.probe = x6833b_probe,
	.remove = x6833b_remove,
	.shutdown = x6833b_shutdown,
};

static int __init x6833b_init(void)
{
	int ret;

	ret = i2c_add_driver(&x6833b_bias_driver);
	if (ret)
		return ret;
	ret = mipi_dsi_driver_register(&x6833b_panel_driver);
	if (ret)
		i2c_del_driver(&x6833b_bias_driver);
	return ret;
}
module_init(x6833b_init);

static void __exit x6833b_exit(void)
{
	mipi_dsi_driver_unregister(&x6833b_panel_driver);
	i2c_del_driver(&x6833b_bias_driver);
}
module_exit(x6833b_exit);

MODULE_DESCRIPTION("Infinix X6833B NT36672E and ILI7807S DSI panels");
MODULE_LICENSE("GPL v2");
