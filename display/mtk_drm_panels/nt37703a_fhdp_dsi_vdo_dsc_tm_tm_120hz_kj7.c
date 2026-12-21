// SPDX-License-Identifier: GPL-2.0
/*
 * NT37703A RAMLESS VDO 120HZ AMOLED Panel Driver for TECNO KJ7
 * Reconstructed from KJ7 stock 5.10 module for source-built 5.10 -> 6.12 port.
 */

#include "kj7_panel_common.h"

#define FRAME_WIDTH       1080
#define FRAME_HEIGHT      2436
#define HFP_120           20
#define HSA_120           8
#define HBP_120           32
#define VFP_120           60
#define VSA_120           2
#define VBP_120           22
#define VFP_60            2580

#define MODE_120_FPS      120
#define MODE_60_FPS       60

static u8 bl_tb0[3] = { 0x51, 0x0c, 0x7d };
static u8 bl_dim[2] = { 0x53, 0x28 };
static unsigned int mapped_level;
static unsigned int g_lcm_fresh_mode = MODE_120_FPS;
static bool g_dim_enable;
static bool g_need_dim_enable;
static bool g_aod_enable;
static unsigned long lcm_unprepare_time;

static const struct LCM_setting_table lcm_initialization_setting[] = {
	{0x2f, 1, {0x01}},
	{0xf0, 5, {0x55, 0xaa, 0x52, 0x08, 0x00}},
	{0x6f, 1, {0x0c}},
	{0xc3, 1, {0x04}},
	{0x6f, 1, {0x0d}},
	{0xd8, 1, {0x02}},
	{0xf0, 5, {0x55, 0xaa, 0x52, 0x08, 0x01}},
	{0x6f, 1, {0x03}},
	{0xc7, 1, {0xc7}},
	{0x6f, 1, {0x05}},
	{0xc7, 2, {0x27, 0x48}},
	{0x6f, 1, {0x09}},
	{0xc7, 1, {0x24}},
	{0xf0, 5, {0x55, 0xaa, 0x52, 0x08, 0x08}},
	{0x6f, 1, {0x0c}},
	{0xbf, 8, {0x10, 0x0c, 0x12, 0x23, 0x2a, 0x30, 0x3c, 0x43}},
	{0x6f, 1, {0x14}},
	{0xbf, 8, {0x04, 0x08, 0x0c, 0x18, 0x18, 0x26, 0x48, 0x30}},
	{0x6f, 1, {0x1c}},
	{0xbf, 8, {0x20, 0x12, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00}},
	{0x6f, 1, {0x24}},
	{0xbf, 8, {0x23, 0x15, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
	{0xf0, 5, {0x55, 0xaa, 0x52, 0x08, 0x00}},
	{0xb2, 1, {0x09}},
	{0x6f, 1, {0x05}},
	{0xb2, 2, {0x10, 0x10}},
	{0x88, 5, {0x01, 0x02, 0x1c, 0x08, 0x98}},
	{0xff, 4, {0xaa, 0x55, 0xa5, 0x80}},
	{0x6f, 1, {0x0b}},
	{0xf5, 1, {0x02}},
	{0x6f, 1, {0x46}},
	{0xf4, 2, {0x07, 0x09}},
	{0x6f, 1, {0x4a}},
	{0xf4, 2, {0x08, 0x0a}},
	{0x6f, 1, {0x56}},
	{0xf4, 2, {0x44, 0x44}},
	{0x6f, 1, {0x18}},
	{0xf4, 1, {0x73}},
	{0x6f, 1, {0x2a}},
	{0xf4, 1, {0x08}},
	{0x6f, 1, {0x32}},
	{0xf2, 1, {0x00}},
	{0xff, 4, {0xaa, 0x55, 0xa5, 0x81}},
	{0x6f, 1, {0x3c}},
	{0xf5, 1, {0x84}},
	{0x17, 1, {0x21}},
	{0x71, 1, {0x10}},
	{0x8d, 8, {0x00, 0x00, 0x04, 0x37, 0x00, 0x00, 0x06, 0xb7}},
	{0x2a, 4, {0x00, 0x00, 0x04, 0x37}},
	{0x2b, 4, {0x00, 0x00, 0x09, 0x83}},
	{0x90, 1, {0x03}},
	{0x6f, 1, {0x01}},
	{0x90, 1, {0x43}},
	{0x91, 18, {0x89, 0x28, 0x00, 0x0c, 0xc2, 0x00, 0x02, 0x0e,
		    0x01, 0x1f, 0x00, 0x07, 0x08, 0xbb, 0x08, 0x7a,
		    0x10, 0xf0}},
	{0x53, 1, {0x20}},
	{0x3b, 16, {0x00, 0x18, 0x00, 0x3c, 0x00, 0x18, 0x00, 0x24,
		    0x00, 0x18, 0x0a, 0x14, 0x00, 0x18, 0x00, 0x3c}},
	{0x6f, 1, {0x10}},
	{0x3b, 4, {0x00, 0x18, 0x00, 0x3c}},
	{0x35, 1, {0x00}},
	{0x5f, 2, {0x00, 0x00}},
	{0x51, 2, {0x00, 0x00}},
	{0x11, 0, {}},
	{REGFLAG_DELAY, 120, {}},
	{0x29, 0, {}},
	{REGFLAG_DELAY, 20, {}},
};
/* Runtime refresh byte at [0].para_list[0] can toggle 0x01/0x02 */
static struct LCM_setting_table lcm_init_dyn[ARRAY_SIZE(lcm_initialization_setting)];

static const struct LCM_setting_table lcm_suspend_setting[] = {
	{0x28, 0, {}},
	{REGFLAG_DELAY, 10, {}},
	{0x10, 0, {}},
	{REGFLAG_DELAY, 100, {}},
};

static const struct LCM_setting_table aod_mode_enter_setting[] = {
	{0x51, 2, {0x01, 0x65}},
};

static struct LCM_setting_table aod_mode_exit_setting[] = {
	{0x51, 2, {0x01, 0x65}},
	{REGFLAG_DELAY, 17, {}},
};

static struct LCM_setting_table hbm_mode_enter_setting[] = {
	{0xf0, 5, {0x55, 0xaa, 0x52, 0x08, 0x08}},
	{0x6f, 1, {0x4a}},
	{0xb8, 6, {0x08, 0x00, 0x0f, 0xff, 0x08, 0x00}},
	{0x2f, 1, {0x03}},
	{0x87, 1, {0x25}},
};

static struct LCM_setting_table hbm_mode_exit_setting[] = {
	{0x87, 1, {0x20}},
	{0x2f, 1, {0x01}},
};

static int lcm_setbacklight_cmdq(void *dsi, dcs_write_gce cb, void *handle,
				 unsigned int level)
{
	if (level > 511)
		level = 511;

	if (level < 256)
		mapped_level = (level * 3197) / 255;
	else
		mapped_level = (level * 898 - 229888) / 255 + 3197;

	bl_tb0[1] = (mapped_level >> 8) & 0x0f;
	bl_tb0[2] = mapped_level & 0xff;

	if (!cb)
		return -1;

	if (mapped_level > 0 && g_aod_enable) {
		pr_info("[LCM] for aod jump %s\n", __func__);
		return 0;
	}

	if (g_need_dim_enable && !g_dim_enable) {
		bl_dim[1] = 0x28;
		cb(dsi, handle, bl_dim, sizeof(bl_dim));
		g_dim_enable = true;
		g_need_dim_enable = (mapped_level != 0);
	} else {
		g_need_dim_enable = true;
	}

	if (mapped_level == 0) {
		bl_dim[1] = 0x20;
		cb(dsi, handle, bl_dim, sizeof(bl_dim));
		g_dim_enable = false;
		g_need_dim_enable = false;
	}

	cb(dsi, handle, bl_tb0, sizeof(bl_tb0));
	pr_info("[LCM] %s level = %d, mapped_level = %d\n",
		__func__, level, mapped_level);
	return 0;
}

extern int set_lcm_wrapper(struct cmdq_pkt *handle,
			   struct mtk_ddic_dsi_msg *cmd_msg, int blocking);

static void kj7_msg_add(struct mtk_ddic_dsi_msg *msg, const u8 *buf, size_t len)
{
	unsigned int i = msg->tx_cmd_num;

	if (i >= MAX_TX_CMD_NUM)
		return;
	msg->type[i] = len == 1 ? 0x05 : (len == 2 ? 0x15 : 0x39);
	msg->tx_buf[i] = buf;
	msg->tx_len[i] = len;
	msg->tx_cmd_num++;
}

static int lcm_set_lcm_backlight_cmdq(struct drm_panel *panel, void *handle,
				      unsigned int level)
{
	struct mtk_ddic_dsi_msg msg;

	memset(&msg, 0, sizeof(msg));

	if (level > 511)
		level = 511;

	if (level < 256)
		mapped_level = (level * 3197) / 255;
	else
		mapped_level = (level * 898 - 229888) / 255 + 3197;

	bl_tb0[1] = (mapped_level >> 8) & 0x0f;
	bl_tb0[2] = mapped_level & 0xff;

	if (mapped_level > 0 && g_aod_enable) {
		pr_info("[LCM] for aod jump %s\n", __func__);
		return 0;
	}

	if (g_need_dim_enable && !g_dim_enable) {
		bl_dim[1] = 0x28;
		kj7_msg_add(&msg, bl_dim, sizeof(bl_dim));
		g_dim_enable = true;
		g_need_dim_enable = (mapped_level != 0);
	} else {
		g_need_dim_enable = true;
	}

	if (mapped_level == 0) {
		bl_dim[1] = 0x20;
		kj7_msg_add(&msg, bl_dim, sizeof(bl_dim));
		g_dim_enable = false;
		g_need_dim_enable = false;
	}

	kj7_msg_add(&msg, bl_tb0, sizeof(bl_tb0));
	pr_info("[LCM] %s level = %d, mapped_level = %d\n",
		__func__, level, mapped_level);
	return set_lcm_wrapper((struct cmdq_pkt *)handle, &msg, 0);
}

static int panel_ext_reset(struct drm_panel *panel, int on)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	pr_info("[LCM] %s status=%d begin\n", __func__, on);
	ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	gpiod_set_value(ctx->reset_gpio, on);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static int __maybe_unused panel_ext_lcm_power_set(struct drm_panel *panel, int on)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	pr_info("[LCM] %s on=%d begin\n", __func__, on);
	if (on) {
		unsigned long delta = jiffies_to_msecs(jiffies) - lcm_unprepare_time;

		if (delta <= 100) {
			unsigned long i;

			for (i = delta; i <= 100; i++)
				mdelay(17);
		}
		ctx->dvdd_gpio = devm_gpiod_get(ctx->dev, "dvdd", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->dvdd_gpio, 1);
		devm_gpiod_put(ctx->dev, ctx->dvdd_gpio);
		udelay(5000);

		ctx->vci_gpio = devm_gpiod_get(ctx->dev, "vci", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->vci_gpio, 1);
		devm_gpiod_put(ctx->dev, ctx->vci_gpio);
		msleep(200);
	} else {
		ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->reset_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->reset_gpio);
		udelay(5000);

		ctx->vci_gpio = devm_gpiod_get(ctx->dev, "vci", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->vci_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->vci_gpio);
		udelay(5000);

		ctx->dvdd_gpio = devm_gpiod_get(ctx->dev, "dvdd", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->dvdd_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->dvdd_gpio);
		udelay(5000);
		lcm_unprepare_time = jiffies_to_msecs(jiffies);
	}
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static unsigned int kj7_rc_buf_thresh[] = {
	896, 1792, 2688, 3584, 4480, 5376, 6272,
	6720, 7168, 7616, 7744, 7872, 8000, 8064,
};
static unsigned int kj7_range_min_qp[] = {
	0, 0, 1, 1, 3, 3, 3, 3, 3, 3, 5, 5, 5, 7, 13,
};
static unsigned int kj7_range_max_qp[] = {
	4, 4, 5, 6, 7, 7, 7, 8, 9, 10, 11, 12, 13, 13, 15,
};
static int kj7_range_bpg_ofs[] = {
	2, 0, 0, -2, -4, -6, -8, -8, -8, -10, -10, -12, -12, -12, -12,
};

static struct mtk_panel_params ext_params_120hz = {
	.change_fps_by_vfp_send_cmd = 1,
	.pll_clk = 450,
	.data_rate = 900,
	.dyn_fps = {
		.dfps_cmd_table[0] = {
			.src_fps = 0,
			.cmd_num = 2,
			.para_list = { 0x2f, 0x01 },
		},
	},
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x24,
		.count = 2,
	},
	.lcm_esd_check_table[1] = {
		.cmd = 0xff,
		.count = 0,
	},
	.ssc_range = 9,
	.physical_width_um = 69840,
	.physical_height_um = 157510,
	.dsc_params = {
		.enable = 1,
		.ver = 17,
		.slice_mode = 1,
		.dsc_cfg = 34,
		.rct_on = 1,
		.bit_per_channel = 8,
		.dsc_line_buf_depth = 9,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = FRAME_HEIGHT,
		.pic_width = FRAME_WIDTH,
		.slice_height = 12,
		.slice_width = 540,
		.chunk_size = 540,
		.xmit_delay = 512,
		.dec_delay = 526,
		.scale_value = 32,
		.increment_interval = 287,
		.decrement_interval = 7,
		.line_bpg_offset = 12,
		.nfl_bpg_offset = 2235,
		.slice_bpg_offset = 2170,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 3,
		.flatness_maxqp = 12,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 11,
		.rc_quant_incr_limit1 = 11,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,
		.ext_pps_cfg = {
			.enable = 1,
			.rc_buf_thresh = kj7_rc_buf_thresh,
			.rc_buf_thresh_count = ARRAY_SIZE(kj7_rc_buf_thresh),
			.range_min_qp = kj7_range_min_qp,
			.range_min_qp_count = ARRAY_SIZE(kj7_range_min_qp),
			.range_max_qp = kj7_range_max_qp,
			.range_max_qp_count = ARRAY_SIZE(kj7_range_max_qp),
			.range_bpg_ofs = kj7_range_bpg_ofs,
			.range_bpg_ofs_count = ARRAY_SIZE(kj7_range_bpg_ofs),
		},
	},
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.lp_perline_en = 1,
};

