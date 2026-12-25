// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (C) 2015, The Linux Foundation. All rights reserved.
 * Copyright (C) 2019-2022 NXP
 * X6833B adaptation of the NXP I2C transport for Linux 6.12.
 */
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/uaccess.h>

#include "common_ese.h"

static int i2c_disable_irq(struct nfc_dev *nfc)
{
	struct i2c_dev *bus = &nfc->i2c_dev;
	unsigned long flags;

	spin_lock_irqsave(&bus->irq_enabled_lock, flags);
	if (bus->irq_enabled) {
		disable_irq_nosync(bus->client->irq);
		WRITE_ONCE(bus->irq_enabled, false);
	}
	spin_unlock_irqrestore(&bus->irq_enabled_lock, flags);
	return 0;
}

static int i2c_enable_irq(struct nfc_dev *nfc)
{
	struct i2c_dev *bus = &nfc->i2c_dev;
	unsigned long flags;

	spin_lock_irqsave(&bus->irq_enabled_lock, flags);
	if (!bus->irq_enabled) {
		WRITE_ONCE(bus->irq_enabled, true);
		enable_irq(bus->client->irq);
	}
	spin_unlock_irqrestore(&bus->irq_enabled_lock, flags);
	return 0;
}

static irqreturn_t i2c_irq_handler(int irq, void *data)
{
	struct nfc_dev *nfc = data;
	struct device *dev = &nfc->i2c_dev.client->dev;

	if (device_may_wakeup(dev))
		pm_wakeup_event(dev, WAKEUP_SRC_TIMEOUT);
	i2c_disable_irq(nfc);
	wake_up(&nfc->read_wq);
	return IRQ_HANDLED;
}

static bool read_ready(struct nfc_dev *nfc)
{
	return !READ_ONCE(nfc->i2c_dev.irq_enabled) || READ_ONCE(nfc->release_read) ||
		READ_ONCE(nfc->disconnected) || !gpio_get_value(nfc->configs.gpio.ven);
}

static int nfc_i2c_read(struct nfc_dev *nfc, char *buf, size_t count, int timeout)
{
	struct i2c_client *client = nfc->i2c_dev.client;
	struct platform_gpio *gpio = &nfc->configs.gpio;
	long remaining = timeout ? msecs_to_jiffies(timeout) : MAX_SCHEDULE_TIMEOUT;
	int ret;

	while (!gpio_get_value(gpio->irq)) {
		if (!gpio_get_value(gpio->ven))
			return -EIO;
		i2c_enable_irq(nfc);
		if (!gpio_get_value(gpio->irq))
			remaining = wait_event_interruptible_timeout(nfc->read_wq,
						read_ready(nfc), remaining);
		i2c_disable_irq(nfc);
		if (remaining <= 0)
			return remaining ?: -ETIMEDOUT;
		if (READ_ONCE(nfc->disconnected))
			return -ENODEV;
		if (READ_ONCE(nfc->release_read))
			return 0;
	}
	ret = i2c_master_recv(client, buf, count);
	/* A proprietary eSE response belongs to the ioctl requester. */
	if (ret == NCI_HDR_LEN && IS_PROP_CMD_RSP(buf) &&
	    READ_ONCE(nfc->cold_reset.pending_oid) == buf[NCI_HDR_OID_IDX]) {
		int status = -EPROTO;

		if (buf[NCI_PAYLOAD_LEN_IDX] == NCI_PROP_MSG_RSP_LEN - NCI_HDR_LEN) {
			ret = i2c_master_recv(client, buf + NCI_HDR_LEN, 1);
			status = ret == 1 ? (u8)buf[NCI_PAYLOAD_IDX] : (ret ?: -EIO);
		}
		wakeup_on_prop_rsp(nfc, buf[NCI_HDR_OID_IDX], status);
		return 0;
	}
	return ret;
}

