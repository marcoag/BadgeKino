#include <string.h>

#include "movie_rx.h"

static const movie_rx_ops_t *ops;

static int receiving;
static movie_header_t header;
static uint32_t received;  // payload bytes taken from the host
static uint32_t written;   // payload bytes in flash
static uint32_t last_ms;

static __attribute__((aligned(4))) uint8_t page[MOVIE_PAGE];
static uint32_t page_fill;

static void status(int st)
{
	uint8_t report[MOVIE_REPORT_LEN];
	movie_status_pack(report, st, MOVIE_CAPACITY, received);
	ops->send_status(report);
}

static void fail(int st)
{
	receiving = 0;
	status(st);
	ops->event(MOVIE_RX_FAILED);
}

static void start(const uint8_t *report, uint32_t now_ms)
{
	movie_header_t h;
	movie_header_parse(report, &h);

	int st = movie_header_check(&h, MOVIE_CAPACITY);
	if (st != MOVIE_ST_ACCEPTED) {
		// Refused before anything was touched: an upload that was running
		// goes on, a stored movie stays.
		uint8_t answer[MOVIE_REPORT_LEN];
		movie_status_pack(answer, st, MOVIE_CAPACITY, 0);
		ops->send_status(answer);
		return;
	}

	header = h;
	received = 0;
	written = 0;
	page_fill = 0;
	last_ms = now_ms;
	receiving = 1;
	ops->event(MOVIE_RX_STARTED);

	// The header goes first. Without it there is no movie, whatever is left
	// of the frames.
	if (ops->erase_block(MOVIE_BASE)) {
		fail(MOVIE_ST_FLASH_FAILED);
		return;
	}
	status(MOVIE_ST_ACCEPTED);
}

static int flush_page(void)
{
	uint32_t addr = MOVIE_PAYLOAD_ADDR + written;

	// The first block was erased together with the header
	if (addr % MOVIE_BLOCK == 0 && ops->erase_block(addr))
		return -1;

	memset(page + page_fill, 0xff, MOVIE_PAGE - page_fill);
	if (ops->write_page(addr, page))
		return -1;

	written += page_fill;
	page_fill = 0;
	return 0;
}

static uint32_t stored_crc(void)
{
	uint32_t crc = 0;
	for (uint32_t offs = 0; offs < header.payload_len; offs += MOVIE_PAGE) {
		uint32_t len = header.payload_len - offs;
		if (len > MOVIE_PAGE)
			len = MOVIE_PAGE;
		ops->read(MOVIE_PAYLOAD_ADDR + offs, page, len);
		crc = movie_crc32(crc, page, len);
	}
	return crc;
}

static void finish(void)
{
	if (stored_crc() != header.crc) {
		fail(MOVIE_ST_CRC_MISMATCH);
		return;
	}

	memset(page, 0xff, MOVIE_PAGE);
	movie_header_pack(&header, page);
	if (ops->write_page(MOVIE_BASE, page)) {
		fail(MOVIE_ST_FLASH_FAILED);
		return;
	}
	// Only a header that can be read back makes it a movie
	uint8_t stored[MOVIE_HEADER_LEN];
	ops->read(MOVIE_BASE, stored, MOVIE_HEADER_LEN);
	if (memcmp(stored, page, MOVIE_HEADER_LEN)) {
		fail(MOVIE_ST_FLASH_FAILED);
		return;
	}

	receiving = 0;
	status(MOVIE_ST_DONE);
	ops->event(MOVIE_RX_DONE);
}

void movie_rx_init(const movie_rx_ops_t *o)
{
	ops = o;
	receiving = 0;
	received = 0;
	written = 0;
	page_fill = 0;
}

void movie_rx_feed(const uint8_t *report, uint32_t now_ms)
{
	if (movie_is_start_report(report)) {
		start(report, now_ms);
		return;
	}
	if (!receiving)
		return;

	last_ms = now_ms;

	uint32_t len = header.payload_len - received;
	if (len > MOVIE_REPORT_LEN)
		len = MOVIE_REPORT_LEN;

	while (len) {
		uint32_t n = MOVIE_PAGE - page_fill;
		if (n > len)
			n = len;
		memcpy(page + page_fill, report, n);
		page_fill += n;
		report += n;
		received += n;
		len -= n;

		if (page_fill == MOVIE_PAGE || received == header.payload_len) {
			if (flush_page()) {
				fail(MOVIE_ST_FLASH_FAILED);
				return;
			}
		}
	}

	if (received == header.payload_len)
		finish();
}

void movie_rx_tick(uint32_t now_ms)
{
	if (receiving && now_ms - last_ms >= MOVIE_RX_TIMEOUT_MS)
		fail(MOVIE_ST_TIMEOUT);
}

int movie_rx_active(void)
{
	return receiving;
}

void movie_rx_progress(uint32_t *rx, uint32_t *total)
{
	*rx = received;
	*total = receiving ? header.payload_len : 0;
}