static struct mtk_panel_params ext_params_60hz = {
	.change_fps_by_vfp_send_cmd = 1,
	.pll_clk = 450,
	.data_rate = 900,
	.dyn_fps = {
		.dfps_cmd_table[0] = {
			.src_fps = 0,
			.cmd_num = 2,
			.para_list = { 0x2f, 0x02 },
		},
	},
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x24,
		.count = 2,
	},
	.lcm_esd_check_table[1] = {
		.cmd = 0xff,
		.count = 0,
	},
	.ssc_range = 9,
	.physical_width_um = 69840,
	.physical_height_um = 157510,
	.dsc_params = {
		.enable = 1,
		.ver = 17,
		.slice_mode = 1,
		.dsc_cfg = 34,
		.rct_on = 1,
		.bit_per_channel = 8,
		.dsc_line_buf_depth = 9,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = FRAME_HEIGHT,
		.pic_width = FRAME_WIDTH,
		.slice_height = 12,
		.slice_width = 540,
		.chunk_size = 540,
		.xmit_delay = 512,
		.dec_delay = 526,
		.scale_value = 32,
		.increment_interval = 287,
		.decrement_interval = 7,
		.line_bpg_offset = 12,
		.nfl_bpg_offset = 2235,
		.slice_bpg_offset = 2170,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 3,
		.flatness_maxqp = 12,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 11,
		.rc_quant_incr_limit1 = 11,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,
		.ext_pps_cfg = {
			.enable = 1,
			.rc_buf_thresh = kj7_rc_buf_thresh,
			.rc_buf_thresh_count = ARRAY_SIZE(kj7_rc_buf_thresh),
			.range_min_qp = kj7_range_min_qp,
			.range_min_qp_count = ARRAY_SIZE(kj7_range_min_qp),
			.range_max_qp = kj7_range_max_qp,
			.range_max_qp_count = ARRAY_SIZE(kj7_range_max_qp),
			.range_bpg_ofs = kj7_range_bpg_ofs,
			.range_bpg_ofs_count = ARRAY_SIZE(kj7_range_bpg_ofs),
		},
	},
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.lp_perline_en = 1,
};

