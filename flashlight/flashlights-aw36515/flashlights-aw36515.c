// SPDX-License-Identifier: GPL-2.0
/*
 * flashlights-aw36515 - Awinic AW36515 dual-channel LED flash driver
 * Based on the KJ7 port; channel wiring and register levels checked against X6833B V908.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/i2c.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/device.h>
#include <linux/pinctrl/consumer.h>
#include "flashlight.h"
#include "flashlight-core.h"

#define AW36515_NAME "aw36515"
#define X6833B_FLASHLIGHT_NAME "flashlights-aw36515"
#define AW36515_REG_ENABLE	0x01
#define AW36515_REG_LED1_FLASH	0x03
#define AW36515_REG_LED2_FLASH	0x04
#define AW36515_REG_LED1_TORCH	0x05
#define AW36515_REG_LED2_TORCH	0x06
#define AW36515_REG_TIMING	0x08
#define AW36515_CHANNELS		2
#define AW36515_ENABLE_BOOST	0x08
#define AW36515_ENABLE_FLASH	0x04

/* Brightness register values also present in the X6833B V908 stock driver. */
static const u8 aw36515_torch_level_sub[] = { 0x7f, 0x7f };
static const u8 aw36515_flash_level_sub[] = { 0x19, 0x4c };
static const u8 aw36515_torch_level[30] = {
	0x0f, 0x30, 0x52, 0x73, 0x94, 0xb5, 0xd6,
};
static const u8 aw36515_flash_level[] = {
	0x03, 0x0b, 0x14, 0x1c, 0x24, 0x2d, 0x35, 0x3d, 0x45, 0x4e,
	0x56, 0x5e, 0x67, 0x6f, 0x77, 0x80, 0x88, 0x90, 0x99, 0xa1,
	0xa9, 0xb1, 0xba, 0xc2, 0xca, 0xd3, 0xdb, 0xe3, 0xec, 0xf4,
};

struct aw36515_chip;

struct aw36515_channel {
	struct aw36515_chip *chip;
	struct delayed_work timeout_work;
	unsigned int timeout_ms;
	int level;
	int id;
};

struct aw36515_chip {
	struct i2c_client *client;
	struct pinctrl *pinctrl;
	struct pinctrl_state *hwen_high;
	struct pinctrl_state *hwen_low;
	struct mutex lock;
	struct aw36515_channel channel[AW36515_CHANNELS];
	u8 enable_mask;
};

static struct aw36515_chip *g_aw36515;
static struct class *aw36515_torch_class;
static struct device *aw36515_torch_dev;
static struct class *aw36515_sub_torch_class;
static struct device *aw36515_sub_torch_dev;
static int aw36515_torch_val;
static int aw36515_sub_torch_val;

static int aw36515_enable_locked(struct aw36515_chip *chip, int channel, bool enable);

static ssize_t torch_level_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", aw36515_torch_val);
}

static ssize_t torch_level_store(struct device *dev,
				 struct device_attribute *attr,
				 const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;
	if (val < 0)
		val = 0;
	if (val > 6)
		val = 6;
	aw36515_torch_val = val;

	if (g_aw36515) {
		mutex_lock(&g_aw36515->lock);
		if (val == 0) {
			aw36515_enable_locked(g_aw36515, 1, false);
		} else {
			g_aw36515->channel[1].level = val - 1;
			aw36515_enable_locked(g_aw36515, 1, true);
		}
		mutex_unlock(&g_aw36515->lock);
	}
	return count;
}

static DEVICE_ATTR_RW(torch_level);

static ssize_t sub_torch_level_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", aw36515_sub_torch_val);
}

