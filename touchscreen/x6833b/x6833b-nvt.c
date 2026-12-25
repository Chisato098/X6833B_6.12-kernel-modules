// SPDX-License-Identifier: GPL-2.0-only
/*
 * Infinix X6833B V908 HX NT36672E in-cell touchscreen, SPI1 CS0.
 * The controller runs from SRAM. Protocol reference: the GPL Novatek
 * NT36xxx driver in the MediaTek BSP and the X6833B on-device bindings.
 */
#include <crypto/hash.h>
#include <crypto/sha2.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/input/mt.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pm.h>
#include <linux/spi/spi.h>
#include <linux/unaligned.h>
#include <drm/drm_panel.h>

#include "x6833b-nvt-protocol.h"

#define NVT_NAME "x6833b-nvt"
#define NVT_FIRMWARE "novatek_ts_fw.bin"
#define NVT_PANEL "nt36672e,fhdp,dsi,vdo,hx,hx,120hz,x6833b"
#define NVT_CHUNK 512
#define NVT_ENG_RESET 0x7fff80
#define NVT_TRIM 0x3f004
#define NVT_SW_RESET 0x3f0fe
#define NVT_FAST_READ 0x3f310
#define NVT_BOOT_READY 0x3f10d
#define NVT_CRC_ENABLE 0x3f30e
#define NVT_EVENT 0x22d00
#define NVT_HOST_CMD (NVT_EVENT + 0x50)
#define NVT_RESET_STATE (NVT_EVENT + 0x60)
#define NVT_FW_INFO (NVT_EVENT + 0x78)

struct nvt_touch {
	struct spi_device *spi;
	struct input_dev *input;
	const struct firmware *fw;
	struct drm_panel_follower follower;
	struct mutex lock; /* Serialize changes in the panel and system power state. */
	int start_error;
	bool prepared;
	bool suspended;
	bool enabled;
	u8 *tx;
	u8 *rx;
};

/* Reject other V908 panel variants and truncated or modified files before
 * resetting the controller. The bytes are obtained locally via firmware_class.
 */
static int nvt_validate_firmware(const struct firmware *fw)
{
	static const u8 expected[SHA256_DIGEST_SIZE] = {
		0xef, 0x2d, 0x21, 0xeb, 0x72, 0x4e, 0x80, 0x3a,
		0x9f, 0xaa, 0x61, 0x21, 0xe8, 0x68, 0x3f, 0xf1,
		0x0b, 0x2c, 0xa7, 0x6c, 0x6e, 0x38, 0x9c, 0xa8,
		0x05, 0x14, 0x8f, 0x25, 0x7e, 0xeb, 0x28, 0x13,
	};
	struct crypto_shash *tfm;
	SHASH_DESC_ON_STACK(desc, tfm);
	u8 digest[SHA256_DIGEST_SIZE];
	int ret;

	if (fw->size != NVT_FW_SIZE)
		return -EINVAL;
	tfm = crypto_alloc_shash("sha256", 0, 0);
	if (IS_ERR(tfm))
		return PTR_ERR(tfm);
	desc->tfm = tfm;
	ret = crypto_shash_digest(desc, fw->data, fw->size, digest);
	crypto_free_shash(tfm);
	if (ret)
		return ret;
	return memcmp(digest, expected, sizeof(digest)) ? -EBADMSG : 0;
}

/* IRQF_ONESHOT serializes reports. All other transfers run with IRQ disabled.
 * Only the two separately allocated DMA-safe buffers are passed to SPI.
 */
static int nvt_xfer(struct nvt_touch *ts, size_t len, bool read)
{
	struct spi_transfer xfer = {
		.tx_buf = ts->tx,
		.rx_buf = read ? ts->rx : NULL,
		.len = len,
	};

	return spi_sync_transfer(ts->spi, &xfer, 1);
}

static int nvt_page(struct nvt_touch *ts, u32 addr)
{
	ts->tx[0] = 0xff;
	ts->tx[1] = addr >> 15;
	ts->tx[2] = addr >> 7;
	return nvt_xfer(ts, 3, false);
}

static int nvt_read(struct nvt_touch *ts, u32 addr, u8 *data, size_t len)
{
	int ret;

	if (len > NVT_PACKET_SIZE)
		return -EINVAL;
	ret = nvt_page(ts, addr);
	if (ret)
		return ret;
	ts->tx[0] = addr & 0x7f;
	memset(ts->tx + 1, 0, len + 1);
	ret = nvt_xfer(ts, len + 2, true);
	if (!ret)
		memcpy(data, ts->rx + 2, len);
	return ret;
}