static int mtk_panel_ext_param_set(struct drm_panel *panel,
				   struct drm_connector *connector,
				   unsigned int mode)
{
	struct mtk_panel_ext *ext = find_panel_ext(panel);
	struct drm_display_mode *m = kj7_get_mode_by_id(connector, mode);
	int ret = 0;

	if (!m)
		return 1;

	pr_info("[LCM] %s FPS form %d to %d begin\n",
		__func__, g_lcm_fresh_mode, drm_mode_vrefresh(m));

	if (drm_mode_vrefresh(m) == MODE_60_FPS)
		ext->params = &ext_params_60hz;
	else if (drm_mode_vrefresh(m) == MODE_120_FPS)
		ext->params = &ext_params_120hz;
	else
		ret = 1;

	g_lcm_fresh_mode = drm_mode_vrefresh(m);
	return ret;
}

static int mtk_panel_ext_param_get(struct drm_panel *panel,
				   struct drm_connector *connector,
				   struct mtk_panel_params **ext_param,
				   unsigned int mode)
{
	struct drm_display_mode *m = kj7_get_mode_by_id(connector, mode);

	if (!m)
		return -EINVAL;
	if (drm_mode_vrefresh(m) == MODE_60_FPS)
		*ext_param = &ext_params_60hz;
	else if (drm_mode_vrefresh(m) == MODE_120_FPS)
		*ext_param = &ext_params_120hz;
	else
		return -EINVAL;
	return 0;
}

