/* Host tests for the hardware independent parts of the movie firmware.
 * Run with: make -C tests/movie */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "movie_format.h"
#include "movie_rx.h"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

/* --- a fake flash and a fake host ---------------------------------------- */

static uint8_t flash[MOVIE_END];
static int erases, writes;
static int fail_erase_at = -1; // number of the erase that fails
static int fail_writes;
static int corrupt_writes;
static int lose_header;

static uint8_t last_status[MOVIE_REPORT_LEN];
static int statuses;
static int events[16], event_count;

static int fake_erase(uint32_t addr)
{
	CHECK(addr % MOVIE_BLOCK == 0);
	CHECK(addr >= MOVIE_BASE && addr + MOVIE_BLOCK <= MOVIE_END);
	if (erases++ == fail_erase_at)
		return 1;
	memset(flash + addr, 0xff, MOVIE_BLOCK);
	return 0;
}

static int fake_write(uint32_t addr, const uint8_t *page)
{
	CHECK(addr % MOVIE_PAGE == 0);
	CHECK(addr >= MOVIE_BASE && addr + MOVIE_PAGE <= MOVIE_END);
	CHECK(((uintptr_t)page & 3) == 0);
	writes++;
	if (fail_writes)
		return 1;
	// Flash can only clear bits: writing where nothing was erased shows
	for (uint32_t i = 0; i < MOVIE_PAGE; i++)
		flash[addr + i] &= page[i];
	if (corrupt_writes && addr != MOVIE_BASE)
		flash[addr] ^= 0x01;
	if (lose_header && addr == MOVIE_BASE)
		flash[addr + 20] = 0;
	return 0;
}

static void fake_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
	memcpy(buf, flash + addr, len);
}

static void fake_status(const uint8_t *report)
{
	memcpy(last_status, report, MOVIE_REPORT_LEN);
	statuses++;
}

static void fake_event(int event)
{
	if (event_count < 16)
		events[event_count++] = event;
}

static const movie_rx_ops_t ops = {
	fake_erase, fake_write, fake_read, fake_status, fake_event,
};

static void reset(void)
{
	memset(flash, 0xa5, sizeof(flash)); // not erased
	erases = writes = statuses = event_count = 0;
	fail_erase_at = -1;
	fail_writes = corrupt_writes = lose_header = 0;
	memset(last_status, 0, sizeof(last_status));
	movie_rx_init(&ops);
}

static uint8_t *make_payload(uint32_t frames)
{
	uint8_t *p = malloc(frames * MOVIE_FRAME_BYTES);
	for (uint32_t i = 0; i < frames * MOVIE_FRAME_BYTES; i++)
		p[i] = (i * 31 + (i >> 8)) & 0xff;
	return p;
}

static void start_report(uint8_t *report, uint32_t frames,
			const uint8_t *payload)
{
	movie_header_t h = {
		.version = MOVIE_VERSION,
		.format = MOVIE_FORMAT_RAW,
		.width = MOVIE_COLS,
		.height = MOVIE_ROWS,
		.period_us = 40000,
		.frame_count = frames,
		.payload_len = frames * MOVIE_FRAME_BYTES,
		.crc = movie_crc32(0, payload, frames * MOVIE_FRAME_BYTES),
	};
	memset(report, 0, MOVIE_REPORT_LEN);
	movie_header_pack(&h, report);
}

static void send_payload(const uint8_t *payload, uint32_t len, uint32_t now)
{
	for (uint32_t offs = 0; offs < len; offs += MOVIE_REPORT_LEN) {
		uint8_t report[MOVIE_REPORT_LEN] = {0};
		uint32_t n = len - offs;
		if (n > MOVIE_REPORT_LEN)
			n = MOVIE_REPORT_LEN;
		memcpy(report, payload + offs, n);
		movie_rx_feed(report, now);
	}
}

/* --- tests --------------------------------------------------------------- */

static void test_crc(void)
{
	CHECK(movie_crc32(0, (const uint8_t *)"123456789", 9) == 0xcbf43926);
	// In two parts
	uint32_t crc = movie_crc32(0, (const uint8_t *)"1234", 4);
	CHECK(movie_crc32(crc, (const uint8_t *)"56789", 5) == 0xcbf43926);
}