static int nvt_write(struct nvt_touch *ts, u32 addr, const u8 *data, size_t len)
{
	int ret;

	if (len > NVT_CHUNK)
		return -EINVAL;
	ret = nvt_page(ts, addr);
	if (ret)
		return ret;
	ts->tx[0] = (addr & 0x7f) | 0x80;
	memcpy(ts->tx + 1, data, len);
	return nvt_xfer(ts, len + 1, false);
}

static int nvt_reg(struct nvt_touch *ts, u32 addr, u32 value, unsigned int len)
{
	__le32 data = cpu_to_le32(value);

	if (!len || len > sizeof(data))
		return -EINVAL;
	return nvt_write(ts, addr, (const u8 *)&data, len);
}

static int nvt_reset(struct nvt_touch *ts)
{
	int ret = nvt_reg(ts, NVT_SW_RESET, 0x69, 1);

	if (ret)
		return ret;
	usleep_range(5000, 5500);
	return nvt_reg(ts, NVT_FAST_READ, 0, 1);
}

static int nvt_identify(struct nvt_touch *ts)
{
	u8 trim[6];
	int ret, i;

	ret = nvt_reg(ts, NVT_ENG_RESET, 0x5a, 1);
	if (ret)
		return ret;
	usleep_range(11000, 12000);
	for (i = 0; i < 5; i++) {
		ret = nvt_reset(ts);
		if (!ret)
			ret = nvt_read(ts, NVT_TRIM, trim, sizeof(trim));
		if (!ret && nvt_supported_trim(trim))
			return 0;
		usleep_range(10000, 11000);
	}
	return ret ? ret : -ENODEV;
}

struct nvt_section {
	u32 offset, address, length;
	u32 dest_reg, length_reg, crc_reg, crc_offset;
};

/* Fixed V908 HX ILM, DLM and info section. Do not use addresses or lengths
 * provided by a file to choose where to write. The two hardware CRC lengths
 * are encoded as byte count minus one, with three significant bytes.
 */
static const struct nvt_section nvt_sections[] = {
	{ 0x00100, 0x00000, 0x11660, 0x3f128, 0x3f118, 0x3f100, 0x18 },
	{ 0x18100, 0x27140, 0x04630, 0x3f12c, 0x3f130, 0x3f104, 0x1c },
	{ .offset = 0, .address = 0x27040, .length = 0x00100 },
};

static int nvt_load_sram(struct nvt_touch *ts)
{
	const u8 *data = ts->fw->data;
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(nvt_sections); i++) {
		const struct nvt_section *s = &nvt_sections[i];

		if (!s->crc_reg)
			continue;
		ret = nvt_reg(ts, s->dest_reg, s->address, 3);
		if (ret)
			return ret;
		ret = nvt_reg(ts, s->length_reg, s->length - 1, 3);
		if (ret)
			return ret;
		ret = nvt_reg(ts, s->crc_reg, get_unaligned_le32(data + s->crc_offset), 4);
		if (ret)
			return ret;
	}
	for (i = 0; i < ARRAY_SIZE(nvt_sections); i++) {
		const struct nvt_section *s = &nvt_sections[i];
		u32 pos;

		for (pos = 0; pos < s->length; pos += NVT_CHUNK) {
			u32 len = min_t(u32, NVT_CHUNK, s->length - pos);

			ret = nvt_write(ts, s->address + pos, data + s->offset + pos, len);
			if (ret)
				return ret;
		}
	}
	return 0;
}

static int nvt_boot(struct nvt_touch *ts)
{
	static const u8 clear[6];
	u8 info[NVT_FW_INFO_SIZE], crc, status[5];
	int ret, i;

	ret = nvt_reset(ts);
	if (ret)
		return ret;
	ret = nvt_load_sram(ts);
	if (ret)
		return ret;
	ret = nvt_read(ts, NVT_CRC_ENABLE, &crc, 1);
	if (ret)
		return ret;
	ret = nvt_reg(ts, NVT_CRC_ENABLE, crc | BIT(7), 1);
	if (ret)
		return ret;
	ret = nvt_write(ts, NVT_RESET_STATE, clear, sizeof(clear));
	if (ret)
		return ret;
	ret = nvt_reg(ts, NVT_HOST_CMD, 0xae, 2);
	if (ret)
		return ret;
	ret = nvt_reg(ts, NVT_BOOT_READY, 1, 1);
	if (ret)
		return ret;
	for (i = 0; i < 50; i++) {
		usleep_range(10000, 11000);
		ret = nvt_read(ts, NVT_RESET_STATE, status, sizeof(status));
		if (ret)
			return ret;
		if (status[0] >= 0xa1 && status[0] <= 0xaf)
			break;
	}
	if (i == 50)
		return -ETIMEDOUT;
	ret = nvt_read(ts, NVT_FW_INFO, info, sizeof(info));
	if (ret)
		return ret;
	return nvt_supported_info(info) ? 0 : -ENODEV;
}