static int nfc_i2c_write(struct nfc_dev *nfc, const char *buf, size_t count, int retries)
{
	int i, ret = -EIO;

	/* Give a pending read up to 15 ms to drain before transmitting. */
	for (i = 0; i < MAX_WRITE_IRQ_COUNT && gpio_get_value(nfc->configs.gpio.irq); ++i)
		usleep_range(WRITE_RETRY_WAIT_TIME_US, WRITE_RETRY_WAIT_TIME_US + 100);
	for (i = 0; i < retries; ++i) {
		ret = i2c_master_send(nfc->i2c_dev.client, buf, count);
		if (ret > 0)
			return ret == count ? ret : -EIO;
		usleep_range(WRITE_RETRY_WAIT_TIME_US, WRITE_RETRY_WAIT_TIME_US + 100);
	}
	return ret ?: -EIO;
}

static ssize_t nfc_i2c_dev_read(struct file *file, char __user *buf,
				size_t count, loff_t *offset)
{
	struct nfc_dev *nfc = file->private_data;
	int ret;

	if (!count)
		return 0;
	count = min(count, sizeof(nfc->read_kbuf));
	mutex_lock(&nfc->read_mutex);
	if (READ_ONCE(nfc->disconnected))
		ret = -ENODEV;
	else if ((file->f_flags & O_NONBLOCK) && !gpio_get_value(nfc->configs.gpio.irq))
		ret = -EAGAIN;
	else
		ret = nfc_i2c_read(nfc, nfc->read_kbuf, count, 0);
	if (ret > 0 && copy_to_user(buf, nfc->read_kbuf, ret))
		ret = -EFAULT;
	mutex_unlock(&nfc->read_mutex);
	return ret;
}

static ssize_t nfc_i2c_dev_write(struct file *file, const char __user *buf,
				 size_t count, loff_t *offset)
{
	struct nfc_dev *nfc = file->private_data;
	int ret;

	if (!count)
		return 0;
	if (count > sizeof(nfc->write_kbuf))
		return -EMSGSIZE;
	mutex_lock(&nfc->write_mutex);
	if (READ_ONCE(nfc->disconnected))
		ret = -ENODEV;
	else if (copy_from_user(nfc->write_kbuf, buf, count))
		ret = -EFAULT;
	else
		ret = nfc_i2c_write(nfc, nfc->write_kbuf, count, NO_RETRY);
	mutex_unlock(&nfc->write_mutex);
	return ret;
}

static const struct file_operations nfc_i2c_dev_fops = {
	.owner = THIS_MODULE,
	.read = nfc_i2c_dev_read,
	.write = nfc_i2c_dev_write,
	.open = nfc_dev_open,
	.flush = nfc_dev_flush,
	.release = nfc_dev_close,
	.unlocked_ioctl = nfc_dev_ioctl,
#ifdef CONFIG_COMPAT
	/* All four ioctls use scalar arguments. */
	.compat_ioctl = nfc_dev_ioctl,
#endif
};

static int nfc_i2c_dev_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct nfc_dev *nfc;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;
	nfc = kzalloc(sizeof(*nfc), GFP_KERNEL);
	if (!nfc)
		return -ENOMEM;
	device_initialize(&nfc->nfc_device);
	nfc->nfc_device.release = nfc_device_release;
	nfc->disconnected = true;
	ret = nfc_parse_dt(dev, &nfc->configs, PLATFORM_IF_I2C);
	if (ret)
		goto err_put;
	ret = gpio_to_irq(nfc->configs.gpio.irq);
	if (ret <= 0) {
		ret = ret ?: -EINVAL;
		goto err_put;
	}
	client->irq = ret;
	nfc->interface = PLATFORM_IF_I2C;
	nfc->nfc_state = NFC_STATE_NCI;
	nfc->i2c_dev.client = client;
	nfc->nfc_read = nfc_i2c_read;
	nfc->nfc_write = nfc_i2c_write;
	nfc->nfc_enable_intr = i2c_enable_irq;
	nfc->nfc_disable_intr = i2c_disable_irq;
	init_waitqueue_head(&nfc->read_wq);
	mutex_init(&nfc->read_mutex);
	mutex_init(&nfc->write_mutex);
	mutex_init(&nfc->dev_ref_mutex);
	spin_lock_init(&nfc->i2c_dev.irq_enabled_lock);
	common_ese_init(nfc);
	ret = request_irq(client->irq, i2c_irq_handler, IRQF_TRIGGER_HIGH | IRQF_NO_AUTOEN,
			  client->name, nfc);
	if (ret)
		goto err_ese;
	gpio_set_ven(nfc, 1);
	gpio_set_ven(nfc, 0);
	gpio_set_ven(nfc, 1);
	device_init_wakeup(dev, true);
	i2c_set_clientdata(client, nfc);
	mutex_lock(&nfc->dev_ref_mutex);
	ret = nfc_misc_register(nfc, &nfc_i2c_dev_fops, DEV_COUNT, NFC_CHAR_DEV_NAME, CLASS_NAME);
	if (!ret)
		nfc->disconnected = false;
	mutex_unlock(&nfc->dev_ref_mutex);
	if (!ret)
		return 0;
	device_init_wakeup(dev, false);
	free_irq(client->irq, nfc);
	gpio_set_ven(nfc, 0);