static ssize_t sub_torch_level_store(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;
	if (val < 0)
		val = 0;
	if (val > 1)
		val = 1;
	aw36515_sub_torch_val = val;

	if (g_aw36515) {
		mutex_lock(&g_aw36515->lock);
		if (val == 0) {
			aw36515_enable_locked(g_aw36515, 0, false);
		} else {
			g_aw36515->channel[0].level = 0;
			aw36515_enable_locked(g_aw36515, 0, true);
		}
		mutex_unlock(&g_aw36515->lock);
	}
	return count;
}

static DEVICE_ATTR_RW(sub_torch_level);
static struct pinctrl *aw36515_pinctrl;
static struct pinctrl_state *aw36515_hwen_high;
static struct pinctrl_state *aw36515_hwen_low;

static struct flashlight_device_id aw36515_dev_id[] = {
	/* { type, ct, part, "NAME", channel, decouple } */
	/* Hardware LED2 (channel 1) = rear main flash; LED1 (channel 0) = front sub flash */
	{ 0, 0, 0, X6833B_FLASHLIGHT_NAME, 1, 1 },
	{ 1, 0, 0, X6833B_FLASHLIGHT_NAME, 0, 1 },
};

static int aw36515_write_reg(struct i2c_client *client, u8 reg, u8 val)
{
	if (!client)
		return -ENODEV;
	return i2c_smbus_write_byte_data(client, reg, val);
}

static int aw36515_pinctrl_set(bool high)
{
	struct pinctrl *p = aw36515_pinctrl;
	struct pinctrl_state *st = high ? aw36515_hwen_high : aw36515_hwen_low;

	if ((!p || IS_ERR_OR_NULL(st)) && g_aw36515) {
		p = g_aw36515->pinctrl;
		st = high ? g_aw36515->hwen_high : g_aw36515->hwen_low;
	}
	if (!p || IS_ERR_OR_NULL(st))
		return -ENODEV;
	return pinctrl_select_state(p, st);
}

static int aw36515_level_count(int channel)
{
	return channel == 0 ? ARRAY_SIZE(aw36515_flash_level_sub) :
			      ARRAY_SIZE(aw36515_flash_level);
}

static int aw36515_max_torch_level(int channel)
{
	return channel == 0 ? 0 : 6;
}

static u8 aw36515_enable_value(struct aw36515_chip *chip, u8 mask)
{
	u8 value = mask;
	int i;

	if (!mask)
		return 0;
	value |= AW36515_ENABLE_BOOST;
	for (i = 0; i < AW36515_CHANNELS; i++) {
		if ((mask & BIT(i)) &&
		    chip->channel[i].level > aw36515_max_torch_level(i))
			value |= AW36515_ENABLE_FLASH;
	}
	return value;
}

/* The caller holds chip->lock and has asserted HWEN. */
static int aw36515_write_level(struct aw36515_chip *chip, int channel)
{
	int level = chip->channel[channel].level;
	u8 torch = channel == 0 ? aw36515_torch_level_sub[level] :
				 aw36515_torch_level[level];
	u8 flash = channel == 0 ? aw36515_flash_level_sub[level] :
				 aw36515_flash_level[level];
	int ret;

	ret = aw36515_write_reg(chip->client, AW36515_REG_LED1_TORCH + channel, torch);
	if (ret < 0)
		return ret;
	return aw36515_write_reg(chip->client, AW36515_REG_LED1_FLASH + channel, flash);
}

static int aw36515_enable_locked(struct aw36515_chip *chip, int channel, bool enable)
{
	u8 mask = enable ? chip->enable_mask | BIT(channel) :
			   chip->enable_mask & ~BIT(channel);
	int ret, err;

	if (enable) {
		if (!chip->enable_mask) {
			ret = aw36515_pinctrl_set(true);
			if (ret)
				return ret;
			usleep_range(500, 1000);
			ret = aw36515_write_reg(chip->client, AW36515_REG_TIMING, 0x0f);
			if (ret < 0)
				goto out;
		}
		ret = aw36515_write_level(chip, channel);
		if (ret < 0)
			goto out;
	} else if (!(chip->enable_mask & BIT(channel))) {
		return 0;
	}

	ret = aw36515_write_reg(chip->client, AW36515_REG_ENABLE,
				aw36515_enable_value(chip, mask));
	if (!ret)
		chip->enable_mask = mask;
out:
	if (!chip->enable_mask || (!enable && !mask)) {
		err = aw36515_pinctrl_set(false);
		if (!err)
			chip->enable_mask = 0;
		if (!ret)
			ret = err;
	}
	return ret;
}