static void test_frame_unpack(void)
{
	/* Pixel (x, y) is lit when (x * 7 + y * 3) % 5 == 0. The same bytes
	 * are in tests/test_lednamebadge_movie.py of led-name-badge-ls32. */
	static const char *hex =
		"211402211002a1100a811008815008854008844028844220044220144221"
		"100221100aa110088110088550088440088442280442200442211402211002";
	uint8_t frame[MOVIE_FRAME_BYTES];
	for (int i = 0; i < MOVIE_FRAME_BYTES; i++) {
		unsigned v;
		sscanf(hex + 2 * i, "%2x", &v);
		frame[i] = v;
	}

	uint16_t cols[MOVIE_COLS];
	movie_frame_unpack(frame, cols);
	for (int x = 0; x < MOVIE_COLS; x++) {
		uint16_t expected = 0;
		for (int y = 0; y < MOVIE_ROWS; y++) {
			if ((x * 7 + y * 3) % 5 == 0)
				expected |= 1 << y;
		}
		CHECK(cols[x] == expected);
	}

	// All lit, and nothing read past the frame
	memset(frame, 0xff, sizeof(frame));
	movie_frame_unpack(frame, cols);
	for (int x = 0; x < MOVIE_COLS; x++)
		CHECK(cols[x] == 0x7ff);
}

static void test_header(void)
{
	movie_header_t h = {
		MOVIE_VERSION, MOVIE_FORMAT_RAW, MOVIE_COLS, MOVIE_ROWS,
		40000, 5477, 5477 * MOVIE_FRAME_BYTES, 0x12345678,
	};
	uint8_t raw[MOVIE_REPORT_LEN] = {0};
	movie_header_pack(&h, raw);

	static const uint8_t expected[MOVIE_HEADER_LEN] = {
		'B', 'D', 'G', 'M', 'O', 'V', 'I', 'E', 1, 0, 44, 11,
		0x40, 0x9c, 0x00, 0x00, 0x65, 0x15, 0x00, 0x00,
		0x11, 0x19, 0x05, 0x00, 0x78, 0x56, 0x34, 0x12,
	};
	CHECK(!memcmp(raw, expected, MOVIE_HEADER_LEN));

	movie_header_t back;
	CHECK(movie_header_parse(raw, &back));
	CHECK(!memcmp(&back, &h, sizeof(h)));
	CHECK(movie_header_check(&back, MOVIE_CAPACITY) == MOVIE_ST_ACCEPTED);
	CHECK(movie_is_start_report(raw));

	raw[40] = 1; // frame data that happens to start like a header
	CHECK(!movie_is_start_report(raw));
	raw[40] = 0;
	raw[0] = 'w';
	CHECK(!movie_is_start_report(raw));
	CHECK(!movie_header_parse(raw, &back));

	// Erased flash is not a movie
	memset(raw, 0xff, sizeof(raw));
	CHECK(!movie_header_parse(raw, &back));

	movie_header_t bad = h;
	bad.frame_count = MOVIE_CAPACITY / MOVIE_FRAME_BYTES + 1;
	bad.payload_len = bad.frame_count * MOVIE_FRAME_BYTES;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_TOO_LARGE);
	bad.frame_count = 0xffffffff;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_TOO_LARGE);
	bad = h; bad.frame_count = MOVIE_CAPACITY / MOVIE_FRAME_BYTES;
	bad.payload_len = bad.frame_count * MOVIE_FRAME_BYTES;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_ACCEPTED);
	bad = h; bad.payload_len++;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
	bad = h; bad.format = 1;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
	bad = h; bad.version = 2;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
	bad = h; bad.width = 48;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
	bad = h; bad.frame_count = 0; bad.payload_len = 0;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
	bad = h; bad.period_us = 9999;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
	bad = h; bad.period_us = 10000001;
	CHECK(movie_header_check(&bad, MOVIE_CAPACITY) == MOVIE_ST_UNSUPPORTED);
}

static void check_stored(const uint8_t *payload, uint32_t frames)
{
	movie_header_t h;
	CHECK(movie_header_parse(flash + MOVIE_BASE, &h));
	CHECK(h.frame_count == frames);
	CHECK(h.period_us == 40000);
	CHECK(!memcmp(flash + MOVIE_PAYLOAD_ADDR, payload,
			frames * MOVIE_FRAME_BYTES));
	// The rest of the header page stays erased
	for (uint32_t i = MOVIE_HEADER_LEN; i < MOVIE_PAGE; i++)
		CHECK(flash[MOVIE_BASE + i] == 0xff);
}