err_ese:
	common_ese_exit(nfc);
err_put:
	put_device(&nfc->nfc_device);
	return dev_err_probe(dev, ret, "could not register the X6833B NFC transport\n");
}

static void nfc_i2c_dev_remove(struct i2c_client *client)
{
	struct nfc_dev *nfc = i2c_get_clientdata(client);

	mutex_lock(&nfc->dev_ref_mutex);
	WRITE_ONCE(nfc->disconnected, true);
	mutex_unlock(&nfc->dev_ref_mutex);
	nfc_misc_unregister(nfc, DEV_COUNT);
	wake_up(&nfc->read_wq);
	/* Drain outstanding transfers before the GPIO and IRQ resources go away. */
	mutex_lock(&nfc->write_mutex);
	mutex_lock(&nfc->read_mutex);
	if (nfc->i2c_dev.irq_wake_up)
		disable_irq_wake(client->irq);
	device_init_wakeup(&client->dev, false);
	free_irq(client->irq, nfc);
	gpio_set_ven(nfc, 0);
	common_ese_exit(nfc);
	mutex_unlock(&nfc->read_mutex);
	mutex_unlock(&nfc->write_mutex);
	put_device(&nfc->nfc_device);
}

static int nfc_i2c_dev_suspend(struct device *dev)
{
	struct nfc_dev *nfc = dev_get_drvdata(dev);
	struct i2c_dev *bus = &nfc->i2c_dev;

	if (device_may_wakeup(dev) && READ_ONCE(bus->irq_enabled) &&
	    !enable_irq_wake(bus->client->irq))
		bus->irq_wake_up = true;
	return 0;
}

static int nfc_i2c_dev_resume(struct device *dev)
{
	struct nfc_dev *nfc = dev_get_drvdata(dev);
	struct i2c_dev *bus = &nfc->i2c_dev;

	if (bus->irq_wake_up && !disable_irq_wake(bus->client->irq))
		bus->irq_wake_up = false;
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(nfc_i2c_pm_ops, nfc_i2c_dev_suspend, nfc_i2c_dev_resume);

static const struct of_device_id nfc_i2c_match[] = {
	{ .compatible = NFC_I2C_DRV_STR },
	{}
};
MODULE_DEVICE_TABLE(of, nfc_i2c_match);

static const struct i2c_device_id nfc_i2c_ids[] = {
	{ NFC_I2C_DEV_ID },
	{}
};
MODULE_DEVICE_TABLE(i2c, nfc_i2c_ids);

static struct i2c_driver nfc_i2c_driver = {
	.id_table = nfc_i2c_ids,
	.probe = nfc_i2c_dev_probe,
	.remove = nfc_i2c_dev_remove,
	.driver = {
		.name = NFC_I2C_DRV_STR,
		.pm = pm_sleep_ptr(&nfc_i2c_pm_ops),
		.of_match_table = nfc_i2c_match,
	},
};
module_i2c_driver(nfc_i2c_driver);

MODULE_DESCRIPTION("NXP NFC I2C driver for the X6833B /dev/pn553 HAL");
MODULE_LICENSE("GPL");
