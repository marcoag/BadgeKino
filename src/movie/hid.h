#ifndef __MOVIE_HID_H__
#define __MOVIE_HID_H__

#include <stdint.h>

/* The HID interface of the movie firmware: 64 byte reports both ways, with
 * the host held back (NAK) while the received reports are not taken. */

void hiddev_init(void);

/* The host starts again with the first report on either side: after a bus
 * reset and when it sets the configuration. Called from the USB interrupt. */
void hid_reset(void);

/* Next received report into buf (64 bytes). 0 when there is none. */
int hid_read(uint8_t *buf);

/* Offer a 64 byte report to the host. It replaces one that was not fetched
 * yet and stays on offer until the host reads it. Does not wait. */
void hid_send(const uint8_t *report);

#endif /* __MOVIE_HID_H__ */