static void nvt_report(struct input_dev *input, int active, const struct nvt_point *points)
{
	unsigned int i;

	for (i = 0; i < NVT_SLOTS; i++) {
		if (!(active & BIT(i)))
			continue;
		input_mt_slot(input, i);
		input_mt_report_slot_state(input, MT_TOOL_FINGER, true);
		input_report_abs(input, ABS_MT_POSITION_X, points[i].x);
		input_report_abs(input, ABS_MT_POSITION_Y, points[i].y);
		input_report_abs(input, ABS_MT_TOUCH_MAJOR, 1);
		input_report_abs(input, ABS_MT_PRESSURE, points[i].pressure);
	}
	input_mt_sync_frame(input);
	input_sync(input);
}

static irqreturn_t nvt_irq(int irq, void *data)
{
	struct nvt_touch *ts = data;
	struct nvt_point points[NVT_SLOTS];
	u8 packet[NVT_PACKET_SIZE];
	int active;

	active = nvt_read(ts, NVT_EVENT, packet, sizeof(packet));
	if (!active)
		active = nvt_decode_frame(packet, points);
	/* On an invalid frame release any old contacts, never synthesize new ones. */
	nvt_report(ts->input, active < 0 ? 0 : active, points);
	return IRQ_HANDLED;
}

static void nvt_stop(struct nvt_touch *ts)
{
	if (!ts->enabled)
		return;
	disable_irq(ts->spi->irq);
	ts->enabled = false;
	nvt_report(ts->input, 0, NULL);
	if (nvt_reg(ts, NVT_HOST_CMD, 0x11, 1))
		dev_warn(&ts->spi->dev, "deep sleep command failed\n");
	msleep(50);
}

static int nvt_start(struct nvt_touch *ts)
{
	int ret;

	if (ts->enabled || !ts->prepared || ts->suspended)
		return 0;
	ret = nvt_identify(ts);
	if (!ret)
		ret = nvt_boot(ts);
	if (ret) {
		dev_err(&ts->spi->dev, "HX controller startup failed (%d), IRQ left off\n", ret);
		return ret;
	}
	ts->enabled = true;
	enable_irq(ts->spi->irq);
	return 0;
}

static int nvt_panel_on(struct drm_panel_follower *follower)
{
	struct nvt_touch *ts = container_of(follower, struct nvt_touch, follower);
	int ret;

	mutex_lock(&ts->lock);
	ts->prepared = true;
	ret = nvt_start(ts);
	ts->start_error = ret;
	mutex_unlock(&ts->lock);
	return ret;
}

static int nvt_panel_off(struct drm_panel_follower *follower)
{
	struct nvt_touch *ts = container_of(follower, struct nvt_touch, follower);

	mutex_lock(&ts->lock);
	ts->prepared = false;
	nvt_stop(ts);
	mutex_unlock(&ts->lock);
	return 0;
}

static const struct drm_panel_follower_funcs nvt_panel_ops = {
	.panel_prepared = nvt_panel_on,
	.panel_unpreparing = nvt_panel_off,
};

static int nvt_suspend(struct device *dev)
{
	struct nvt_touch *ts = dev_get_drvdata(dev);

	mutex_lock(&ts->lock);
	ts->suspended = true;
	nvt_stop(ts);
	mutex_unlock(&ts->lock);
	return 0;
}

static int nvt_resume(struct device *dev)
{
	struct nvt_touch *ts = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&ts->lock);
	ts->suspended = false;
	ret = nvt_start(ts);
	mutex_unlock(&ts->lock);
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(nvt_pm_ops, nvt_suspend, nvt_resume);

static void nvt_release_fw(void *data)
{
	struct nvt_touch *ts = data;

	release_firmware(ts->fw);
}

