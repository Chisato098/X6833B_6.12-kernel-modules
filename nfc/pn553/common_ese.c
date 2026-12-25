/******************************************************************************
 * Copyright (C) 2020-2022 NXP
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 ******************************************************************************/
#include <linux/jiffies.h>
#include <linux/delay.h>
#include <linux/gpio.h>

#include "common_ese.h"

static void cold_reset_guard_timer_callback(struct timer_list *t)
{
	struct cold_reset *cold_reset = from_timer(cold_reset, t, timer);

	pr_debug("%s: entry\n", __func__);
	WRITE_ONCE(cold_reset->in_progress, false);
}

static void start_cold_reset_guard_timer(struct cold_reset *cold_reset)
{
	timer_delete_sync(&cold_reset->timer);
	WRITE_ONCE(cold_reset->in_progress, true);
	mod_timer(&cold_reset->timer,
			jiffies + msecs_to_jiffies(ESE_CLD_RST_GUARD_TIME_MS));
}

static int send_cold_reset_protection_cmd(struct nfc_dev *nfc_dev,
					  bool requestType)
{
	int ret = 0;
	int cmd_length = 0;
	uint8_t *cmd = nfc_dev->write_kbuf;
	struct cold_reset *cold_reset = &nfc_dev->cold_reset;

	*cmd++ = NCI_PROP_MSG_CMD;

	if (requestType) { /* reset protection */
		*cmd++ = RST_PROT_OID;
		*cmd++ = RST_PROT_PAYLOAD_SIZE;
		*cmd++ = (!cold_reset->reset_protection) ? 1 : 0;
	} else { /* cold reset */
		*cmd++ = CLD_RST_OID;
		*cmd++ = CLD_RST_PAYLOAD_SIZE;
	}
	cmd_length = cmd - nfc_dev->write_kbuf;

	ret = nfc_dev->nfc_write(nfc_dev, nfc_dev->write_kbuf, cmd_length,
				 MAX_RETRY_COUNT);
	if (ret != cmd_length) {
		ret = -EIO;
		pr_err("%s: nfc_write returned %d\n", __func__, ret);
		goto exit;
	}
	cmd = nfc_dev->write_kbuf;
	if (requestType)
		pr_debug(" %s: NxpNciX: %d > 0x%02x%02x%02x%02x\n", __func__,
			 ret, cmd[NCI_HDR_IDX], cmd[NCI_HDR_OID_IDX],
			 cmd[NCI_PAYLOAD_LEN_IDX], cmd[NCI_PAYLOAD_IDX]);
	else
		pr_debug(" %s: NxpNciX: %d > 0x%02x%02x%02x\n", __func__, ret,
			 cmd[NCI_HDR_IDX], cmd[NCI_HDR_OID_IDX],
			 cmd[NCI_PAYLOAD_LEN_IDX]);
exit:
	return ret;
}

void wakeup_on_prop_rsp(struct nfc_dev *nfc_dev, uint8_t oid, int status)
{
	struct cold_reset *cold_reset = &nfc_dev->cold_reset;

	spin_lock(&cold_reset->rsp_lock);
	if (cold_reset->pending_oid == oid) {
		cold_reset->status = status;
		WRITE_ONCE(cold_reset->pending_oid, 0);
		complete(&cold_reset->response);
	}
	spin_unlock(&cold_reset->rsp_lock);
}

static int validate_cold_reset_protection_request(struct cold_reset *cold_reset,
						  unsigned long arg)
{
	int ret = 0;

	if (!cold_reset->reset_protection) {
		if (IS_RST_PROT_EN_REQ(arg) && IS_SRC_VALID_PROT(arg)) {
			pr_debug("%s: reset protection enable\n", __func__);
		} else if (IS_CLD_RST_REQ(arg) && IS_SRC_VALID(arg)) {
			pr_debug("%s: cold reset\n", __func__);
		} else if (IS_RST_PROT_DIS_REQ(arg) && IS_SRC_VALID_PROT(arg)) {
			pr_debug("%s: reset protection already disable\n",
				 __func__);
			ret = -EINVAL;
		} else {
			pr_err("%s: operation not permitted\n", __func__);
			ret = -EPERM;
		}
	} else {
		if (IS_RST_PROT_DIS_REQ(arg) &&
		    IS_SRC(arg, cold_reset->rst_prot_src)) {
			pr_debug("%s: disable reset protection from same src\n",
				 __func__);
		} else if (IS_CLD_RST_REQ(arg) &&
			   IS_SRC(arg, cold_reset->rst_prot_src)) {
			pr_debug("%s: cold reset from same source\n", __func__);
		} else if (IS_RST_PROT_EN_REQ(arg) &&
			   IS_SRC(arg, cold_reset->rst_prot_src)) {
			pr_debug("%s: enable reset protection from same src\n",
				 __func__);
			ret = -EINVAL;
		} else {
			pr_err("%s: operation not permitted\n", __func__);
			ret = -EPERM;
		}
	}
	return ret;
}