static void upload_ok(uint32_t frames)
{
	reset();
	uint8_t *payload = make_payload(frames);
	uint8_t report[MOVIE_REPORT_LEN];
	start_report(report, frames, payload);

	movie_rx_feed(report, 0);
	CHECK(statuses == 1);
	CHECK(!memcmp(last_status, MOVIE_STATUS_MAGIC, MOVIE_MAGIC_LEN));
	CHECK(last_status[8] == MOVIE_ST_ACCEPTED);
	CHECK(last_status[9] == MOVIE_VERSION);
	uint32_t capacity = last_status[12] | (last_status[13] << 8)
			| (last_status[14] << 16) | (last_status[15] << 24);
	CHECK(capacity == MOVIE_CAPACITY);
	CHECK(movie_rx_active());
	CHECK(event_count == 1 && events[0] == MOVIE_RX_STARTED);
	// From the accepted start on there is no movie
	movie_header_t h;
	CHECK(!movie_header_parse(flash + MOVIE_BASE, &h));

	send_payload(payload, frames * MOVIE_FRAME_BYTES, 10);
	CHECK(statuses == 2);
	CHECK(last_status[8] == MOVIE_ST_DONE);
	CHECK(!movie_rx_active());
	CHECK(event_count == 2 && events[1] == MOVIE_RX_DONE);
	check_stored(payload, frames);

	// Only the blocks that are used were erased
	uint32_t end = MOVIE_PAYLOAD_ADDR + frames * MOVIE_FRAME_BYTES;
	CHECK(erases == (int)((end - MOVIE_BASE + MOVIE_BLOCK - 1) / MOVIE_BLOCK));
	if (end + MOVIE_BLOCK <= MOVIE_END) {
		uint32_t next_block = (end + MOVIE_BLOCK - 1) / MOVIE_BLOCK
				* MOVIE_BLOCK;
		CHECK(flash[next_block] == 0xa5);
	}

	// More reports after the end do nothing
	uint8_t more[128];
	memset(more, 0x55, sizeof(more));
	send_payload(more, sizeof(more), 20);
	CHECK(statuses == 2 && event_count == 2);
	free(payload);
}

static void test_upload(void)
{
	upload_ok(1);     // less than one report
	upload_ok(4);     // less than one page
	upload_ok(21);    // 1281 bytes
	upload_ok(63);    // ends exactly at the end of the first block
	upload_ok(64);    // 3904 bytes, into the second block
	upload_ok(256);   // a whole number of pages
	upload_ok(5477);  // Bad Apple
	upload_ok(MOVIE_CAPACITY / MOVIE_FRAME_BYTES); // all there is
}

static void test_refused(void)
{
	reset();
	uint8_t *payload = make_payload(4);
	uint8_t report[MOVIE_REPORT_LEN];
	start_report(report, 4, payload);
	report[9] = 7; // an unknown format

	movie_rx_feed(report, 0);
	CHECK(statuses == 1 && last_status[8] == MOVIE_ST_UNSUPPORTED);
	CHECK(!movie_rx_active());
	CHECK(erases == 0 && writes == 0 && event_count == 0);

	// A legacy upload and other data are ignored
	memset(report, 0, sizeof(report));
	memcpy(report, "wang", 4);
	movie_rx_feed(report, 0);
	send_payload(payload, 4 * MOVIE_FRAME_BYTES, 0);
	CHECK(statuses == 1 && erases == 0 && writes == 0);
	free(payload);
}

static void test_crc_mismatch(void)
{
	reset();
	uint8_t *payload = make_payload(100);
	uint8_t report[MOVIE_REPORT_LEN];
	start_report(report, 100, payload);
	corrupt_writes = 1;

	movie_rx_feed(report, 0);
	send_payload(payload, 100 * MOVIE_FRAME_BYTES, 0);
	CHECK(last_status[8] == MOVIE_ST_CRC_MISMATCH);
	CHECK(!movie_rx_active());
	CHECK(event_count == 2 && events[1] == MOVIE_RX_FAILED);
	movie_header_t h;
	CHECK(!movie_header_parse(flash + MOVIE_BASE, &h));
	free(payload);
}