static int panel_doze_enable(struct drm_panel *panel, void *dsi,
			     dcs_write_gce cb, void *handle)
{
	pr_info("[LCM] %s begin\n", __func__);
	kj7_push_table_cb(dsi, cb, handle, aod_mode_enter_setting,
			  ARRAY_SIZE(aod_mode_enter_setting));
	g_aod_enable = true;
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static int panel_doze_disable(struct drm_panel *panel, void *dsi,
			      dcs_write_gce cb, void *handle)
{
	pr_info("[LCM] %s begin\n", __func__);
	aod_mode_exit_setting[0].para_list[0] = bl_tb0[1];
	aod_mode_exit_setting[0].para_list[1] = bl_tb0[2];
	kj7_push_table_cb(dsi, cb, handle, aod_mode_exit_setting,
			  ARRAY_SIZE(aod_mode_exit_setting));
	g_need_dim_enable = true;
	g_aod_enable = false;
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static void apply_nt37703a_hbm_cfg(bool en)
{
	if (!en) {
		if (g_lcm_fresh_mode == MODE_60_FPS)
			hbm_mode_exit_setting[1].para_list[0] = 0x02;
		else if (g_lcm_fresh_mode == MODE_120_FPS)
			hbm_mode_exit_setting[1].para_list[0] = 0x01;
		return;
	}

	hbm_mode_enter_setting[2].para_list[0] = 0x08;
	hbm_mode_enter_setting[2].para_list[1] = 0x00;
	hbm_mode_enter_setting[2].para_list[4] = 0x08;
	hbm_mode_enter_setting[2].para_list[5] = 0x00;

	if (mapped_level < 464 || g_aod_enable) {
		hbm_mode_enter_setting[2].para_list[4] = 0x00;
		hbm_mode_enter_setting[2].para_list[5] = 0x00;
	} else if (mapped_level <= 1161) {
		unsigned int v = (mapped_level - 463) * 2048 / 698;

		hbm_mode_enter_setting[2].para_list[0] = (v >> 8) & 0xff;
		hbm_mode_enter_setting[2].para_list[1] = v & 0xff;
	} else if (mapped_level > 3197) {
		unsigned int v1 = 2048 - ((mapped_level * 2048 - 6547456) / 898);
		unsigned int v2 = 2048 - ((mapped_level * 33 - 105501) / 898);

		hbm_mode_enter_setting[2].para_list[0] = (v1 >> 8) & 0xff;
		hbm_mode_enter_setting[2].para_list[1] = v1 & 0xff;
		hbm_mode_enter_setting[2].para_list[4] = (v2 >> 8) & 0xff;
		hbm_mode_enter_setting[2].para_list[5] = v2 & 0xff;
	}
}

static int __maybe_unused panel_hbm_set_cmdq_switch(struct drm_panel *panel, void *dsi,
				     dcs_write_gce cb, void *handle, bool en)
{
	pr_info("[LCM] %s FPS=%dHz en=%d, mapped_level=%d, aod=%d\n",
		__func__, g_lcm_fresh_mode, en, mapped_level, g_aod_enable);
	apply_nt37703a_hbm_cfg(en);
	if (en)
		kj7_push_table_cb(dsi, cb, handle, hbm_mode_enter_setting,
				  ARRAY_SIZE(hbm_mode_enter_setting));
	else
		kj7_push_table_cb(dsi, cb, handle, hbm_mode_exit_setting,
				  ARRAY_SIZE(hbm_mode_exit_setting));
	return 0;
}

static int panel_hbm_set_cmdq(struct drm_panel *panel, void *dsi,
			      dcs_write_gce cb, void *handle, bool en)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	if (!cb)
		return -1;
	if (ctx->hbm_en == en)
		return 0;

	pr_info("[LCM] %s FPS=%dHz en=%d, mapped_level=%d, aod=%d\n",
		__func__, g_lcm_fresh_mode, en, mapped_level, g_aod_enable);
	apply_nt37703a_hbm_cfg(en);
	if (en)
		kj7_push_table_cb(dsi, cb, handle, hbm_mode_enter_setting,
				  ARRAY_SIZE(hbm_mode_enter_setting));
	else
		kj7_push_table_cb(dsi, cb, handle, hbm_mode_exit_setting,
				  ARRAY_SIZE(hbm_mode_exit_setting));

	ctx->hbm_en = en;
	ctx->hbm_wait = true;
	return 0;
}

static int panel_hbm_set_lcm_cmdq(struct drm_panel *panel, void *handle, bool en)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);
	struct mtk_ddic_dsi_msg msg;
	u8 cmd_buf[8][16];
	const struct LCM_setting_table *tbl;
	unsigned int i, count;
	int ret;

	if (ctx->hbm_en == en)
		return 0;

	memset(&msg, 0, sizeof(msg));
	apply_nt37703a_hbm_cfg(en);
	tbl = en ? hbm_mode_enter_setting : hbm_mode_exit_setting;
	count = en ? ARRAY_SIZE(hbm_mode_enter_setting) : ARRAY_SIZE(hbm_mode_exit_setting);

	for (i = 0; i < count && i < ARRAY_SIZE(cmd_buf); i++) {
		if (tbl[i].cmd == REGFLAG_DELAY)
			continue;
		cmd_buf[i][0] = tbl[i].cmd;
		if (tbl[i].count > 0)
			memcpy(&cmd_buf[i][1], tbl[i].para_list, tbl[i].count);
		kj7_msg_add(&msg, cmd_buf[i], tbl[i].count + 1);
	}
	if (!en && mapped_level > 0)
		kj7_msg_add(&msg, bl_tb0, sizeof(bl_tb0));

	pr_info("[LCM] %s FPS=%dHz en=%d, mapped_level=%d, aod=%d\n",
		__func__, g_lcm_fresh_mode, en, mapped_level, g_aod_enable);
	ret = set_lcm_wrapper((struct cmdq_pkt *)handle, &msg, 1);
	if (ret == 0) {
		ctx->hbm_en = en;
		ctx->hbm_wait = true;
	} else {
		pr_err("[LCM] %s failed ret=%d\n", __func__, ret);
	}
	return ret;
}

