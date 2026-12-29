/* Movie firmware: plays one long animation stored in the program flash, in a
 * loop, and takes a new one over USB from lednamebadge.py --movie.
 *
 * No Bluetooth, no text, no menu. See movie/README.md. */

#include <string.h>

#include "CH58x_common.h"

#include "../leddrv.h"
#include "../button.h"
#include "../power.h"
#include "../font3x5.h"
#include "../usb/usb.h"

#include "movie_format.h"
#include "movie_rx.h"
#include "hid.h"

/* 0 is the dimmest of the four levels and what the normal firmware starts
 * with. */
#define BRIGHTNESS            (0)

/* The display is scanned two columns at a time, four timer ticks each */
#define TICKS_PER_REFRESH     (LED_COLS * 2)
/* Without a movie: 100 refreshes per second */
#define DEFAULT_TICK          (FREQ_SYS / (100 * TICKS_PER_REFRESH))
/* With a movie the refresh rate is a multiple of the frame rate, so that
 * every frame is shown for the same whole number of refreshes. This is the
 * longest a refresh may take, 80 per second. The rate is the lowest multiple
 * that reaches it, so it stays below 160 per second. */
#define REFRESH_MAX_US        (12500)

/* Frames decoded ahead of the display. The timer interrupt shows them, the
 * main loop loads them from flash in batches. */
#define RING_LEN              (32)
#define RING_REFILL_BELOW     (RING_LEN / 2)

#define KEY_SCAN_HZ           (100)
#define KEY_DEBOUNCE          (3)   // scans
#define POWEROFF_HOLD         (100) // scans, 1 s
#define BOOTLOADER_HOLD       (200) // scans, 2 s

enum state {
	ST_CHARGING,
	ST_PLAYING,
	ST_NOMOVIE,
	ST_UPLOADING,
};

volatile uint16_t fb[LED_COLS];

static enum state state;

static volatile uint32_t now_ms;

static volatile uint8_t ev_short_press, ev_poweroff, ev_bootloader;

static uint16_t ring[RING_LEN][LED_COLS];
static uint8_t ring_head;                  // main loop
static volatile uint8_t ring_tail;         // timer interrupt
static volatile uint8_t ring_count;
static volatile uint32_t frames_skipped;
static volatile uint8_t playing;
static volatile uint16_t refresh_count;
static uint16_t refreshes_per_frame;

static movie_header_t movie;
static uint32_t next_frame;

/* --- display ------------------------------------------------------------ */

static void fb_clear(void)
{
	memset((void *)fb, 0, sizeof(fb));
}

static void fb_text(const char *s, int col, int row)
{
	for (; *s; s++, col += 4) {
		for (int i = 0; i < 3 && col + i < LED_COLS; i++)
			fb[col + i] |= font3x5[*s - ' '][i] << row;
	}
}

/* A frame from column c0 to c1 and row r0 to r1, filled from the left over
 * the given part of its inside */
static void fb_bar(int c0, int c1, int r0, int r1, uint32_t part, uint32_t whole)
{
	uint16_t rows = ((1 << (r1 - r0 + 1)) - 1) << r0;
	uint16_t edge = (1 << r0) | (1 << r1);
	int inside = c1 - c0 - 1;
	int filled = whole ? (int)((uint64_t)part * inside / whole) : 0;

	for (int c = c0; c <= c1; c++) {
		if (c == c0 || c == c1 || c - c0 <= filled)
			fb[c] = rows;
		else
			fb[c] = edge;
	}
}

static void show_nomovie(void)
{
	fb_clear();
	fb_text("NO MOVIE", 6, 3);
}

static void show_progress(void)
{
	uint32_t received, total;
	movie_rx_progress(&received, &total);
	fb_clear();
	fb_bar(2, 41, 3, 7, received, total);
}

static void show_battery(int percent, int with_level)
{
	fb_clear();
	if (percent < 0)
		percent = 0;
	// The body, 12 columns, and its contact on the right
	fb_bar(15, 26, 2, 8, with_level ? percent : 0, 100);
	fb[27] = 0x7 << 4;
}

/* --- playback ----------------------------------------------------------- */

static void scan_timer(uint32_t tick)
{
	PFIC_DisableIRQ(TMR0_IRQn);
	TMR0_TimerInit(tick);
	PFIC_EnableIRQ(TMR0_IRQn);
}

static void stop_playing(void)
{
	if (!playing)
		return;
	playing = 0;
	scan_timer(DEFAULT_TICK);
}

static int load_movie_header(void)
{
	if (!movie_header_parse((const uint8_t *)MOVIE_BASE, &movie))
		return 0;
	return movie_header_check(&movie, MOVIE_CAPACITY) == MOVIE_ST_ACCEPTED;
}