static void aw36515_timeout(struct work_struct *work)
{
	struct aw36515_channel *channel =
		container_of(to_delayed_work(work), struct aw36515_channel, timeout_work);
	struct aw36515_chip *chip = channel->chip;

	mutex_lock(&chip->lock);
	aw36515_enable_locked(chip, channel->id, false);
	mutex_unlock(&chip->lock);
}

static int aw36515_enable(int channel, int enable)
{
	struct aw36515_chip *chip = g_aw36515;
	int ret;

	if (!chip || !chip->client)
		return -ENODEV;
	if (channel < 0 || channel >= AW36515_CHANNELS)
		return -EINVAL;

	cancel_delayed_work_sync(&chip->channel[channel].timeout_work);
	mutex_lock(&chip->lock);
	ret = aw36515_enable_locked(chip, channel, enable);
	if (!ret && enable && chip->channel[channel].timeout_ms)
		schedule_delayed_work(&chip->channel[channel].timeout_work,
				      msecs_to_jiffies(chip->channel[channel].timeout_ms));
	mutex_unlock(&chip->lock);
	return ret;
}

static int aw36515_set_level(int channel, int level)
{
	struct aw36515_chip *chip = g_aw36515;
	int ret = 0;

	if (!chip || !chip->client)
		return -ENODEV;
	if (channel < 0 || channel >= AW36515_CHANNELS)
		return -EINVAL;

	mutex_lock(&chip->lock);
	chip->channel[channel].level = clamp(level, 0, aw36515_level_count(channel) - 1);
	/* Cache while disabled: I2C cannot be used with HWEN low. */
	if (chip->enable_mask & BIT(channel)) {
		ret = aw36515_write_level(chip, channel);
		if (!ret)
			ret = aw36515_write_reg(chip->client, AW36515_REG_ENABLE,
						aw36515_enable_value(chip, chip->enable_mask));
	}
	mutex_unlock(&chip->lock);
	return ret;
}

static int aw36515_open(void) { return 0; }
static int aw36515_release(void) { return 0; }

static int aw36515_ioctl(unsigned int cmd, unsigned long arg)
{
	struct flashlight_dev_arg *fl_arg = (struct flashlight_dev_arg *)arg;
	int channel;

	if (!fl_arg)
		return -EINVAL;
	channel = fl_arg->channel;
	if (channel < 0 || channel >= AW36515_CHANNELS)
		return -EINVAL;

	switch (cmd) {
	case FLASH_IOC_SET_ONOFF:
		return aw36515_enable(channel, fl_arg->arg);
	case FLASH_IOC_SET_DUTY:
		return aw36515_set_level(channel, fl_arg->arg);
	case FLASH_IOC_GET_DUTY_NUMBER:
		fl_arg->arg = aw36515_level_count(channel);
		return 0;
	case FLASH_IOC_GET_MAX_TORCH_DUTY:
		fl_arg->arg = aw36515_max_torch_level(channel);
		return 0;
	case FLASH_IOC_SET_TIME_OUT_TIME_MS:
		if (fl_arg->arg < 0)
			return -EINVAL;
		if (!g_aw36515)
			return -ENODEV;
		mutex_lock(&g_aw36515->lock);
		g_aw36515->channel[channel].timeout_ms = fl_arg->arg;
		mutex_unlock(&g_aw36515->lock);
		return 0;
	default:
		return -ENOTTY;
	}
}