static void panel_hbm_get_state(struct drm_panel *panel, bool *state)
{
	*state = panel_to_kj7_lcm(panel)->hbm_en;
}

static void panel_hbm_get_wait_state(struct drm_panel *panel, bool *wait)
{
	*wait = panel_to_kj7_lcm(panel)->hbm_wait;
}

static bool panel_hbm_set_wait_state(struct drm_panel *panel, bool wait)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);
	bool old = ctx->hbm_wait;

	ctx->hbm_wait = wait;
	return old;
}

static int __maybe_unused tran_ddic_cmd_set_cmdq(struct drm_panel *panel, void *dsi,
				  dcs_write_gce cb, void *handle,
				  unsigned long index)
{
	if (index == 0x800) {
		bl_dim[1] = 0x28;
		cb(dsi, handle, bl_dim, sizeof(bl_dim));
		cmdq_pkt_sleep(handle, CMDQ_US_TO_TICK(17 * 1000), CMDQ_GPR_R03);
		pr_info("%s index=%ld enable ddic dim, fps=%d, aod=%d\n",
			__func__, index, g_lcm_fresh_mode, g_aod_enable);
	} else if (index == 0x400) {
		bl_dim[1] = 0x20;
		cb(dsi, handle, bl_dim, sizeof(bl_dim));
		cmdq_pkt_sleep(handle, CMDQ_US_TO_TICK(17 * 1000), CMDQ_GPR_R03);
		g_dim_enable = false;
		g_need_dim_enable = false;
		pr_info("%s index=%ld disable ddic dim, fps=%d, aod=%d\n",
			__func__, index, g_lcm_fresh_mode, g_aod_enable);
	} else {
		pr_info("%s index=%ld undefined value, fps=%d, aod=%d\n",
			__func__, index, g_lcm_fresh_mode, g_aod_enable);
	}
	return 0;
}

