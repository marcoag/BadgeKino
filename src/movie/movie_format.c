#include <string.h>

#include "movie_format.h"

static uint32_t get32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v;
	p[1] = v >> 8;
	p[2] = v >> 16;
	p[3] = v >> 24;
}

int movie_header_parse(const uint8_t *raw, movie_header_t *h)
{
	if (memcmp(raw, MOVIE_MAGIC, MOVIE_MAGIC_LEN))
		return 0;
	h->version = raw[8];
	h->format = raw[9];
	h->width = raw[10];
	h->height = raw[11];
	h->period_us = get32(raw + 12);
	h->frame_count = get32(raw + 16);
	h->payload_len = get32(raw + 20);
	h->crc = get32(raw + 24);
	return 1;
}

void movie_header_pack(const movie_header_t *h, uint8_t *raw)
{
	memcpy(raw, MOVIE_MAGIC, MOVIE_MAGIC_LEN);
	raw[8] = h->version;
	raw[9] = h->format;
	raw[10] = h->width;
	raw[11] = h->height;
	put32(raw + 12, h->period_us);
	put32(raw + 16, h->frame_count);
	put32(raw + 20, h->payload_len);
	put32(raw + 24, h->crc);
}

int movie_header_check(const movie_header_t *h, uint32_t capacity)
{
	if (h->version != MOVIE_VERSION || h->format != MOVIE_FORMAT_RAW
			|| h->width != MOVIE_COLS || h->height != MOVIE_ROWS)
		return MOVIE_ST_UNSUPPORTED;
	if (h->period_us < MOVIE_PERIOD_MIN_US
			|| h->period_us > MOVIE_PERIOD_MAX_US)
		return MOVIE_ST_UNSUPPORTED;
	if (h->frame_count == 0)
		return MOVIE_ST_UNSUPPORTED;
	// Checked before the multiplication, which must not overflow
	if (h->frame_count > capacity / MOVIE_FRAME_BYTES)
		return MOVIE_ST_TOO_LARGE;
	if (h->payload_len != h->frame_count * MOVIE_FRAME_BYTES)
		return MOVIE_ST_UNSUPPORTED;
	return MOVIE_ST_ACCEPTED;
}

int movie_is_start_report(const uint8_t *report)
{
	if (memcmp(report, MOVIE_MAGIC, MOVIE_MAGIC_LEN))
		return 0;
	for (int i = MOVIE_HEADER_LEN; i < MOVIE_REPORT_LEN; i++) {
		if (report[i])
			return 0;
	}
	return 1;
}

void movie_status_pack(uint8_t *report, uint8_t status, uint32_t capacity,
			uint32_t received)
{
	memset(report, 0, MOVIE_REPORT_LEN);
	memcpy(report, MOVIE_STATUS_MAGIC, MOVIE_MAGIC_LEN);
	report[8] = status;
	report[9] = MOVIE_VERSION;
	put32(report + 12, capacity);
	put32(report + 16, received);
}

void movie_frame_unpack(const uint8_t *frame, uint16_t *cols)
{
	uint32_t bit = 0;
	for (int x = 0; x < MOVIE_COLS; x++) {
		// 11 bits never span more than three bytes
		uint32_t i = bit >> 3;
		uint32_t v = frame[i] | (frame[i + 1] << 8);
		if (i + 2 < MOVIE_FRAME_BYTES)
			v |= (uint32_t)frame[i + 2] << 16;
		cols[x] = (v >> (bit & 7)) & ((1 << MOVIE_ROWS) - 1);
		bit += MOVIE_ROWS;
	}
}

uint32_t movie_crc32(uint32_t crc, const uint8_t *data, uint32_t len)
{
	static const uint32_t table[16] = {
		0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
		0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
		0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
		0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
	};
	crc = ~crc;
	while (len--) {
		crc ^= *data++;
		crc = table[crc & 0x0f] ^ (crc >> 4);
		crc = table[crc & 0x0f] ^ (crc >> 4);
	}
	return ~crc;
}