/* Loads frames from flash until the ring is full */
static void fill_ring(void)
{
	// Frames that were due while the ring was empty are left out, so that
	// the movie keeps its running time.
	PFIC_DisableIRQ(TMR0_IRQn);
	uint32_t skipped = frames_skipped;
	frames_skipped = 0;
	PFIC_EnableIRQ(TMR0_IRQn);
	next_frame = (next_frame + skipped) % movie.frame_count;

	while (ring_count < RING_LEN) {
		const uint8_t *frame = (const uint8_t *)(MOVIE_PAYLOAD_ADDR
				+ next_frame * MOVIE_FRAME_BYTES);
		movie_frame_unpack(frame, ring[ring_head]);
		ring_head = (ring_head + 1) % RING_LEN;

		PFIC_DisableIRQ(TMR0_IRQn);
		ring_count++;
		PFIC_EnableIRQ(TMR0_IRQn);

		if (++next_frame >= movie.frame_count)
			next_frame = 0;
	}
}

static void start_playing(void)
{
	stop_playing();

	if (!load_movie_header()) {
		state = ST_NOMOVIE;
		show_nomovie();
		return;
	}

	refreshes_per_frame = (movie.period_us + REFRESH_MAX_US - 1)
			/ REFRESH_MAX_US;
	uint32_t ticks_per_frame = refreshes_per_frame * TICKS_PER_REFRESH;
	// Timer counts per tick, rounded. 60 counts per microsecond.
	uint32_t tick = ((FREQ_SYS / 1000000) * movie.period_us
			+ ticks_per_frame / 2) / ticks_per_frame;

	ring_head = 0;
	ring_tail = 0;
	ring_count = 0;
	frames_skipped = 0;
	next_frame = 0;
	fill_ring();

	// The first frame goes up at the next refresh
	refresh_count = refreshes_per_frame - 1;
	state = ST_PLAYING;
	PFIC_DisableIRQ(TMR0_IRQn);
	TMR0_TimerInit(tick);
	playing = 1;
	PFIC_EnableIRQ(TMR0_IRQn);
}

/* Called from the timer interrupt, once per refresh of the display */
__HIGH_CODE
static void next_refresh(void)
{
	if (!playing)
		return;
	if (++refresh_count < refreshes_per_frame)
		return;
	refresh_count = 0;

	if (ring_count == 0) {
		// The last frame stays up
		frames_skipped++;
		return;
	}
	memcpy((void *)fb, ring[ring_tail], sizeof(fb));
	ring_tail = (ring_tail + 1) % RING_LEN;
	ring_count--;
}

__INTERRUPT
__HIGH_CODE
void TMR0_IRQHandler(void)
{
	static int i;

	if (TMR0_GetITFlag(TMR0_3_IT_CYC_END)) {
		i++;
		int phase = i & 3;

		if (phase == 0) {
			if ((i >> 1) >= LED_COLS) {
				i = 0;
				next_refresh();
			}
			led_write2dcol(i >> 2, fb[i >> 1], fb[(i >> 1) + 1]);
		} else if (phase > BRIGHTNESS) {
			leds_releaseall();
		}

		TMR0_ClearITFlag(TMR0_3_IT_CYC_END);
	}
}

/* --- keys and time ------------------------------------------------------ */

/* The PA1 button switches off (hold) and leaves the charging screen (short
 * press). It is also the one that wakes the badge. The PB22 button is the
 * boot pin of the chip and enters the bootloader (hold), as in the normal
 * firmware. Neither follows SWAP_KEYS. */
__INTERRUPT
__HIGH_CODE
void TMR3_IRQHandler(void)
{
	static uint16_t power_hold, boot_hold;
	static uint8_t power_armed;

	if (!TMR3_GetITFlag(TMR0_3_IT_CYC_END))
		return;
	TMR3_ClearITFlag(TMR0_3_IT_CYC_END);

	now_ms += 1000 / KEY_SCAN_HZ;

	if (KEY1_IS_DOWN()) {
		// A press that woke the badge does not count: wait for a release
		if (power_armed && power_hold < POWEROFF_HOLD
				&& ++power_hold == POWEROFF_HOLD)
			ev_poweroff = 1;
	} else {
		if (power_hold >= KEY_DEBOUNCE && power_hold < POWEROFF_HOLD)
			ev_short_press = 1;
		power_hold = 0;
		power_armed = 1;
	}

	if (isBootKeyPressed()) {
		if (boot_hold < BOOTLOADER_HOLD && ++boot_hold == BOOTLOADER_HOLD)
			ev_bootloader = 1;
	} else {
		boot_hold = 0;
	}
}

