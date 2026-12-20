// SPDX-License-Identifier: GPL-2.0
/*
 * RM69220 RAMLESS VDO 120HZ AMOLED Panel Driver for TECNO KJ7
 * Reconstructed from KJ7 stock 5.10 module for source-built 5.10 -> 6.12 port.
 */

#include "kj7_panel_common.h"

#define FRAME_WIDTH       1080
#define FRAME_HEIGHT      2436
#define HFP_120           36
#define HSA_120           4
#define HBP_120           36
#define VFP_120           64
#define VSA_120           4
#define VBP_120           16
#define VFP_60            2584

#define MODE_120_FPS      120
#define MODE_60_FPS       60

static u8 bl_tb0[3] = { 0x51, 0x0c, 0xf3 };
static u8 bl_dim[2] = { 0x53, 0x28 };
static const u8 switch_page[2] = { 0xfe, 0x00 };
static unsigned int input_brightness;
static unsigned int mapped_level;
static unsigned int g_lcm_fresh_mode;
static bool g_dim_enable;
static bool g_need_dim_enable;
static bool g_aod_enable;
static unsigned long lcm_unprepare_time;

static const u32 brightness_mapped_to_alpha[256][2] = {
	{0, 0}, {10, 28}, {14, 7}, {17, 12}, {19, 26}, {21, 18}, {23, 4}, {24, 25},
	{26, 9}, {27, 25}, {29, 11}, {30, 27}, {32, 4}, {33, 10}, {34, 16}, {35, 20},
	{36, 22}, {37, 23}, {38, 23}, {39, 22}, {40, 22}, {41, 18}, {42, 16}, {43, 10},
	{44, 0}, {44, 25}, {45, 16}, {46, 6}, {46, 28}, {47, 16}, {48, 10}, {49, 2},
	{49, 26}, {50, 18}, {51, 8}, {52, 0}, {52, 22}, {53, 15}, {53, 29}, {54, 11},
	{54, 25}, {55, 7}, {55, 21}, {56, 4}, {56, 20}, {57, 3}, {57, 16}, {58, 0},
	{58, 14}, {58, 28}, {59, 12}, {59, 26}, {60, 10}, {60, 22}, {61, 6}, {61, 20},
	{62, 2}, {62, 16}, {63, 0}, {63, 15}, {64, 0}, {64, 16}, {65, 0}, {65, 16},
	{66, 0}, {66, 16}, {67, 2}, {67, 18}, {68, 2}, {68, 18}, {69, 2}, {69, 18},
	{70, 2}, {70, 18}, {71, 2}, {71, 18}, {72, 5}, {72, 23}, {73, 7}, {73, 23},
	{74, 7}, {74, 24}, {75, 7}, {75, 25}, {76, 9}, {76, 27}, {77, 10}, {77, 27},
	{78, 11}, {78, 28}, {79, 12}, {80, 0}, {80, 16}, {81, 3}, {81, 7}, {81, 20},
	{81, 27}, {82, 5}, {82, 16}, {82, 24}, {83, 0}, {83, 7}, {83, 16}, {83, 23},
	{84, 0}, {84, 10}, {84, 20}, {84, 27}, {85, 2}, {85, 11}, {85, 18}, {85, 28},
	{86, 4}, {86, 13}, {86, 21}, {86, 30}, {87, 12}, {87, 21}, {87, 30}, {88, 8},
	{88, 16}, {88, 23}, {89, 1}, {89, 9}, {89, 17}, {89, 25}, {90, 2}, {90, 10},
	{90, 19}, {90, 28}, {91, 4}, {91, 13}, {91, 20}, {91, 30}, {92, 5}, {92, 15},
	{92, 22}, {93, 0}, {93, 8}, {93, 17}, {93, 31}, {94, 8}, {94, 16}, {94, 23},
	{95, 0}, {95, 9}, {95, 19}, {95, 26}, {96, 4}, {96, 14}, {96, 22}, {97, 0},
	{97, 8}, {97, 19}, {97, 28}, {98, 3}, {98, 14}, {98, 23}, {99, 0}, {99, 8},
	{99, 18}, {99, 26}, {100, 4}, {100, 18}, {100, 27}, {101, 6}, {101, 16}, {101, 24},
	{102, 1}, {102, 11}, {102, 20}, {102, 28}, {103, 6}, {103, 16}, {103, 24}, {104, 2},
	{104, 11}, {104, 20}, {104, 30}, {105, 6}, {105, 15}, {105, 24}, {106, 1}, {106, 11},
	{106, 20}, {106, 28}, {107, 12}, {107, 22}, {107, 31}, {108, 8}, {108, 17}, {108, 25},
	{109, 2}, {109, 13}, {109, 21}, {109, 31}, {110, 7}, {110, 16}, {110, 24}, {111, 2},
	{111, 11}, {111, 20}, {111, 30}, {112, 7}, {112, 17}, {112, 26}, {113, 4}, {113, 12},
	{113, 22}, {114, 6}, {114, 16}, {114, 24}, {115, 3}, {115, 12}, {115, 20}, {115, 30},
	{116, 8}, {116, 18}, {116, 26}, {117, 3}, {117, 13}, {117, 23}, {118, 0}, {118, 9},
	{118, 18}, {118, 27}, {119, 5}, {119, 14}, {119, 24}, {120, 2}, {120, 12}, {120, 20},
	{121, 7}, {121, 17}, {121, 25}, {122, 2}, {122, 12}, {122, 21}, {122, 30}, {123, 8},
	{123, 17}, {123, 25}, {124, 4}, {124, 14}, {124, 23}, {125, 1}, {125, 11}, {125, 20},
	{125, 31}, {126, 8}, {126, 17}, {126, 28}, {127, 5}, {127, 16}, {127, 23}, {127, 31},
};

