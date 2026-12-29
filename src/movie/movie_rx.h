#ifndef __MOVIE_RX_H__
#define __MOVIE_RX_H__

/* Upload of a movie: takes the 64 byte reports one at a time and stores the
 * movie through the given operations. No hardware includes: this file is
 * also built for the host tests. */

#include <stdint.h>

#include "movie_format.h"

#define MOVIE_RX_TIMEOUT_MS   (5000u)

enum movie_rx_event {
	MOVIE_RX_STARTED, /* the stored movie is gone from here on */
	MOVIE_RX_DONE,    /* a new movie is stored */
	MOVIE_RX_FAILED,  /* no movie is stored */
};

typedef struct {
	/* Both return 0 on success. addr is block or page aligned, page holds
	 * MOVIE_PAGE bytes and is aligned to 4 bytes. */
	int (*erase_block)(uint32_t addr);
	int (*write_page)(uint32_t addr, const uint8_t *page);
	void (*read)(uint32_t addr, uint8_t *buf, uint32_t len);
	/* A report of MOVIE_REPORT_LEN bytes for the host */
	void (*send_status)(const uint8_t *report);
	void (*event)(int event);
} movie_rx_ops_t;

void movie_rx_init(const movie_rx_ops_t *ops);
/* One report of MOVIE_REPORT_LEN bytes from the host */
void movie_rx_feed(const uint8_t *report, uint32_t now_ms);
/* Call regularly: gives up on an upload that stopped */
void movie_rx_tick(uint32_t now_ms);

int movie_rx_active(void);
/* Bytes stored so far and bytes expected, for a progress display */
void movie_rx_progress(uint32_t *received, uint32_t *total);

#endif /* __MOVIE_RX_H__ */