static int nvt_link_panel(struct device *dev)
{
	struct device_node *np;
	struct drm_panel *panel;

	np = of_parse_phandle(dev->of_node, "panel", 0);
	if (!np || !of_device_is_available(np) || !of_device_is_compatible(np, NVT_PANEL)) {
		of_node_put(np);
		return -ENODEV;
	}
	panel = of_drm_find_panel(np);
	of_node_put(np);
	if (IS_ERR(panel))
		return PTR_ERR(panel);
	if (!device_link_add(dev, panel->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
		return -EINVAL;
	/* The MT6789 host sets the initial prepared flag during its own probe. */
	if (!device_is_bound(panel->dev) || !panel->dev->parent ||
	    !device_is_bound(panel->dev->parent))
		return -EPROBE_DEFER;
	return 0;
}

static int nvt_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct input_dev *input;
	struct nvt_touch *ts;
	const char *name;
	u32 addr;
	int ret;

	if (!of_device_is_compatible(dev->of_node, "infinix,x6833b-nvt") ||
	    spi->irq <= 0 || spi->max_speed_hz > 8000000 || spi->mode != SPI_MODE_0 ||
	    spi_get_chipselect(spi, 0) || (spi->controller->flags & SPI_CONTROLLER_HALF_DUPLEX) ||
	    device_property_read_string(dev, "firmware-name", &name) || strcmp(name, NVT_FIRMWARE) ||
	    device_property_read_u32(dev, "novatek,swrst-n8-addr", &addr) || addr != NVT_SW_RESET ||
	    device_property_read_u32(dev, "novatek,spi-rd-fast-addr", &addr) || addr != NVT_FAST_READ)
		return -EINVAL;
	ret = nvt_link_panel(dev);
	if (ret)
		return dev_err_probe(dev, ret, "HX panel unavailable\n");
	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->spi = spi;
	spi_set_drvdata(spi, ts);
	mutex_init(&ts->lock);
	ts->tx = devm_kmalloc(dev, NVT_CHUNK + 1, GFP_KERNEL);
	ts->rx = devm_kmalloc(dev, NVT_PACKET_SIZE + 2, GFP_KERNEL);
	if (!ts->tx || !ts->rx)
		return -ENOMEM;
	ret = request_firmware(&ts->fw, name, dev);
	if (ret)
		return dev_err_probe(dev, ret, "V908 touch firmware unavailable\n");
	ret = devm_add_action_or_reset(dev, nvt_release_fw, ts);
	if (ret)
		return ret;
	ret = nvt_validate_firmware(ts->fw);
	if (ret)
		return dev_err_probe(dev, ret, "incorrect V908 HX firmware\n");
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		return ret;
	if (spi_max_transfer_size(spi) < NVT_CHUNK + 1)
		return -EMSGSIZE;

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	ts->input = input;
	input->name = "mtk-tpd";
	input->phys = "input/ts";
	input->id.bustype = BUS_SPI;
	input_set_abs_params(input, ABS_MT_POSITION_X, 0, NVT_WIDTH, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, NVT_HEIGHT, 0, 0);
	input_set_abs_params(input, ABS_MT_TOUCH_MAJOR, 0, 1, 0, 0);
	input_set_abs_params(input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	ret = input_mt_init_slots(input, NVT_SLOTS, INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = devm_request_threaded_irq(dev, spi->irq, NULL, nvt_irq,
					IRQF_TRIGGER_FALLING | IRQF_ONESHOT | IRQF_NO_AUTOEN,
					NVT_NAME, ts);
	if (ret)
		return dev_err_probe(dev, ret, "touch IRQ\n");
	ret = input_register_device(input);
	if (ret)
		return ret;
	ts->follower.funcs = &nvt_panel_ops;
	ret = drm_panel_add_follower(dev, &ts->follower);
	if (ret)
		return dev_err_probe(dev, ret, "panel follower\n");
	/* DRM logs but does not propagate an initial panel_prepared() error. */
	mutex_lock(&ts->lock);
	ret = ts->start_error;
	mutex_unlock(&ts->lock);
	if (ret)
		drm_panel_remove_follower(&ts->follower);
	return ret;
}

static void nvt_remove(struct spi_device *spi)
{
	struct nvt_touch *ts = spi_get_drvdata(spi);

	drm_panel_remove_follower(&ts->follower);
	nvt_suspend(&spi->dev);
}

static void nvt_shutdown(struct spi_device *spi)
{
	nvt_suspend(&spi->dev);
}

static const struct of_device_id nvt_of_match[] = {
	{ .compatible = "infinix,x6833b-nvt" },
	{}
};
MODULE_DEVICE_TABLE(of, nvt_of_match);

static const struct spi_device_id nvt_ids[] = {
	{ NVT_NAME },
	{}
};
MODULE_DEVICE_TABLE(spi, nvt_ids);

static struct spi_driver nvt_driver = {
	.driver = {
		.name = NVT_NAME,
		.of_match_table = nvt_of_match,
		.pm = pm_sleep_ptr(&nvt_pm_ops),
	},
	.probe = nvt_probe,
	.remove = nvt_remove,
	.shutdown = nvt_shutdown,
	.id_table = nvt_ids,
};
module_spi_driver(nvt_driver);

MODULE_DESCRIPTION("Infinix X6833B V908 HX Novatek SPI touchscreen");
MODULE_FIRMWARE(NVT_FIRMWARE);
MODULE_LICENSE("GPL v2");