static const struct LCM_setting_table lcm_initialization_setting[] = {
	{0xfe, 1, {0x00}},
	{0x2f, 1, {0x05}},
	{0xfe, 1, {0x70}},
	{0x0d, 1, {0x33}},
	{0xfe, 1, {0x70}},
	{0x0e, 1, {0x03}},
	{0xfe, 1, {0x00}},
	{0x53, 1, {0x20}},
	{0xfe, 1, {0x6d}},
	{0x90, 1, {0x80}},
	{0xfe, 1, {0x40}},
	{0xbb, 1, {0x1f}},
	{0xfe, 1, {0x16}},
	{0x35, 1, {0x00}},
	{0x0d, 1, {0x00}},
	{0x0e, 1, {0x05}},
	{0x0f, 1, {0x06}},
	{0x10, 1, {0x07}},
	{0x11, 1, {0x08}},
	{0x12, 1, {0x09}},
	{0x13, 1, {0x0a}},
	{0x14, 1, {0x0a}},
	{0x15, 1, {0x0b}},
	{0x16, 1, {0x0b}},
	{0x17, 1, {0x0c}},
	{0x18, 1, {0x0d}},
	{0x19, 1, {0x0e}},
	{0x1a, 1, {0x10}},
	{0x1b, 1, {0x11}},
	{0x1c, 1, {0x12}},
	{0x1d, 1, {0x14}},
	{0x1e, 1, {0x15}},
	{0x1f, 1, {0x16}},
	{0x20, 1, {0x17}},
	{0x21, 1, {0x18}},
	{0x22, 1, {0x18}},
	{0x23, 1, {0x1b}},
	{0x24, 1, {0x1e}},
	{0x25, 1, {0x1f}},
	{0xfe, 1, {0x6d}},
	{0x96, 1, {0x03}},
	{0xfe, 1, {0x53}},
	{0xd9, 1, {0x00}},
	{0xfe, 1, {0x42}},
	{0xa2, 1, {0x27}},
	{0x96, 1, {0x0a}},
	{0x82, 1, {0xe6}},
	{0x83, 1, {0xcc}},
	{0x87, 1, {0x60}},
	{0x1b, 1, {0x10}},
	{0xfe, 1, {0x70}},
	{0x29, 1, {0x01}},
	{0x20, 1, {0x62}},
	{0x1b, 1, {0x03}},
	{0xfe, 1, {0x9c}},
	{0x00, 1, {0x13}},
	{0x34, 1, {0x13}},
	{0xa0, 1, {0x13}},
	{0xfe, 1, {0x4a}},
	{0x01, 1, {0x3c}},
	{0x21, 1, {0x83}},
	{0x22, 1, {0x00}},
	{0x23, 1, {0x01}},
	{0x24, 1, {0x7b}},
	{0x25, 1, {0x4a}},
	{0x26, 1, {0x0a}},
	{0x27, 1, {0x83}},
	{0x28, 1, {0x00}},
	{0x29, 1, {0x00}},
	{0x2a, 1, {0x85}},
	{0x2b, 1, {0x4a}},
	{0x2d, 1, {0x0d}},
	{0x7b, 1, {0xfe}},
	{0x7c, 1, {0x9a}},
	{0x7d, 1, {0x58}},
	{0x7e, 1, {0x00}},
	{0x7f, 1, {0xfe}},
	{0x80, 1, {0x9b}},
	{0x81, 1, {0x22}},
	{0x82, 1, {0x41}},
	{0x83, 1, {0xfe}},
	{0x84, 1, {0x00}},
	{0x85, 1, {0xff}},
	{0x86, 1, {0x01}},
	{0x87, 1, {0x02}},
	{0x88, 1, {0xfe}},
	{0x89, 1, {0x9a}},
	{0x8a, 1, {0x58}},
	{0x8b, 1, {0x40}},
	{0x8c, 1, {0xfe}},
	{0x8d, 1, {0x9b}},
	{0x8e, 1, {0x22}},
	{0x8f, 1, {0x11}},
	{0x90, 1, {0xfe}},
	{0x91, 1, {0x00}},
	{0xfe, 1, {0xa0}},
	{0x7c, 1, {0x01}},
	{0xfe, 1, {0xb0}},
	{0x58, 1, {0x60}},
	{0xfe, 1, {0x00}},
	{0xfa, 1, {0x01}},
	{0xc1, 1, {0x03}},
	{0xc2, 1, {0x03}},
	{0x35, 1, {0x00}},
	{0x51, 2, {0x00, 0x00}},
	{0x11, 0, {}},
	{REGFLAG_DELAY, 120, {}},
	{0x29, 0, {}},
	{REGFLAG_DELAY, 20, {}},
};
static struct LCM_setting_table lcm_init_dyn[ARRAY_SIZE(lcm_initialization_setting)];

