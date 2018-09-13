/* Copyright 2018 The Chromium OS Authors. All rights reserved.
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "common.h"
#include "console.h"
#include "task.h"
#include "util.h"
#include "usb_pd.h"
#include "usb_pd_tcpm.h"
#include "usb_pe_sm.h"
#include "usb_prl_sm.h"
#include "usb_tc_sm.h"
#include "usb_emsg.h"
#include "usb_sm.h"

enum l_state {
	PE_INIT,
	PE_RUN,
	PE_PAUSED
};

static enum l_state local_state = PE_INIT;

#if defined(CONFIG_USB_TYPEC_VPD) || defined(CONFIG_USB_TYPEC_VPD_CT)
#define VPD_OBJ(port)   (SM_OBJ(pe_vpd[port]))

static struct policy_engine_vpd {
	/* struct sm_obj must be first. */
	struct sm_obj obj;
	/* state machine flags */
	uint32_t sm_flags;
} pe_vpd[CONFIG_USB_PD_PORT_COUNT];

static unsigned int pe_vpd_request(int port, enum signal sig);
static unsigned int pe_vpd_request_entry(int port);
static unsigned int pe_vpd_request_run(int port);
static unsigned int pe_vpd_request_exit(int port);

static unsigned int get_super_state(int port);

static const state_sig pe_vpd_request_sig[] = {
	pe_vpd_request_entry,
	pe_vpd_request_run,
	pe_vpd_request_exit,
	get_super_state
};

#endif

void pe_init(int port)
{
#if defined(CONFIG_USB_TYPEC_VPD) || defined(CONFIG_USB_TYPEC_VPD_CT)
	pe_vpd[port].sm_flags = 0;
	init_state(port, VPD_OBJ(port), pe_vpd_request);
#endif
}

void policy_engine(int port, int evt, int en)
{
	switch (local_state) {
	case PE_INIT:
		pe_init(port);
		local_state = PE_RUN;
		/* fall through */
	case PE_RUN:
		if (!en) {
			local_state = PE_PAUSED;
			break;
		}
#if defined(CONFIG_USB_TYPEC_VPD) || defined(CONFIG_USB_TYPEC_VPD_CT)
		exe_state(port, VPD_OBJ(port), RUN_SIG);
#endif
		break;
	case PE_PAUSED:
		if (en)
			local_state = PE_INIT;
		break;
	}
}

void pe_pass_up_message(int port)
{
#if defined(CONFIG_USB_TYPEC_VPD) || defined(CONFIG_USB_TYPEC_VPD_CT)
	pe_vpd[port].sm_flags |= SM_FLAGS_MSG_RECEIVED;
#endif

	task_set_event(PD_PORT_TO_TASK_ID(port), PD_EVENT_SM, 0);
}

void pe_hard_reset_sent(int port)
{
	/* Do nothing */
}

void pe_got_hard_reset(int port)
{
	/* Do nothing */
}

void pe_report_error(int port, enum pe_error e)
{
	/* Do nothing */
}

void pe_got_soft_reset(int port)
{
	/* Do nothing */
}

void pe_message_sent(int port)
{
	/* Do nothing */
}

#if defined(CONFIG_USB_TYPEC_VPD) || defined(CONFIG_USB_TYPEC_VPD_CT)
static unsigned int pe_vpd_request(int port, enum signal sig)
{
	int ret;

	ret = (*pe_vpd_request_sig[sig])(port);
	return SUPER(ret, sig, 0);
}

static unsigned int pe_vpd_request_entry(int port)
{
	return 0;
}

static unsigned int pe_vpd_request_run(int port)
{
	uint32_t *payload = (uint32_t *)emsg[port].buf;
	uint16_t header = emsg[port].header;
	uint32_t vdo = payload[0];

	if (pe_vpd[port].sm_flags & SM_FLAGS_MSG_RECEIVED) {
		pe_vpd[port].sm_flags &= ~SM_FLAGS_MSG_RECEIVED;

		/*
		 * Only support Structured VDM Discovery
		 * Identity message
		 */

		if (PD_HEADER_TYPE(header) != PD_DATA_VENDOR_DEF)
			return 0;

		if (PD_HEADER_CNT(header) == 0)
			return 0;

		if (!PD_VDO_SVDM(vdo))
			return 0;

		if (PD_VDO_CMD(vdo) != CMD_DISCOVER_IDENT)
			return 0;

#ifdef CONFIG_USB_TYPEC_VPD_CT
		/*
		 * We have a valid DISCOVER IDENTITY message.
		 * Attempt to reset support timer
		 */
		tc_reset_support_timer(port);
#endif
		/* Prepare to send ACK */

		/* VDM Header */
		payload[0] = VDO(
			USB_VID_GOOGLE,
			1, /* Structured VDM */
			VDO_SVDM_VERS(1) |
			VDO_CMDT(CMDT_RSP_ACK) |
			CMD_DISCOVER_IDENT);

		/* ID Header VDO */
		payload[1] = VDO_IDH(
			0, /* Not a USB Host */
			1, /* Capable of being enumerated as USB Device */
			IDH_PTYPE_VPD,
			0, /* Modal Operation Not Supported */
			USB_VID_GOOGLE);

		/* Cert State VDO */
		payload[2] = 0;

		/* Product VDO */
		payload[3] = VDO_PRODUCT(
			CONFIG_USB_PID,
			0); /* USB bcdDevice */

		/* VPD VDO */
		payload[4] = VDO_VPD(
			VPD_HW_VERSION,
			VPD_FW_VERSION,
			VPD_MAX_VBUS_20V,
			VPD_VBUS_IMP(VPD_VBUS_IMPEDANCE),
			VPD_GND_IMP(VPD_GND_IMPEDANCE),
#ifdef CONFIG_USB_TYPEC_VPD_CT
			VPD_CTS_SUPPORTED
#else
			VPD_CTS_NOT_SUPPORTED
#endif
		);

		/* 20 bytes, 5 data objects */
		emsg[port].len = 20;

#ifdef CONFIG_USB_PD_REV30
		/* Use same revision */
		emsg[port].rev = PD_HEADER_REV(header);
#else
		emsg[port].rev = PD_REV20;
#endif

		/* Send the ACK */
		prl_send_data_msg(port, TCPC_TX_SOP_PRIME,
					PD_DATA_VENDOR_DEF);
	}

	return 0;
}

static unsigned int pe_vpd_request_exit(int port)
{
	return 0;
}
#endif /* CONFIG_USB_TYPEC_VPD || CONFIG_USB_TYPEC_VPD_CT */

static unsigned int get_super_state(int port)
{
	return RUN_SUPER;
}
