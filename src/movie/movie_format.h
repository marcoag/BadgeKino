#ifndef __MOVIE_FORMAT_H__
#define __MOVIE_FORMAT_H__

/* The stored movie and the upload protocol of the movie firmware.
 * No hardware includes: this file is also built for the host tests. */

#include <stdint.h>

#define MOVIE_COLS            (44)
#define MOVIE_ROWS            (11)
/* 44 x 11 bits. Column x, row y is bit x * 11 + y, least significant first. */
#define MOVIE_FRAME_BYTES     (61)

/* Flash layout: firmware below MOVIE_BASE, the movie up to the end of the
 * program flash. The first page of the movie area holds the header. */
#define MOVIE_BASE            (0x10000u)
#define MOVIE_END             (0x70000u)
#define MOVIE_PAGE            (256u)
#define MOVIE_BLOCK           (4096u)
#define MOVIE_PAYLOAD_ADDR    (MOVIE_BASE + MOVIE_PAGE)
#define MOVIE_CAPACITY        (MOVIE_END - MOVIE_PAYLOAD_ADDR)

#define MOVIE_MAGIC           "BDGMOVIE"
#define MOVIE_STATUS_MAGIC    "BDGMSTAT"
#define MOVIE_MAGIC_LEN       (8)
#define MOVIE_VERSION         (1)
#define MOVIE_FORMAT_RAW      (0)
#define MOVIE_HEADER_LEN      (28)
#define MOVIE_REPORT_LEN      (64)

/* Frame period limits: 100 frames per second down to one frame in 10 s */
#define MOVIE_PERIOD_MIN_US   (10000u)
#define MOVIE_PERIOD_MAX_US   (10000000u)

enum movie_status {
	MOVIE_ST_ACCEPTED = 0, /* start report taken, send the payload */
	MOVIE_ST_DONE,         /* movie stored and checked */
	MOVIE_ST_TOO_LARGE,
	MOVIE_ST_UNSUPPORTED,  /* version, format, size or frame period */
	MOVIE_ST_CRC_MISMATCH,
	MOVIE_ST_FLASH_FAILED, /* erase or write refused, e.g. write protection */
	MOVIE_ST_TIMEOUT,      /* the payload stopped coming */
};

typedef struct {
	uint8_t  version;
	uint8_t  format;
	uint8_t  width;
	uint8_t  height;
	uint32_t period_us;
	uint32_t frame_count;
	uint32_t payload_len;
	uint32_t crc;
} movie_header_t;

/* Both take the 28 header bytes as stored in flash and as sent in the start
 * report. movie_header_parse() returns 0 when the magic does not match. */
int movie_header_parse(const uint8_t *raw, movie_header_t *h);
void movie_header_pack(const movie_header_t *h, uint8_t *raw);

/* MOVIE_ST_ACCEPTED when this firmware can store and play it */
int movie_header_check(const movie_header_t *h, uint32_t capacity);

/* A start report is a header followed by nothing but zeros */
int movie_is_start_report(const uint8_t *report);

void movie_status_pack(uint8_t *report, uint8_t status, uint32_t capacity,
			uint32_t received);

/* One stored frame to one 16 bit value per column, bit 0 is the top row */
void movie_frame_unpack(const uint8_t *frame, uint16_t *cols);

/* CRC-32 as in zlib. Start with crc = 0, feed the data in any split. */
uint32_t movie_crc32(uint32_t crc, const uint8_t *data, uint32_t len);

#endif /* __MOVIE_FORMAT_H__ */