static const struct LCM_setting_table lcm_suspend_setting[] = {
	{0x28, 0, {}},
	{REGFLAG_DELAY, 10, {}},
	{0x10, 0, {}},
	{REGFLAG_DELAY, 100, {}},
};

static const struct LCM_setting_table aod_mode_enter_setting[] = {
	{0xfe, 1, {0x00}},
	{0x51, 2, {0x01, 0x6a}},
};

static struct LCM_setting_table aod_mode_exit_setting[] = {
	{0xfe, 1, {0x00}},
	{0x51, 2, {0x01, 0x6a}},
	{REGFLAG_DELAY, 17, {}},
};

static struct LCM_setting_table hbm_mode_enter_setting[] = {
	{0xfe, 1, {0x00}},
	{0x83, 3, {0x01, 0x7f, 0x1f}},
};

static const struct LCM_setting_table hbm_mode_exit_setting[] = {
	{0xfe, 1, {0x00}},
	{0x83, 1, {0x00}},
};

static int lcm_setbacklight_cmdq(void *dsi, dcs_write_gce cb, void *handle,
				 unsigned int level)
{
	if (level > 511)
		level = 511;
	input_brightness = level;

	if (level < 256)
		mapped_level = level * 13;
	else
		mapped_level = (level * 780 - 199680) / 255 + 3315;

	bl_tb0[1] = (mapped_level >> 8) & 0x0f;
	bl_tb0[2] = mapped_level & 0xff;

	if (!cb)
		return -1;

	if (mapped_level > 0 && g_aod_enable) {
		pr_info("[LCM] for aod jump %s\n", __func__);
		return 0;
	}

	cb(dsi, handle, switch_page, sizeof(switch_page));

	if (g_need_dim_enable && !g_dim_enable) {
		bl_dim[1] = 0x28;
		cb(dsi, handle, bl_dim, sizeof(bl_dim));
		g_dim_enable = true;
	}
	g_need_dim_enable = true;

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
	input_brightness = level;

	if (level < 256)
		mapped_level = level * 13;
	else
		mapped_level = (level * 780 - 199680) / 255 + 3315;

	bl_tb0[1] = (mapped_level >> 8) & 0x0f;
	bl_tb0[2] = mapped_level & 0xff;

	if (mapped_level > 0 && g_aod_enable) {
		pr_info("[LCM] for aod jump %s\n", __func__);
		return 0;
	}

	kj7_msg_add(&msg, switch_page, sizeof(switch_page));

	if (g_need_dim_enable && !g_dim_enable) {
		bl_dim[1] = 0x28;
		kj7_msg_add(&msg, bl_dim, sizeof(bl_dim));
		g_dim_enable = true;
	}
	g_need_dim_enable = true;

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

	pr_info("[LCM] %s\n", __func__);
	ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	gpiod_set_value(ctx->reset_gpio, on);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);
	return 0;
}