#if IS_ENABLED(CONFIG_USDM_PANEL_BIG_LOCK)
static int kj7_set_panel_lock(struct drm_panel *panel, int lock)
{
	return 0;
}

static int kj7_set_panel_lock_pid(struct drm_panel *panel, int pid)
{
	return 0;
}
#endif

static int kj7_mode_switch(struct drm_panel *panel,
			   struct drm_connector *connector,
			   unsigned int cur_mode, unsigned int dst_mode,
			   enum MTK_PANEL_MODE_SWITCH_STAGE stage)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);
	struct drm_display_mode *m = kj7_get_mode_by_id(connector, dst_mode);
	u8 fps_tb[2] = { 0x2f, 0x01 };

	if (!m || stage != AFTER_DSI_POWERON || !ctx->prepared)
		return 0;

	if (drm_mode_vrefresh(m) == MODE_60_FPS)
		fps_tb[1] = 0x02;
	else if (drm_mode_vrefresh(m) == MODE_120_FPS)
		fps_tb[1] = 0x01;
	else
		return 0;

	pr_info("[LCM] %s switch to %uHz (0x2f 0x%02x)\n",
		__func__, drm_mode_vrefresh(m), fps_tb[1]);
	ctx->error = 0;
	kj7_dsi_write(ctx, fps_tb, sizeof(fps_tb));
	return 0;
}

static struct mtk_panel_funcs ext_funcs = {
#if IS_ENABLED(CONFIG_USDM_PANEL_BIG_LOCK)
	.set_panel_lock = kj7_set_panel_lock,
	.set_panel_lock_pid = kj7_set_panel_lock_pid,
#endif
	.set_backlight_cmdq = lcm_setbacklight_cmdq,
	.set_lcm_backlight_cmdq = lcm_set_lcm_backlight_cmdq,
	.reset = panel_ext_reset,
	.ata_check = kj7_ata_check_0a_9c,
	.ext_param_set = mtk_panel_ext_param_set,
	.ext_param_get = mtk_panel_ext_param_get,
	.mode_switch = kj7_mode_switch,
	.doze_enable = panel_doze_enable,
	.doze_disable = panel_doze_disable,
	.hbm_set_cmdq = panel_hbm_set_cmdq,
	.hbm_set_lcm_cmdq = panel_hbm_set_lcm_cmdq,
	.hbm_get_state = panel_hbm_get_state,
	.hbm_get_wait_state = panel_hbm_get_wait_state,
	.hbm_set_wait_state = panel_hbm_set_wait_state,
};

