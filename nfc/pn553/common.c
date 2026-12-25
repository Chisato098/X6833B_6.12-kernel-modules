// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (C) 2015, The Linux Foundation. All rights reserved.
 * Copyright (C) 2019-2022 NXP
 * Adapted for the X6833B V908 NFC HAL and Linux 6.12.
 */
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/module.h>
#include <linux/of_gpio.h>

#include "common_ese.h"

/* V908 uses PN544 DT properties and the four scalar NXP HAL ioctls. */
static_assert(NFC_SET_PWR == 0x4004e901);
static_assert(ESE_SET_PWR == 0x4004e902);
static_assert(ESE_GET_PWR == 0x8004e903);
static_assert(NFC_SET_RESET_READ_PENDING == 0x4004e904);

int nfc_parse_dt(struct device *dev, struct platform_configs *configs,
		 u8 interface)
{
	struct platform_gpio *gpio = &configs->gpio;
	struct device_node *np = dev->of_node;
	int ret;

	if (!np || interface != PLATFORM_IF_I2C)
		return -EINVAL;

	/* The V908 binding predates the standard -gpios property names. */
	gpio->irq = of_get_named_gpio(np, DTS_IRQ_GPIO_STR, 0);
	if (gpio->irq < 0)
		return gpio->irq;
	gpio->ven = of_get_named_gpio(np, DTS_VEN_GPIO_STR, 0);
	if (gpio->ven < 0)
		return gpio->ven;
	gpio->dwl_req = of_get_named_gpio(np, DTS_FWDN_GPIO_STR, 0);
	if (gpio->dwl_req < 0)
		return gpio->dwl_req;

	ret = devm_gpio_request_one(dev, gpio->irq, GPIOF_IN, "nfc_irq");
	if (ret)
		return ret;
	ret = devm_gpio_request_one(dev, gpio->ven, GPIOF_OUT_INIT_LOW, "nfc_ven");
	if (ret)
		return ret;
	return devm_gpio_request_one(dev, gpio->dwl_req, GPIOF_OUT_INIT_LOW, "nfc_fw");
}

static void set_gpio(int gpio, int value)
{
	gpio_set_value(gpio, value);
	usleep_range(NFC_GPIO_SET_WAIT_TIME_US, NFC_GPIO_SET_WAIT_TIME_US + 100);
}

void gpio_set_ven(struct nfc_dev *nfc, int value)
{
	if (gpio_get_value(nfc->configs.gpio.ven) == value)
		return;
	if (value)
		ese_cold_reset_release(nfc);
	set_gpio(nfc->configs.gpio.ven, value);
}

void nfc_device_release(struct device *dev)
{
	kfree(container_of(dev, struct nfc_dev, nfc_device));
}

void nfc_misc_unregister(struct nfc_dev *nfc, int count)
{
	cdev_device_del(&nfc->c_dev, &nfc->nfc_device);
	class_destroy(nfc->nfc_class);
	unregister_chrdev_region(nfc->devno, count);
}

int nfc_misc_register(struct nfc_dev *nfc, const struct file_operations *fops,
		      int count, const char *devname, const char *classname)
{
	int ret;

	ret = alloc_chrdev_region(&nfc->devno, 0, count, devname);
	if (ret)
		return ret;
	nfc->nfc_class = class_create(classname);
	if (IS_ERR(nfc->nfc_class)) {
		ret = PTR_ERR(nfc->nfc_class);
		goto err_region;
	}
	cdev_init(&nfc->c_dev, fops);
	nfc->c_dev.owner = THIS_MODULE;
	nfc->nfc_device.devt = nfc->devno;
	nfc->nfc_device.class = nfc->nfc_class;
	ret = dev_set_name(&nfc->nfc_device, "%s", devname);
	if (!ret)
		ret = cdev_device_add(&nfc->c_dev, &nfc->nfc_device);
	if (!ret)
		return 0;
	class_destroy(nfc->nfc_class);
err_region:
	unregister_chrdev_region(nfc->devno, count);
	return ret;
}