static int __maybe_unused panel_ext_lcm_power_set(struct drm_panel *panel, int on)
{
	struct kj7_panel_lcm *ctx = panel_to_kj7_lcm(panel);

	pr_info("[LCM] %s on=%d begin\n", __func__, on);
	if (on) {
		unsigned long delta = jiffies_to_msecs(jiffies) - lcm_unprepare_time;

		if (delta <= 6) {
			unsigned long i;

			for (i = delta; i <= 6; i++)
				mdelay(17);
		}
		ctx->vci_gpio = devm_gpiod_get(ctx->dev, "vci", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->vci_gpio, 1);
		devm_gpiod_put(ctx->dev, ctx->vci_gpio);
		udelay(12000);

		ctx->dvdd_gpio = devm_gpiod_get(ctx->dev, "dvdd", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->dvdd_gpio, 1);
		devm_gpiod_put(ctx->dev, ctx->dvdd_gpio);
		udelay(12000);
	} else {
		ctx->dvdd_gpio = devm_gpiod_get(ctx->dev, "dvdd", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->dvdd_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->dvdd_gpio);
		udelay(12000);

		ctx->vci_gpio = devm_gpiod_get(ctx->dev, "vci", GPIOD_OUT_HIGH);
		gpiod_set_value(ctx->vci_gpio, 0);
		devm_gpiod_put(ctx->dev, ctx->vci_gpio);
		udelay(12000);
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
	.pll_clk = 465,
	.data_rate = 930,
	.dyn_fps = {
		.dfps_cmd_table[0] = {
			.src_fps = 0,
			.cmd_num = 2,
			.para_list = { 0xfe, 0x00 },
		},
		.dfps_cmd_table[1] = {
			.src_fps = 0,
			.cmd_num = 2,
			.para_list = { 0x2f, 0x05 },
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
	.physical_width_um = 69480,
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
	.pll_clk = 465,
	.data_rate = 930,
	.dyn_fps = {
		.dfps_cmd_table[0] = {
			.src_fps = 0,
			.cmd_num = 2,
			.para_list = { 0xfe, 0x00 },
		},
		.dfps_cmd_table[1] = {
			.src_fps = 0,
			.cmd_num = 2,
			.para_list = { 0x2f, 0x06 },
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
	.physical_width_um = 69480,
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
	aod_mode_exit_setting[1].para_list[0] = bl_tb0[1];
	aod_mode_exit_setting[1].para_list[1] = bl_tb0[2];
	kj7_push_table_cb(dsi, cb, handle, aod_mode_exit_setting,
			  ARRAY_SIZE(aod_mode_exit_setting));
	g_need_dim_enable = true;
	g_aod_enable = false;
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static void apply_rm69220_hbm(void *dsi, dcs_write_gce cb, void *handle, bool en)
{
	cb(dsi, handle, switch_page, sizeof(switch_page));
	bl_dim[1] = 0x20;
	cb(dsi, handle, bl_dim, sizeof(bl_dim));

	if (en) {
		if (g_aod_enable) {
			hbm_mode_enter_setting[1].para_list[1] = 0x2e;
			hbm_mode_enter_setting[1].para_list[2] = 0x19;
		} else if (input_brightness >= 256) {
			hbm_mode_enter_setting[1].para_list[1] = 0x7f;
			hbm_mode_enter_setting[1].para_list[2] = 0x1f;
		} else {
			hbm_mode_enter_setting[1].para_list[1] =
				brightness_mapped_to_alpha[input_brightness][0];
			hbm_mode_enter_setting[1].para_list[2] =
				brightness_mapped_to_alpha[input_brightness][1];
		}
		kj7_push_table_cb(dsi, cb, handle, hbm_mode_enter_setting,
				  ARRAY_SIZE(hbm_mode_enter_setting));
	} else {
		kj7_push_table_cb(dsi, cb, handle, hbm_mode_exit_setting,
				  ARRAY_SIZE(hbm_mode_exit_setting));
	}

	g_dim_enable = false;
	g_need_dim_enable = true;
}

static int __maybe_unused panel_hbm_set_cmdq_switch(struct drm_panel *panel, void *dsi,
				     dcs_write_gce cb, void *handle, bool en)
{
	pr_info("[LCM] %s FPS=%dHz en=%d, mapped_level=%d, aod=%d\n",
		__func__, g_lcm_fresh_mode, en, mapped_level, g_aod_enable);
	apply_rm69220_hbm(dsi, cb, handle, en);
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
	apply_rm69220_hbm(dsi, cb, handle, en);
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
	kj7_msg_add(&msg, switch_page, sizeof(switch_page));
	bl_dim[1] = 0x20;
	kj7_msg_add(&msg, bl_dim, sizeof(bl_dim));

	if (en) {
		if (g_aod_enable) {
			hbm_mode_enter_setting[1].para_list[1] = 0x2e;
			hbm_mode_enter_setting[1].para_list[2] = 0x19;
		} else if (input_brightness >= 256) {
			hbm_mode_enter_setting[1].para_list[1] = 0x7f;
			hbm_mode_enter_setting[1].para_list[2] = 0x1f;
		} else {
			hbm_mode_enter_setting[1].para_list[1] =
				brightness_mapped_to_alpha[input_brightness][0];
			hbm_mode_enter_setting[1].para_list[2] =
				brightness_mapped_to_alpha[input_brightness][1];
		}
		tbl = hbm_mode_enter_setting;
		count = ARRAY_SIZE(hbm_mode_enter_setting);
	} else {
		tbl = hbm_mode_exit_setting;
		count = ARRAY_SIZE(hbm_mode_exit_setting);
	}

	for (i = 0; i < count && i < ARRAY_SIZE(cmd_buf); i++) {
		if (tbl[i].cmd == REGFLAG_DELAY)
			continue;
		cmd_buf[i][0] = tbl[i].cmd;
		if (tbl[i].count > 0)
			memcpy(&cmd_buf[i][1], tbl[i].para_list, tbl[i].count);
		kj7_msg_add(&msg, cmd_buf[i], tbl[i].count + 1);
	}

	pr_info("[LCM] %s FPS=%dHz en=%d, mapped_level=%d, aod=%d\n",
		__func__, g_lcm_fresh_mode, en, mapped_level, g_aod_enable);
	ret = set_lcm_wrapper((struct cmdq_pkt *)handle, &msg, 1);
	if (ret == 0) {
		g_dim_enable = false;
		g_need_dim_enable = true;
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
		cb(dsi, handle, switch_page, sizeof(switch_page));
		bl_dim[1] = 0x28;
		cb(dsi, handle, bl_dim, sizeof(bl_dim));
		cmdq_pkt_sleep(handle, CMDQ_US_TO_TICK(17 * 1000), CMDQ_GPR_R03);
		pr_info("%s index=%ld enable ddic dim, fps=%d, aod=%d\n",
			__func__, index, g_lcm_fresh_mode, g_aod_enable);
	} else if (index == 0x400) {
		cb(dsi, handle, switch_page, sizeof(switch_page));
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
	msleep(35);

	memcpy(lcm_init_dyn, lcm_initialization_setting, sizeof(lcm_init_dyn));
	if (g_lcm_fresh_mode == MODE_60_FPS)
		lcm_init_dyn[1].para_list[0] = 0x06;
	else if (g_lcm_fresh_mode == MODE_120_FPS)
		lcm_init_dyn[1].para_list[0] = 0x05;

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
	g_need_dim_enable = false;
	pr_info("[LCM] %s end\n", __func__);
	return 0;
}

static const struct drm_display_mode switch_mode_120hz = {
	.clock = 349574,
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
	.clock = 349574,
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

	ctx->vddi_gpio = devm_gpiod_get(dev, "vddi", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->vddi_gpio))
		return PTR_ERR(ctx->vddi_gpio);
	devm_gpiod_put(dev, ctx->vddi_gpio);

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
	static const u8 d_dim[2] = { 0x53, 0x20 };
	static const u8 d_bl[3] = { 0x51, 0x00, 0x00 };

	pr_info("[LCM] %s en=%d\n", __func__, ctx->hbm_en);
	if (ctx->hbm_en) {
		if (ctx->error >= 0)
			kj7_dsi_write(ctx, d_dim, sizeof(d_dim));
		udelay(17000);
		if (ctx->error >= 0)
			kj7_dsi_write(ctx, d_bl, sizeof(d_bl));
	}
	if (ctx->hbm_wait && ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_POWERDOWN;
		if (ctx->backlight->ops && ctx->backlight->ops->update_status)
			ctx->backlight->ops->update_status(ctx->backlight);
		ctx->hbm_wait = false;
	}
}

static const struct of_device_id lcm_of_match[] = {
	{ .compatible = "rm69220,fhdp,dsi,vdo,dsc,csot,csot,120hz,kj7" },
	{ }
};
MODULE_DEVICE_TABLE(of, lcm_of_match);

static struct mipi_dsi_driver lcm_driver = {
	.probe = lcm_probe,
	.remove = lcm_remove,
	.shutdown = lcm_shutdown,
	.driver = {
		.name = "rm69220_fhdp_dsi_vdo_dsc_csot_csot_120hz_kj7",
		.owner = THIS_MODULE,
		.of_match_table = lcm_of_match,
	},
};

module_mipi_dsi_driver(lcm_driver);

MODULE_AUTHOR("baofu.zhang <baofu.zhang@transsion.com>");
MODULE_DESCRIPTION("RM69220 RAMLESS VDO 120HZ AMOLED Panel Driver");
MODULE_LICENSE("GPL v2");