static ssize_t aw36515_strobe_store(struct flashlight_arg arg)
{
	struct aw36515_chip *chip = g_aw36515;
	unsigned int timeout_ms;
	int ret, err;

	if (arg.dur < 0)
		return -EINVAL;
	ret = aw36515_set_level(arg.channel, arg.level);
	if (ret)
		return ret;

	mutex_lock(&chip->lock);
	timeout_ms = chip->channel[arg.channel].timeout_ms;
	chip->channel[arg.channel].timeout_ms = 0;
	mutex_unlock(&chip->lock);
	ret = aw36515_enable(arg.channel, 1);
	if (!ret)
		msleep(arg.dur);
	err = aw36515_enable(arg.channel, 0);
	mutex_lock(&chip->lock);
	chip->channel[arg.channel].timeout_ms = timeout_ms;
	mutex_unlock(&chip->lock);
	return ret ? ret : err;
}

static int aw36515_set_driver(int set)
{
	return 0;
}

static struct flashlight_operations aw36515_ops = {
	aw36515_open,
	aw36515_release,
	aw36515_ioctl,
	aw36515_strobe_store,
	aw36515_set_driver
};

static int aw36515_i2c_probe(struct i2c_client *client)
{
	struct aw36515_chip *chip;
	int i, ret;

	chip = devm_kzalloc(&client->dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->client = client;
	chip->pinctrl = devm_pinctrl_get(&client->dev);
	if (!IS_ERR(chip->pinctrl)) {
		chip->hwen_high = pinctrl_lookup_state(chip->pinctrl, "aw36515hwen_high");
		chip->hwen_low = pinctrl_lookup_state(chip->pinctrl, "aw36515hwen_low");
	} else {
		chip->pinctrl = NULL;
	}
	mutex_init(&chip->lock);
	for (i = 0; i < AW36515_CHANNELS; i++) {
		chip->channel[i].chip = chip;
		chip->channel[i].id = i;
		chip->channel[i].timeout_ms = 100;
		INIT_DELAYED_WORK(&chip->channel[i].timeout_work, aw36515_timeout);
	}
	i2c_set_clientdata(client, chip);
	g_aw36515 = chip;
	ret = aw36515_pinctrl_set(false);
	if (ret) {
		g_aw36515 = NULL;
		return ret;
	}

	for (i = 0; i < ARRAY_SIZE(aw36515_dev_id); i++) {
		if (flashlight_dev_register_by_device_id(&aw36515_dev_id[i], &aw36515_ops)) {
			dev_err(&client->dev, "Failed to register flashlight device %d\n", i);
			while (--i >= 0)
				flashlight_dev_unregister_by_device_id(&aw36515_dev_id[i]);
			g_aw36515 = NULL;
			return -EFAULT;
		}
	}

	aw36515_torch_class = class_create("torch");
	if (!IS_ERR(aw36515_torch_class)) {
		aw36515_torch_dev = device_create(aw36515_torch_class, NULL, 0, NULL, "torch");
		if (!IS_ERR(aw36515_torch_dev)) {
			if (device_create_file(aw36515_torch_dev, &dev_attr_torch_level))
				dev_warn(&client->dev, "Failed to create torch_level sysfs\n");
		} else {
			aw36515_torch_dev = NULL;
		}
	} else {
		aw36515_torch_class = NULL;
	}

	aw36515_sub_torch_class = class_create("sub_torch");
	if (!IS_ERR(aw36515_sub_torch_class)) {
		aw36515_sub_torch_dev = device_create(aw36515_sub_torch_class, NULL, 0, NULL, "sub_torch");
		if (!IS_ERR(aw36515_sub_torch_dev)) {
			if (device_create_file(aw36515_sub_torch_dev, &dev_attr_sub_torch_level))
				dev_warn(&client->dev, "Failed to create sub_torch_level sysfs\n");
		} else {
			aw36515_sub_torch_dev = NULL;
		}
	} else {
		aw36515_sub_torch_class = NULL;
	}

	dev_info(&client->dev, "aw36515 probed\n");
	return 0;
}

static void aw36515_i2c_remove(struct i2c_client *client)
{
	struct aw36515_chip *chip = i2c_get_clientdata(client);
	int i;

	if (aw36515_torch_dev) {
		device_remove_file(aw36515_torch_dev, &dev_attr_torch_level);
		device_destroy(aw36515_torch_class, 0);
		aw36515_torch_dev = NULL;
	}
	if (aw36515_torch_class) {
		class_destroy(aw36515_torch_class);
		aw36515_torch_class = NULL;
	}
	if (aw36515_sub_torch_dev) {
		device_remove_file(aw36515_sub_torch_dev, &dev_attr_sub_torch_level);
		device_destroy(aw36515_sub_torch_class, 0);
		aw36515_sub_torch_dev = NULL;
	}
	if (aw36515_sub_torch_class) {
		class_destroy(aw36515_sub_torch_class);
		aw36515_sub_torch_class = NULL;
	}

	for (i = 0; i < ARRAY_SIZE(aw36515_dev_id); i++)
		flashlight_dev_unregister_by_device_id(&aw36515_dev_id[i]);
	for (i = 0; i < AW36515_CHANNELS; i++)
		cancel_delayed_work_sync(&chip->channel[i].timeout_work);
	aw36515_pinctrl_set(false);
	g_aw36515 = NULL;
}

static const struct i2c_device_id aw36515_i2c_id[] = {
	{ AW36515_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw36515_i2c_id);

static const struct of_device_id aw36515_i2c_of_match[] = {
	{ .compatible = "mediatek,strobe_main" },
	{ .compatible = "awinic,aw36515" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw36515_i2c_of_match);

static struct i2c_driver aw36515_i2c_driver = {
	.driver = {
		.name = AW36515_NAME,
		.of_match_table = aw36515_i2c_of_match,
	},
	.probe = aw36515_i2c_probe,
	.remove = aw36515_i2c_remove,
	.id_table = aw36515_i2c_id,
};

static int aw36515_platform_probe(struct platform_device *pdev)
{
	int ret;

	aw36515_pinctrl = devm_pinctrl_get(&pdev->dev);
	if (!IS_ERR(aw36515_pinctrl)) {
		aw36515_hwen_high = pinctrl_lookup_state(aw36515_pinctrl, "aw36515hwen_high");
		aw36515_hwen_low = pinctrl_lookup_state(aw36515_pinctrl, "aw36515hwen_low");
		if (!IS_ERR_OR_NULL(aw36515_hwen_low))
			pinctrl_select_state(aw36515_pinctrl, aw36515_hwen_low);
	} else {
		aw36515_pinctrl = NULL;
	}

	ret = i2c_add_driver(&aw36515_i2c_driver);
	if (ret)
		dev_err(&pdev->dev, "Failed to add aw36515 i2c driver: %d\n", ret);
	return ret;
}

static void aw36515_platform_remove(struct platform_device *pdev)
{
	i2c_del_driver(&aw36515_i2c_driver);
	aw36515_pinctrl = NULL;
	aw36515_hwen_high = NULL;
	aw36515_hwen_low = NULL;
}

static const struct of_device_id aw36515_of_match[] = {
	{ .compatible = "mediatek,flashlights_aw36515" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw36515_of_match);

static struct platform_driver aw36515_platform_driver = {
	.probe = aw36515_platform_probe,
	.remove = aw36515_platform_remove,
	.driver = {
		.name = "flashlights_aw36515",
		.of_match_table = aw36515_of_match,
	},
};

module_platform_driver(aw36515_platform_driver);

MODULE_DESCRIPTION("Awinic AW36515 Flashlight Driver");
MODULE_LICENSE("GPL");