static int nfc_ioctl_power_states(struct nfc_dev *nfc, unsigned long arg)
{
	int fw = nfc->configs.gpio.dwl_req;

	switch (arg) {
	case NFC_POWER_OFF:
		nfc->nfc_disable_intr(nfc);
		set_gpio(fw, 0);
		gpio_set_ven(nfc, 0);
		nfc->nfc_ven_enabled = false;
		wake_up(&nfc->read_wq);
		break;
	case NFC_POWER_ON:
		nfc->nfc_enable_intr(nfc);
		set_gpio(fw, 0);
		gpio_set_ven(nfc, 1);
		nfc->nfc_state = NFC_STATE_NCI;
		nfc->nfc_ven_enabled = true;
		break;
	case NFC_FW_DWL_VEN_TOGGLE:
	case NFC_VEN_FORCED_HARD_RESET:
		nfc->nfc_disable_intr(nfc);
		if (arg == NFC_FW_DWL_VEN_TOGGLE) {
			set_gpio(fw, 1);
			nfc->nfc_state = NFC_STATE_FW_DWL;
		}
		gpio_set_ven(nfc, 0);
		gpio_set_ven(nfc, 1);
		nfc->nfc_enable_intr(nfc);
		break;
	case NFC_FW_DWL_HIGH:
	case NFC_FW_DWL_LOW:
		set_gpio(fw, arg == NFC_FW_DWL_HIGH);
		nfc->nfc_state = arg == NFC_FW_DWL_HIGH ? NFC_STATE_FW_DWL : NFC_STATE_NCI;
		break;
	default:
		return -ENOIOCTLCMD;
	}
	return 0;
}

long nfc_dev_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct nfc_dev *nfc = file->private_data;
	long ret;

	mutex_lock(&nfc->dev_ref_mutex);
	if (nfc->disconnected) {
		ret = -ENODEV;
	} else {
		switch (cmd) {
		case NFC_SET_PWR:
			ret = nfc_ioctl_power_states(nfc, arg);
			break;
		case ESE_SET_PWR:
			ret = nfc_ese_pwr(nfc, arg);
			break;
		case ESE_GET_PWR:
			ret = nfc_ese_pwr(nfc, ESE_POWER_STATE);
			break;
		case NFC_SET_RESET_READ_PENDING:
			if (arg > 1) {
				ret = -EINVAL;
				break;
			}
			nfc->cold_reset.hal_read_pending = arg;
			if (arg)
				nfc->nfc_state = NFC_STATE_NCI;
			ret = 0;
			break;
		default:
			ret = -ENOIOCTLCMD;
		}
	}
	mutex_unlock(&nfc->dev_ref_mutex);
	return ret;
}

int nfc_dev_open(struct inode *inode, struct file *file)
{
	struct nfc_dev *nfc = container_of(inode->i_cdev, struct nfc_dev, c_dev);

	mutex_lock(&nfc->dev_ref_mutex);
	if (nfc->disconnected) {
		mutex_unlock(&nfc->dev_ref_mutex);
		return -ENODEV;
	}
	get_device(&nfc->nfc_device);
	file->private_data = nfc;
	if (!nfc->dev_ref_count++) {
		set_gpio(nfc->configs.gpio.dwl_req, 0);
		nfc->nfc_enable_intr(nfc);
	}
	mutex_unlock(&nfc->dev_ref_mutex);
	return nonseekable_open(inode, file);
}

int nfc_dev_flush(struct file *file, fl_owner_t id)
{
	struct nfc_dev *nfc = file->private_data;

	if (!mutex_trylock(&nfc->read_mutex)) {
		WRITE_ONCE(nfc->release_read, true);
		wake_up(&nfc->read_wq);
		mutex_lock(&nfc->read_mutex);
		WRITE_ONCE(nfc->release_read, false);
	}
	mutex_unlock(&nfc->read_mutex);
	return 0;
}

int nfc_dev_close(struct inode *inode, struct file *file)
{
	struct nfc_dev *nfc = file->private_data;

	mutex_lock(&nfc->dev_ref_mutex);
	if (!--nfc->dev_ref_count && !nfc->disconnected) {
		nfc->cold_reset.hal_read_pending = false;
		if (nfc->cold_reset.reset_protection)
			nfc_ese_pwr(nfc, ESE_RST_PROT_DIS_NFC);
		nfc->nfc_disable_intr(nfc);
		set_gpio(nfc->configs.gpio.dwl_req, 0);
	}
	mutex_unlock(&nfc->dev_ref_mutex);
	put_device(&nfc->nfc_device);
	return 0;
}

int validate_nfc_state_nci(struct nfc_dev *nfc)
{
	if (!gpio_get_value(nfc->configs.gpio.ven))
		return -ENODEV;
	if (gpio_get_value(nfc->configs.gpio.dwl_req) || nfc->nfc_state != NFC_STATE_NCI)
		return -EBUSY;
	return 0;
}