static int perform_cold_reset_protection(struct nfc_dev *nfc_dev,
					 unsigned long arg)
{
	struct cold_reset *cold_reset = &nfc_dev->cold_reset;
	bool protection = IS_RST_PROT_REQ(arg);
	long remaining;
	int ret;

	/* One ioctl owns the command. The HAL reader may deliver its response. */
	lockdep_assert_held(&nfc_dev->dev_ref_mutex);
	ret = validate_nfc_state_nci(nfc_dev);
	if (ret)
		return ret;
	ret = validate_cold_reset_protection_request(cold_reset, arg);
	if (ret)
		return ret;
	if (!protection && READ_ONCE(cold_reset->in_progress))
		return -EBUSY;

	mutex_lock(&nfc_dev->write_mutex);
	nfc_dev->nfc_enable_intr(nfc_dev);
	spin_lock(&cold_reset->rsp_lock);
	reinit_completion(&cold_reset->response);
	cold_reset->status = -EIO;
	WRITE_ONCE(cold_reset->pending_oid, protection ? RST_PROT_OID : CLD_RST_OID);
	spin_unlock(&cold_reset->rsp_lock);
	ret = send_cold_reset_protection_cmd(nfc_dev, protection);
	if (ret < 0)
		goto finish;
	if (!protection && !(cold_reset->reset_protection && IS_SRC_NFC(arg)))
		start_cold_reset_guard_timer(cold_reset);

	ret = 0;
	if (!cold_reset->hal_read_pending && mutex_trylock(&nfc_dev->read_mutex)) {
		if (READ_ONCE(cold_reset->pending_oid)) {
			ret = nfc_dev->nfc_read(nfc_dev, nfc_dev->read_kbuf,
						NCI_HDR_LEN, NCI_CMD_RSP_TIMEOUT_MS);
			if (ret > 0)
				ret = -EPROTO;
		}
		mutex_unlock(&nfc_dev->read_mutex);
	} else {
		remaining = wait_for_completion_interruptible_timeout(&cold_reset->response,
						msecs_to_jiffies(NCI_CMD_RSP_TIMEOUT_MS));
		if (remaining <= 0)
			ret = remaining ?: -ETIMEDOUT;
	}
finish:
	spin_lock(&cold_reset->rsp_lock);
	WRITE_ONCE(cold_reset->pending_oid, 0);
	if (!ret)
		ret = cold_reset->status;
	spin_unlock(&cold_reset->rsp_lock);
	mutex_unlock(&nfc_dev->write_mutex);
	if (!ret && protection) {
		cold_reset->reset_protection = IS_RST_PROT_EN_REQ(arg);
		cold_reset->rst_prot_src = IS_RST_PROT_EN_REQ(arg) ? GET_SRC(arg) : SRC_NONE;
	} else if (!ret) {
		msleep(ESE_CLD_RST_REBOOT_GUARD_TIME_MS);
	}
	return ret;
}

/**
 * nfc_ese_pwr() - power control for ese
 * @nfc_dev:    nfc device data structure
 * @arg:    mode that we want to move to
 *
 * Device power control. Depending on the arg value, device moves to
 * different states, refer common_ese.h for args
 *
 * Return: -ENOIOCTLCMD if arg is not supported
 * 0 if Success(or no issue)
 * 0 or 1 in case of arg is ESE_POWER_STATE
 * and error ret code otherwise
 */
int nfc_ese_pwr(struct nfc_dev *nfc_dev, unsigned long arg)
{
	int ret = 0;
	struct platform_gpio *nfc_gpio = &nfc_dev->configs.gpio;

	if (arg == ESE_POWER_ON) {
		/*
		 * Let's store the NFC VEN pin state
		 * will check stored value in case of eSE power off request,
		 * to find out if NFC MW also sent request to set VEN HIGH
		 * VEN state will remain HIGH if NFC is enabled otherwise
		 * it will be set as LOW
		 */
		nfc_dev->nfc_ven_enabled = gpio_get_value(nfc_gpio->ven);
		if (!nfc_dev->nfc_ven_enabled) {
			pr_debug("%s: ese hal service setting ven high\n",
				 __func__);
			gpio_set_ven(nfc_dev, 1);
		} else {
			pr_debug("%s: ven already high\n", __func__);
		}
	} else if (arg == ESE_POWER_OFF) {
		if (!nfc_dev->nfc_ven_enabled) {
			pr_debug("%s: nfc not enabled, disabling ven\n",
				 __func__);
			gpio_set_ven(nfc_dev, 0);
		} else {
			pr_debug("%s: keep ven high as nfc is enabled\n",
				 __func__);
		}
	} else if (arg == ESE_POWER_STATE) {
		/* eSE get power state */
		ret = gpio_get_value(nfc_gpio->ven);
	} else if (IS_CLD_RST_REQ(arg) || IS_RST_PROT_REQ(arg)) {
		ret = perform_cold_reset_protection(nfc_dev, arg);
	} else {
		pr_err("%s: bad arg %lu\n", __func__, arg);
		ret = -ENOIOCTLCMD;
	}
	return ret;
}

void ese_cold_reset_release(struct nfc_dev *nfc_dev)
{
	struct cold_reset *cold_reset = &nfc_dev->cold_reset;

	timer_delete_sync(&cold_reset->timer);
	WRITE_ONCE(cold_reset->in_progress, false);
}

void common_ese_init(struct nfc_dev *nfc_dev)
{
	struct cold_reset *cold_reset = &nfc_dev->cold_reset;

	cold_reset->reset_protection = false;
	cold_reset->rst_prot_src = SRC_NONE;
	spin_lock_init(&cold_reset->rsp_lock);
	init_completion(&cold_reset->response);
	timer_setup(&cold_reset->timer, cold_reset_guard_timer_callback, 0);
}

void common_ese_exit(struct nfc_dev *nfc_dev)
{
	timer_shutdown_sync(&nfc_dev->cold_reset.timer);
}