static void keys_init(void)
{
	GPIOA_ModeCfg(KEY1_PIN, KEY1_PULL_MODE);
	GPIOB_ModeCfg(KEY2_PIN, GPIO_ModeIN_PU);

	TMR3_TimerInit(FREQ_SYS / KEY_SCAN_HZ);
	TMR3_ITCfg(ENABLE, TMR0_3_IT_CYC_END);
	PFIC_EnableIRQ(TMR3_IRQn);
}

static void switch_off(void)
{
	stop_playing();
	fb_clear();
	// Off on release: the press must not wake the badge again
	while (KEY1_IS_DOWN())
		DelayMs(50);
	DelayMs(50);

	PFIC_DisableIRQ(TMR0_IRQn);
	PFIC_DisableIRQ(TMR3_IRQn);
	PFIC_DisableIRQ(USB_IRQn);
	leds_releaseall();
	poweroff();
}

/* --- upload ------------------------------------------------------------- */

/* Nothing but the movie area is ever erased or written */
static int in_movie_area(uint32_t addr, uint32_t len)
{
	return addr >= MOVIE_BASE && addr + len <= MOVIE_END;
}

/* The flash cannot be read while it is erased or written, so nothing else
 * may run. The LEDs are released first: a column left on for that long
 * would be much brighter than the others. */
static int flash_erase_block(uint32_t addr)
{
	if (!in_movie_area(addr, MOVIE_BLOCK))
		return -1;

	uint32_t irq;
	SYS_DisableAllIrq(&irq);
	leds_releaseall();
	int ret = FLASH_ROM_ERASE(addr, MOVIE_BLOCK);
	SYS_RecoverIrq(irq);
	return ret;
}

static int flash_write_page(uint32_t addr, const uint8_t *page)
{
	if (!in_movie_area(addr, MOVIE_PAGE))
		return -1;

	uint32_t irq;
	SYS_DisableAllIrq(&irq);
	leds_releaseall();
	int ret = FLASH_ROM_WRITE(addr, (void *)page, MOVIE_PAGE);
	SYS_RecoverIrq(irq);
	return ret;
}

static void flash_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
	memcpy(buf, (const void *)addr, len);
}

static void upload_event(int event)
{
	switch (event) {
	case MOVIE_RX_STARTED:
		stop_playing();
		state = ST_UPLOADING;
		show_progress();
		break;
	case MOVIE_RX_DONE:
	case MOVIE_RX_FAILED:
		// Without a stored movie this shows that there is none
		start_playing();
		break;
	}
}

static const movie_rx_ops_t rx_ops = {
	.erase_block = flash_erase_block,
	.write_page = flash_write_page,
	.read = flash_read,
	.send_status = hid_send,
	.event = upload_event,
};

/* --- main --------------------------------------------------------------- */

int main()
{
	SetSysClock(CLK_SOURCE_PLL_60MHz);

	movie_rx_init(&rx_ops);
	usb_start();

	led_init();
	TMR0_TimerInit(DEFAULT_TICK);
	TMR0_ITCfg(ENABLE, TMR0_3_IT_CYC_END);
	PFIC_EnableIRQ(TMR0_IRQn);

	keys_init();
	power_init();

	uint32_t battery_ms = 0;
	int blink = 0;

	if (charging_status()) {
		state = ST_CHARGING;
		show_battery(batt_raw2percent(batt_raw()), 1);
	} else {
		start_playing();
	}

	while (1) {
		uint8_t report[MOVIE_REPORT_LEN];

		// The time is read for every report: storing them can take long
		while (hid_read(report)) {
			movie_rx_feed(report, now_ms);
			if (state == ST_UPLOADING)
				show_progress();
		}
		uint32_t now = now_ms;
		movie_rx_tick(now);

		if (ev_bootloader)
			reset_jump();
		if (ev_poweroff) {
			ev_poweroff = 0;
			// Not in the middle of an upload: that would leave no movie
			if (state != ST_UPLOADING)
				switch_off();
		}

		int short_press = ev_short_press;
		ev_short_press = 0;

		switch (state) {
		case ST_CHARGING:
			if (short_press || !charging_status()) {
				start_playing();
			} else if (now - battery_ms >= 500) {
				battery_ms = now;
				blink = !blink;
				show_battery(batt_raw2percent(batt_raw()), blink);
			}
			break;
		case ST_PLAYING:
			if (ring_count < RING_REFILL_BELOW)
				fill_ring();
			break;
		default:
			break;
		}
	}
}