static void test_flash_failures(void)
{
	uint8_t *payload = make_payload(200);
	uint8_t report[MOVIE_REPORT_LEN];
	start_report(report, 200, payload);
	movie_header_t h;

	// The very first erase: write protection
	reset();
	fail_erase_at = 0;
	movie_rx_feed(report, 0);
	CHECK(statuses == 1 && last_status[8] == MOVIE_ST_FLASH_FAILED);
	CHECK(!movie_rx_active());
	CHECK(event_count == 2 && events[1] == MOVIE_RX_FAILED);
	send_payload(payload, 200 * MOVIE_FRAME_BYTES, 0);
	CHECK(statuses == 1 && writes == 0);

	// A later erase
	reset();
	fail_erase_at = 2;
	movie_rx_feed(report, 0);
	send_payload(payload, 200 * MOVIE_FRAME_BYTES, 0);
	CHECK(last_status[8] == MOVIE_ST_FLASH_FAILED);
	CHECK(!movie_header_parse(flash + MOVIE_BASE, &h));

	// A write
	reset();
	fail_writes = 1;
	movie_rx_feed(report, 0);
	CHECK(last_status[8] == MOVIE_ST_ACCEPTED);
	send_payload(payload, 200 * MOVIE_FRAME_BYTES, 0);
	CHECK(statuses == 2 && last_status[8] == MOVIE_ST_FLASH_FAILED);
	CHECK(writes == 1);
	CHECK(!movie_header_parse(flash + MOVIE_BASE, &h));

	// The header does not read back as written
	reset();
	lose_header = 1;
	movie_rx_feed(report, 0);
	send_payload(payload, 200 * MOVIE_FRAME_BYTES, 0);
	CHECK(last_status[8] == MOVIE_ST_FLASH_FAILED);
	CHECK(events[event_count - 1] == MOVIE_RX_FAILED);
	free(payload);
}

static void test_timeout_and_restart(void)
{
	reset();
	uint8_t *payload = make_payload(100);
	uint8_t report[MOVIE_REPORT_LEN];
	start_report(report, 100, payload);
	movie_header_t h;

	movie_rx_feed(report, 1000);
	send_payload(payload, 640, 2000);
	movie_rx_tick(2000 + MOVIE_RX_TIMEOUT_MS - 1);
	CHECK(movie_rx_active());
	movie_rx_tick(2000 + MOVIE_RX_TIMEOUT_MS);
	CHECK(!movie_rx_active());
	CHECK(last_status[8] == MOVIE_ST_TIMEOUT);
	CHECK(events[event_count - 1] == MOVIE_RX_FAILED);
	CHECK(!movie_header_parse(flash + MOVIE_BASE, &h));
	int n = statuses;
	movie_rx_tick(900000);
	CHECK(statuses == n);

	// The clock wraps around
	reset();
	movie_rx_feed(report, 0xfffffff0u);
	movie_rx_tick(0x10);
	CHECK(movie_rx_active());

	// A start in the middle of an upload begins again
	reset();
	movie_rx_feed(report, 0);
	send_payload(payload, 1280, 0);
	movie_rx_feed(report, 0);
	CHECK(last_status[8] == MOVIE_ST_ACCEPTED);
	send_payload(payload, 100 * MOVIE_FRAME_BYTES, 0);
	CHECK(last_status[8] == MOVIE_ST_DONE);
	check_stored(payload, 100);

	// A second movie replaces the first, a shorter one too
	uint8_t *shorter = make_payload(3);
	shorter[0] ^= 0xff;
	start_report(report, 3, shorter);
	movie_rx_feed(report, 0);
	send_payload(shorter, 3 * MOVIE_FRAME_BYTES, 0);
	CHECK(last_status[8] == MOVIE_ST_DONE);
	check_stored(shorter, 3);
	free(shorter);
	free(payload);
}

int main(void)
{
	test_crc();
	test_frame_unpack();
	test_header();
	test_upload();
	test_refused();
	test_crc_mismatch();
	test_flash_failures();
	test_timeout_and_restart();

	if (failures) {
		printf("%d check(s) failed\n", failures);
		return 1;
	}
	printf("movie tests passed\n");
	return 0;
}