static int lcm_prepare(struct drm_panel *panel)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	pr_info("[LCM] %s begin\n", __func__);
	if (ctx->prepared)
		return 0;

	pr_info("[LCM] %s begin\n", "lcm_panel_init");
	ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	gpiod_set_value(ctx->reset_gpio, 1);
	udelay(5000);
	gpiod_set_value(ctx->reset_gpio, 0);
	udelay(5000);
	gpiod_set_value(ctx->reset_gpio, 1);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);
	msleep(15);

	memcpy(lcm_init_dyn, lcm_initialization_setting, sizeof(lcm_init_dyn));
	if (g_lcm_fresh_mode == MODE_60_FPS)
		lcm_init_dyn[0].para_list[0] = 0x02;
	else if (g_lcm_fresh_mode == MODE_120_FPS)
		lcm_init_dyn[0].para_list[0] = 0x01;

	kj7_push_table(ctx, lcm_init_dyn, ARRAY_SIZE(lcm_init_dyn));

	if (mapped_level > 0 && ctx->error >= 0)
		kj7_dsi_write(ctx, bl_tb0, sizeof(bl_tb0));

	ctx->error = 0;
	g_dim_enable = false;
	g_need_dim_enable = false;
	pr_info("[LCM] %s end\n", "lcm_panel_init");

	if (ctx->error < 0 && ctx->hbm_en) {
		pr_info("[LCM] %s ctx->prepared=%d, begin\n",
			"lcm_unprepare", ctx->prepared);
		if (!g_aod_enable)
			kj7_push_table(ctx, lcm_suspend_setting,
				       ARRAY_SIZE(lcm_suspend_setting));
		ctx->error = 0;
		ctx->hbm_en = false;
		pr_info("[LCM] %s end\n", "lcm_unprepare");
	}

	ctx->prepared = true;
	pr_info("[LCM] %s end\n", __func__);
	return ctx->error;
}

static int lcm_enable(struct drm_panel *panel)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	if (ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_UNBLANK;
		backlight_update_status(ctx->backlight);
	}
	ctx->enabled = true;
	return 0;
}

static int lcm_disable(struct drm_panel *panel)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	if (!ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_POWERDOWN;
		backlight_update_status(ctx->backlight);
	}
	ctx->enabled = false;
	return 0;
}

static int lcm_unprepare(struct drm_panel *panel)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	if (!ctx->prepared)
		return 0;

	pr_info("[LCM] %s ctx->prepared=%d, begin\n", __func__, ctx->prepared);
	if (!g_aod_enable)
		kj7_push_table(ctx, lcm_suspend_setting,
			       ARRAY_SIZE(lcm_suspend_setting));
	ctx->error = 0;
	ctx->prepared = false;
	ctx->hbm_en = false;
	ctx->hbm_wait = false;
	g_need_dim_enable = false;
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static const struct drm_display_mode switch_mode_120hz = {
	.clock = 344736,
	.hdisplay = FRAME_WIDTH,
	.hsync_start = FRAME_WIDTH + HFP_120,
	.hsync_end = FRAME_WIDTH + HFP_120 + HSA_120,
	.htotal = FRAME_WIDTH + HFP_120 + HSA_120 + HBP_120,
	.vdisplay = FRAME_HEIGHT,
	.vsync_start = FRAME_HEIGHT + VFP_120,
	.vsync_end = FRAME_HEIGHT + VFP_120 + VSA_120,
	.vtotal = FRAME_HEIGHT + VFP_120 + VSA_120 + VBP_120,
};

static const struct drm_display_mode switch_mode_60hz = {
	.clock = 344736,
	.hdisplay = FRAME_WIDTH,
	.hsync_start = FRAME_WIDTH + HFP_120,
	.hsync_end = FRAME_WIDTH + HFP_120 + HSA_120,
	.htotal = FRAME_WIDTH + HFP_120 + HSA_120 + HBP_120,
	.vdisplay = FRAME_HEIGHT,
	.vsync_start = FRAME_HEIGHT + VFP_60,
	.vsync_end = FRAME_HEIGHT + VFP_60 + VSA_120,
	.vtotal = FRAME_HEIGHT + VFP_60 + VSA_120 + VBP_120,
};

static int lcm_get_modes(struct drm_panel *panel,
			 struct drm_connector *connector)
{
	struct drm_display_mode *mode_120, *mode_60;

	pr_info("[LCM] %s begin\n", __func__);

	mode_120 = drm_mode_duplicate(connector->dev, &switch_mode_120hz);
	if (!mode_120)
		return -ENOMEM;
	drm_mode_set_name(mode_120);
	mode_120->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode_120);

	mode_60 = drm_mode_duplicate(connector->dev, &switch_mode_60hz);
	if (!mode_60)
		return -ENOMEM;
	drm_mode_set_name(mode_60);
	mode_60->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode_60);

	connector->display_info.width_mm = 70;
	connector->display_info.height_mm = 158;
	pr_info("[LCM] %s end\n", __func__);
	return 2;
}

static const struct drm_panel_funcs lcm_drm_funcs = {
	.prepare = lcm_prepare,
	.enable = lcm_enable,
	.disable = lcm_disable,
	.unprepare = lcm_unprepare,
	.get_modes = lcm_get_modes,
};

