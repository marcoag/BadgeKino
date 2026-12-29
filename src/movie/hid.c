#include <stdint.h>
#include <string.h>

#include "CH58x_common.h"

#include "../usb/utils.h"
#include "hid.h"

#define EP_NUM   (1)
#define IF_NUM   (0)
#define REPORT   (64)

/* Received reports wait here for the main loop. The endpoint answers NAK
 * while there is no room for another one, so the host waits and nothing is
 * dropped, however long a flash erase takes. */
#define QUEUE_LEN (8)
static uint8_t queue[QUEUE_LEN][REPORT];
static volatile uint8_t q_head, q_tail, q_count;

static __attribute__((aligned(4))) uint8_t ep_buf[REPORT + REPORT];
static uint8_t *const ep_out = ep_buf;
static uint8_t *const ep_in = ep_buf + REPORT;

static USB_ITF_DESCR if_desc = {
	.bLength = sizeof(USB_ITF_DESCR),
	.bDescriptorType = USB_DESCR_TYP_INTERF,
	.bInterfaceNumber = IF_NUM,
	.bAlternateSetting = 0,
	.bNumEndpoints = 2,
	.bInterfaceClass = 0x03, /* HID class */
	.bInterfaceSubClass = 0,
	.bInterfaceProtocol = 0,
	.iInterface = 0
};

static USB_HID_DESCR hid_desc = {
	.bLength = sizeof(USB_HID_DESCR),
	.bDescriptorType = USB_DESCR_TYP_HID,
	.bcdHID = 0x0100,
	.bCountryCode = 0x00,
	.bNumDescriptors = 0x01,
	.bDescriptorTypeX = 0x22,
	.wDescriptorLengthL = 0x22,
	.wDescriptorLengthH = 0x00
};

static USB_ENDP_DESCR in_ep_desc = {
	.bLength = sizeof(USB_ENDP_DESCR),
	.bDescriptorType = USB_DESCR_TYP_ENDP,
	.bEndpointAddress = 0x80 | EP_NUM,
	.bmAttributes = 0x03, /* interrupt */
	.wMaxPacketSize = REPORT,
	.bInterval = 10 /* ms */
};

static USB_ENDP_DESCR out_ep_desc = {
	.bLength = sizeof(USB_ENDP_DESCR),
	.bDescriptorType = USB_DESCR_TYP_ENDP,
	.bEndpointAddress = EP_NUM,
	.bmAttributes = 0x03, /* interrupt */
	.wMaxPacketSize = REPORT,
	.bInterval = 1 /* ms: 64 kB/s at most */
};

static const uint8_t report_desc[] = {
	0x06, 0x00, 0xFF,  // Usage Page (Vendor Defined 0xFF00)
	0x09, 0x01,        // Usage (0x01)
	0xA1, 0x01,        // Collection (Application)

	/* IN */
	0x09, 0x02,        //   Usage (0x02)
	0x15, 0x00,        //   Logical Minimum (0)
	0x26, 0x00, 0xFF,  //   Logical Maximum (-256)
	0x75, 0x08,        //   Report Size (8)
	0x95, 0x40,        //   Report Count (64)
	0x81, 0x06,        //   INPUT

	/* OUT */
	0x09, 0x02,        //   Usage (0x02)
	0x15, 0x00,        //   Logical Minimum (0)
	0x26, 0x00, 0xFF,  //   Logical Maximum (-256)
	0x75, 0x08,        //   Report Size (8)
	0x95, 0x40,        //   Report Count (64)
	0x91, 0x06,        //   OUTPUT

	0xC0,              // End Collection
};

static void hid_request_handler(USB_SETUP_REQ *request)
{
	static uint8_t report_val, idle_val;
	uint16_t type = request->wValue >> 8;

	switch (request->bRequest) {
	case USB_GET_DESCRIPTOR:
		if (type == USB_DESCR_TYP_REPORT)
			ctrl_start_load_block((void *)report_desc,
					sizeof(report_desc));
		break;
	case HID_GET_IDLE:
		ctrl_start_load_block(&idle_val, 1);
		break;
	case HID_GET_PROTOCOL:
		ctrl_start_load_block(&report_val, 1);
		break;
	case HID_SET_REPORT:
	case HID_SET_IDLE:
		ctrl_ack();
		break;
	default:
		break;
	}
}

static inline void set_rx_response(uint8_t res)
{
	R8_UEP1_CTRL = (R8_UEP1_CTRL & ~MASK_UEP_R_RES) | res;
}

static inline void set_tx_response(uint8_t res)
{
	R8_UEP1_CTRL = (R8_UEP1_CTRL & ~MASK_UEP_T_RES) | res;
}

/* Called from the USB interrupt */
static void ep_handler()
{
	uint8_t st = R8_USB_INT_ST;

	switch (st & MASK_UIS_TOKEN) {
	case UIS_TOKEN_OUT:
		// A repeated packet has the wrong toggle: it is already stored
		if (!(st & RB_UIS_TOG_OK))
			break;
		R8_UEP1_CTRL ^= RB_UEP_R_TOG;

		// There is room: otherwise the endpoint would have said NAK
		if (R8_USB_RX_LEN < REPORT)
			memset(queue[q_head] + R8_USB_RX_LEN, 0,
					REPORT - R8_USB_RX_LEN);
		memcpy(queue[q_head], ep_out,
				R8_USB_RX_LEN < REPORT ? R8_USB_RX_LEN : REPORT);
		q_head = (q_head + 1) % QUEUE_LEN;
		q_count++;
		if (q_count >= QUEUE_LEN)
			set_rx_response(UEP_R_RES_NAK);
		break;

	case UIS_TOKEN_IN:
		// The report was fetched. Nothing more to offer.
		R8_UEP1_CTRL ^= RB_UEP_T_TOG;
		set_tx_response(UEP_T_RES_NAK);
		break;

	default:
		break;
	}
}

int hid_read(uint8_t *buf)
{
	if (q_count == 0)
		return 0;

	memcpy(buf, queue[q_tail], REPORT);

	PFIC_DisableIRQ(USB_IRQn);
	q_tail = (q_tail + 1) % QUEUE_LEN;
	q_count--;
	set_rx_response(UEP_R_RES_ACK);
	PFIC_EnableIRQ(USB_IRQn);
	return 1;
}

void hid_reset(void)
{
	q_head = 0;
	q_tail = 0;
	q_count = 0;
	// DATA0 next in both directions, nothing on offer
	R8_UEP1_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
}

void hid_send(const uint8_t *report)
{
	// Withdraw a report that is still on offer. If the host has just
	// fetched it, the interrupt for that is handled before the new one is
	// loaded. Otherwise it would take the new one for the fetched one.
	PFIC_DisableIRQ(USB_IRQn);
	set_tx_response(UEP_T_RES_NAK);
	PFIC_EnableIRQ(USB_IRQn);

	PFIC_DisableIRQ(USB_IRQn);
	memcpy(ep_in, report, REPORT);
	R8_UEP1_T_LEN = REPORT;
	set_tx_response(UEP_T_RES_ACK);
	PFIC_EnableIRQ(USB_IRQn);
}

void hiddev_init(void)
{
	cfg_desc_append(&if_desc);
	cfg_desc_append(&hid_desc);
	cfg_desc_append(&in_ep_desc);
	cfg_desc_append(&out_ep_desc);

	if_cb_register(IF_NUM, hid_request_handler);
	ep_cb_register(EP_NUM, ep_handler);

	dma_register(EP_NUM, ep_out);
}