static int lcm_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct device_node *dsi_node, *remote_node = NULL, *endpoint = NULL;
	struct kj7_panel_lcm *ctx;
	struct device_node *backlight;
	int ret;

	pr_info("[LCM] %s begin\n", __func__);
	dsi_node = of_get_parent(dev->of_node);
	if (dsi_node) {
		endpoint = of_graph_get_next_endpoint(dsi_node, NULL);
		if (endpoint) {
			remote_node = of_graph_get_remote_port_parent(endpoint);
			if (!remote_node) {
				pr_info("No panel connected,skip probe lcm\n");
				return -ENODEV;
			}
			pr_info("device node name:%s\n", remote_node->name);
		}
	}
	if (remote_node != dev->of_node) {
		pr_info("%s+ skip probe due to not current lcm\n", __func__);
		return -ENODEV;
	}

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	mipi_dsi_set_drvdata(dsi, ctx);
	ctx->dev = dev;

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
			  MIPI_DSI_MODE_LPM | MIPI_DSI_MODE_NO_EOT_PACKET |
			  MIPI_DSI_CLOCK_NON_CONTINUOUS;

	backlight = of_parse_phandle(dev->of_node, "backlight", 0);
	if (backlight) {
		ctx->backlight = of_find_backlight_by_node(backlight);
		of_node_put(backlight);
		if (!ctx->backlight)
			return -EPROBE_DEFER;
	}

	ctx->dvdd_gpio = devm_gpiod_get(dev, "dvdd", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->dvdd_gpio))
		return PTR_ERR(ctx->dvdd_gpio);
	devm_gpiod_put(dev, ctx->dvdd_gpio);

	ctx->vci_gpio = devm_gpiod_get(dev, "vci", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->vci_gpio))
		return PTR_ERR(ctx->vci_gpio);
	devm_gpiod_put(dev, ctx->vci_gpio);

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio))
		return PTR_ERR(ctx->reset_gpio);
	devm_gpiod_put(dev, ctx->reset_gpio);

	ctx->prepared = true;
	ctx->enabled = true;

	drm_panel_init(&ctx->panel, dev, &lcm_drm_funcs,
		       DRM_MODE_CONNECTOR_DSI);
	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0)
		drm_panel_remove(&ctx->panel);

#if IS_ENABLED(CONFIG_DRM_PANEL_MCD_COMMON)
	ext_params_120hz.drm_panel = &ctx->panel;
	ext_params_60hz.drm_panel = &ctx->panel;
#endif
	ret = mtk_panel_ext_create(dev, &ext_params_120hz, &ext_funcs,
				   &ctx->panel);
	if (ret < 0)
		return ret;

	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static void lcm_remove(struct mipi_dsi_device *dsi)
{
	struct kj7_panel_lcm *ctx = mipi_dsi_get_drvdata(dsi);
	struct mtk_panel_ctx *ext_ctx = find_panel_ctx(&ctx->panel);

	pr_info("[LCM] %s begin\n", __func__);
	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
	mtk_panel_detach(ext_ctx);
	mtk_panel_remove(ext_ctx);
}

static void lcm_shutdown(struct mipi_dsi_device *dsi)
{
	struct kj7_panel_lcm *ctx = mipi_dsi_get_drvdata(dsi);

	pr_info("[LCM] %s begin\n", __func__);
	if (ctx->hbm_wait && ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_POWERDOWN;
		if (ctx->backlight->ops && ctx->backlight->ops->update_status)
			ctx->backlight->ops->update_status(ctx->backlight);
		ctx->hbm_wait = false;
	}
	if (ctx->hbm_en) {
		kj7_push_table(ctx, lcm_suspend_setting,
			       ARRAY_SIZE(lcm_suspend_setting));
		ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->reset_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->reset_gpio);
		udelay(5000);

		ctx->vci_gpio = devm_gpiod_get(ctx->dev, "vci", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->vci_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->vci_gpio);
		udelay(5000);

		ctx->dvdd_gpio = devm_gpiod_get(ctx->dev, "dvdd", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->dvdd_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->dvdd_gpio);
	}
}

static const struct of_device_id lcm_of_match[] = {
	{ .compatible = "nt37703a,fhdp,dsi,vdo,dsc,tm,tm,120hz,kj7" },
	{ }
};
MODULE_DEVICE_TABLE(of, lcm_of_match);

static struct mipi_dsi_driver lcm_driver = {
	.probe = lcm_probe,
	.remove = lcm_remove,
	.shutdown = lcm_shutdown,
	.driver = {
		.name = "nt37703a_fhdp_dsi_vdo_dsc_tm_tm_120hz_kj7",
		.owner = THIS_MODULE,
		.of_match_table = lcm_of_match,
	},
};

module_mipi_dsi_driver(lcm_driver);

MODULE_AUTHOR("baofu.zhang <baofu.zhang@transsion.com>");
MODULE_DESCRIPTION("NT37703A RAMLESS VDO 120HZ AMOLED Panel Driver");
MODULE_LICENSE("GPL v2");
