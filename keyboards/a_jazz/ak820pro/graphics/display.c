// Copyright 2026 Fernando Birra
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Bare-metal dashboard: renders directly through graphics/lcd_bus.c (no Quantum
// Painter). QP's asset blobs (qgf images, qff fonts) are decoded by lcd_bus.

#include "graphics/display.h"
#include "graphics/playback.h"
#include "graphics/batt_text.h"   /* the battery readout's text (P4) */
#include "graphics/text_fit.h"    /* the song text's budgets and cut, per face (B6) */
#include "lcd_bus.h"

#include <string.h>
#include <stdio.h>
#include "quantum.h"
#include "gpio.h"
#include "rtc/rtc.h"
#include "kb_eeconfig.h"   /* persisted backlight level (phase 4) */
#include "ak820pro.h"      /* LOOP_SITE profiler (LOOPGAP_INSTRUMENT) */
#include "indicators.h"   /* charge_is_charging + battery_is_absent */
#include "battery.h"      /* VDD for the debug page */
#include "power.h"        /* the battery row's bulb: power_lights_mode */
#include "power_bulb.h"   /* its art, shared with the menu's Power page (10-27) */
/* Also included further down beside the connection-state code, which is where
 * it historically lived; #pragma once makes the duplicate free. Hoisted because
 * the Fn+D debug page sits above that point and reads the battery and TX
 * counters through it. */
#include "bluetooth/ch582f_ajazz.h"
#include "health.h"        /* debug-page counters */
#include "menu/panel_owner.h"   /* who owns the panel: plans/CONFIG-MENU-BUILD-PLAN.md, C1 */
#include "menu/menu_glue.h"
#include "menu/menu_meas.h"   /* C10: the clear bands' time */
#include "menu/menu.h"        /* P1b: MENU_LCD_MAX, checked against BKL_MAX_LEVEL */
#include "param_overlay.h"

#ifdef AK820_DEV_HOOKS
#    include "loop_acct.h"   /* ACCT_NOW: the 16-bit system tick, 5.33 us */
/* The display probe (flash 2d, dev builds only): the worst time of each stage
 * of the Fn+D restore and of each housekeeping sub-draw, read over raw HID
 * (HC_DEVHOOK, hid_protocol.c). Two stalls measured on flash 2c are each one
 * of these: the page exit (32-33 ms, in the pump) and the settings overlay's
 * retirement (31 ms, in housekeeping). In other builds DPROBE() is just the
 * statement. */
enum {
    DP_RESTORE0  = 0,                         /* the 14 restore stages: 0..13 */
    DP_TEXT_SLOT = DP_RESTORE0 + 14,
    DP_STATUS, DP_LOCKS, DP_CLOCK, DP_BATT, DP_CONN,
    DP_TEXT_ICON, DP_BAND_CLEAR, DP_DEBUG_PAGE, DP_DBG_GLYPH,
    DP_N
};
static uint16_t dprobe_max[DP_N];             /* ticks */
static inline void dprobe_note(uint8_t i, uint16_t t0) {
    uint16_t d = (uint16_t)(ACCT_NOW() - t0);
    if (i < DP_N && d > dprobe_max[i]) dprobe_max[i] = d;
}
#    define DPROBE(i, stmt) do { uint16_t dp_t0_ = ACCT_NOW(); stmt; dprobe_note((uint8_t)(i), dp_t0_); } while (0)
#else
#    define DPROBE(i, stmt) do { stmt; } while (0)
#endif



#define PANEL_BKL       A16

#define PANEL_WIDTH     128
_Static_assert(PANEL_WIDTH <= 255, "draw_battery() keeps x and widths in a byte");
#define PANEL_HEIGHT    128

#define COL_BG          0x0000   // black background
#define COL_FG          0xFFFF   // white text

// Font blobs (Iosevka, mono 1bpp).
// Fonts and images now live in external flash and are DMA-drawn; these are
// ids into the index that flash_assets_init() reads at boot. The full 95-glyph
// atlases are used, so EMBED_CHARSET and its "letters silently draw nothing"
// trap are gone.
#define FONT_CLOCK      ASSET_IOSEVKA_REGULAR_30   // big clock
#define FONT_STATUS     ASSET_IOSEVKA_MEDIUM_20    // small status text
#define FONT_STATUS_ADV 10   /* 20px face cell advance. The firmware reads
                              * cell_w from the flash index at RUNTIME for
                              * ordinary draws; these named constants exist for
                              * the few places layout math needs the width at
                              * compile time -- they must match the PROVISIONED
                              * atlases (10x23 and 6x14 cells). */
/* NOW COZETTE, not Iosevka -- the filename is unchanged on purpose, because
 * mkraw.py assigns asset ids by sorted filename and renaming would shift every
 * later id. Iosevka at this ppem lost the quantisation lottery repeatedly: 'j'
 * shipped with a 2px stem against every other lowercase's 1px, 'A' had legs
 * that stepped at different rows, 'd' had a flat bowl top where 'b' was round,
 * and 'l' was near-indistinguishable from '1'. Cozette is a BITMAP font drawn
 * at 6x13 by hand, so there is no rasteriser to lose to. See mkbdfatlas.py. */
#define FONT_SMALL      ASSET_IOSEVKA_MEDIUM_13    // dense: 6px advance
#define FONT_SMALL_ADV  6
/* The host text slot's other face, the menu's Font setting at Large, its
 * default (plans/MENU-8X16-PLAN.md, B6): Terminus Bold 8x16, the menu's own
 * table in internal flash, cropped to its rows 1-14. Not an asset: lcd_bus.h's
 * pseudo font id, drawn by the CPU. Only the slot's two lines and its single
 * line of 12 or more characters use it; the overlay, the 20px single line,
 * the debug page and the bootloader splash keep their faces. */
#define FONT_SONG_LARGE     LCD_FONT_SONG_LARGE
#define FONT_SONG_REGULAR   LCD_FONT_SONG_REGULAR   /* 10-28: the third face's */
#define FONT_SONG_LARGE_ADV LCD_FONT_SONG_LARGE_W   /* 8 */

/* Align the text with the TRANSPORT ICON, not with the band.
 *
 * Centre the icon on the text's CAP BAND, not on its cell: the cell carries
 * descender space that is empty for most strings, so centring the cell pulls
 * the apparent centre down and the icon up.
 *
 * MEASURED from the shipped atlas, not assumed -- the numbers below moved when
 * the face was swapped from Iosevka to Cozette and the old ones survived in
 * this comment, which is what left the icon 1px high until 2026-09-02. To
 * re-measure after any font change, walk the atlas PNG and record the first
 * and last row carrying ink (255,255,255), skipping the magenta grid marker at
 * each cell's top-left:
 *
 *   13px face (Cozette, 6x14 cell): caps row 2, baseline row 9  -> centre 5.5
 *                                   descenders to row 12; Q's tail to row 10
 *   20px face (Iosevka, 10x23 cell): caps row 4, baseline row 18 -> centre 11
 *   Large (Terminus Bold, its 8x16 cell's rows 1-14 as an 8x14 cell, from
 *   font_menu_mono.h, not the atlas): caps row 1, baseline row 10 -> centre
 *                                   5.5; descenders to row 13
 *
 * draw_text_icon paints rows y..y+11 for all three icons, so the icon's centre
 * is y + 5.5. For the 13px face that makes the icon's y exactly the text's CELL
 * TOP (5.5 == 5.5); no offset of any kind is needed. Large's crop has the same
 * centre in a cell of the same height, so the same holds for it: its lines sit
 * where Cozette's do, and the icon does not move with the face. */
/* Line pitch for the two-line case: the 13px cell is 14 rows and a glyph blit
 * paints its whole cell, so line 1 starts a row below line 0's cell: rows 27-40
 * and 42-55, row 41 left to the band's clears. Was 14, one cell apart; Large's
 * capitals are two rows taller in the same cell, and at 14 a descender on the
 * artist's line came within one row of the title's capitals (10-28). */
#define TEXT_LINE_H     15
/* The transport icon sits beside LINE 0 only (it is 12px tall in a 14px row),
 * so line 1 starts at the panel edge and gains the gutter back -- 21 glyphs
 * (2 + 21*6 = 128) against line 0's 19. See DISPLAY_TEXT_MAX_L1.
 *
 * Both lines now end at the same column, so the last cell's ink lands at 126
 * (col 5 of the 6px cell is blank for everything but '4' and 'q', which use it).
 * Unlike the battery row this leaves no margin for the recessed bezel -- the
 * price of the extra characters, and only ever paid by a string long enough to
 * need every one of them. */
#define TEXT_X2         2

/* Single-line offsets: where the text CELL starts. The icon is then centred on
 * whichever face is in use -- see the cap-band figures above. */
#define TEXT_FONT_DY    9    /* 13px face, and Large: the same cell height and cap centre (above) */
#define TEXT_BIG_DY     3    /* 20px face */
/* Both were a row higher until the band grew two rows at its foot (CLOCK_Y). */
/* (128 - TEXT_X - 2) / 10px advance = 11 glyphs in the big face. */
#define TEXT_BIG_MAX    11

// Bottom row: y position of the wireless status line.
#define STATUS_Y 105

/* volatile: read every GPT tick in ISR context (display_backlight_tick),
 * written from the main loop -- same discipline as bkl_level/ind_*. Benign
 * without it today (no caching loop), but the one exception invites the
 * refactor that silently caches it. (Audit C-2.) */
static volatile bool display_powered = true;
/* Who owns the panel -- the dashboard, the Fn+D page, the menu or the
 * animation -- the menu's session and the dashboard's restore live in
 * menu/panel_owner.c (C1). They replaced display_paused, debug_active and
 * debug_exit_step, whose uses are migrated one by one below. */
#define OWNER_IS(o) (po_owner() == (o))
static uint8_t debug_clear_band = 0;   // >0 while the entry clear is banding down the panel
static bool    locks_stage_first = true; // restore: the next lock-band pass forgets the (cleared) band
static bool splash_cleared = false;
static bool mac_mode = false;
/* The two logo regions, the OS logo and the connection row: their state
 * changes at once, their paint waits for the dashboard (or the restore's
 * RESIDUAL). They used to paint at once, over the Fn+D page too. */
static bool logo_os_stale   = false;
static bool logo_conn_stale = false;
/* C7: true while the menu's session is OPEN. Main code publishes it after an
 * event's setup; the PWM ISR only reads it. */
static volatile bool menu_visibility = false;

static void po_apply(uint16_t acts);

enum {
    CONN_MODE_WIRED = 0,
    CONN_MODE_BLUETOOTH,
    CONN_MODE_2_4G
};
static uint8_t connection_mode = CONN_MODE_WIRED;

bool display_get_power(void) {
    return display_powered;
}

// Backlight is event-driven: written here whenever the power state changes.
/* --- Backlight brightness -------------------------------------------------
 *
 * PANEL_BKL (A16) is a plain GPIO. Hardware PWM on it is IMPOSSIBLE, not merely
 * unused: the SN32F299 datasheet gives P0.16 the single alternate function
 * CT16B5_CAP0, a capture INPUT. So brightness is software PWM.
 *
 * The tick is CT16B3 (GPTD4) at a MEASURED 20000 Hz -- a dedicated timer, set up
 * in pwm_tick_init() in ak820pro.c. It used to run from a weak hook in the RGB
 * RGB row-scan ISR), which welded the switching rate to RGB_MATRIX_SPD_STEP:
 * retuning the LED field rate for the rainbow artifact silently retuned the
 * backlight into or out of flicker. THAT COUPLING IS GONE -- SPD_STEP no longer
 * affects this at all.
 *
 * Period is BKL_PWM_TICKS: 20000/48 = 417 Hz switching, floor 1/48 = 2.1%.
 * A dimmer floor needs a LONGER period, which lowers the switching rate; the
 * tick rate is now independent, so that trade is purely period-vs-floor.
 *
 * The levels are spaced perceptually, not linearly. Brightness perception is
 * roughly a power law, so an even duty spread wastes most of its steps at the
 * top where they are indistinguishable and gives nothing usable at the bottom,
 * which is the end that matters in a dark room. */
/* 101 levels, 0-100 (P2b, plans/CONFIG-MENU-P1-DESIGN.md; JD, 10-25: the
 * Screen "way too coarse" at 24): the indicators' table and sigma-delta
 * (indicator_levels.h), on the same 48-tick floor: level 1 is one tick in 48
 * (BKL_PWM_TICKS: 20000/48 = 417 Hz, floor 1/48 = 2.1%), the old level 1;
 * 100 is full on; each step x1.04, perceptually even. The old 24-level
 * table's bottom (1->2 = +100%, 2->3 = +50% in duty) had no integer tick
 * between its steps; the sigma-delta spreads fractions of a tick, so its
 * pulses never come further apart than at level 1 and the floor's flicker
 * is unchanged. The old levels land at round(1 + 99 x ln(ticks) / ln 48):
 * 5 ticks (the default) is 42. */
#include "indicator_levels.h"
#define BKL_PWM_TICKS IND_PWM_TICKS
#define BKL_MAX_LEVEL ((uint8_t)IND_LEVEL_MAX)
_Static_assert(BKL_MAX_LEVEL == MENU_LCD_MAX, "the menu's Screen editor: menu/menu.h's MENU_LCD_MAX");

#ifndef DISPLAY_BRIGHTNESS_DEFAULT
#    define DISPLAY_BRIGHTNESS_DEFAULT BKL_MAX_LEVEL
#endif
_Static_assert(DISPLAY_BRIGHTNESS_DEFAULT <= BKL_MAX_LEVEL, "the default is a level 0-100");

static volatile uint8_t bkl_level = DISPLAY_BRIGHTNESS_DEFAULT;
static uint16_t         bkl_acc;   /* the tick's sigma-delta (ISR only) */
/* Power-save ceiling on the level (power.c), BKL_NO_CAP when off. A cap, not a
 * setting: the user's level, and its EEPROM copy, stay where they were. */
#define BKL_NO_CAP 0xFFu
static volatile uint8_t bkl_cap = BKL_NO_CAP;
/* A deep sleep's wake (sleep.c, plan section 4, step 9): dark until the clock
 * and the battery row have repainted, so the screen never lights on the slow
 * time or the level before the sleep's debit. */
static volatile bool bkl_wake_hold = false;
/* rtc.c's deep-sleep recovery used the PCF this pass: no more display work in it
 * (the budget, plan section 4). Cleared at the pass's end. */
static bool pass_deferred = false;
/* The 1 Hz clock latch ran this pass (display_housekeeping_task). On the
 * second edge's call that is before display_blit_pump(), and the clock's
 * diff, the pump's first glyph and QMK's core together landed at 10-13 ms,
 * once every second (history/ge10-per-second-20261022/). So the pump waits
 * for the next pass, ~5 ms later. Cleared at the pass's end. */
static bool clock_ticked_this_pass = false;
/* The same for the debug page. Composition is 5-9 ms, a glyph's DMA arm ~3,
 * and the two in one pass, with QMK's core, were the 14-19 ms passes on the
 * Fn+D pages (HC_ACCT, the S1 gate, 10-24; the camera page is gone since 10-28). A pass runs the
 * second edge, the menu task, the pump, then the 10 Hz block, so:
 *  - composed at the second edge (before the pump): the pump waits for the
 *    next pass (dbg_composed_this_pass);
 *  - the pump painted this pass: the 10 Hz block's composition waits for a
 *    later pass (dbg_pumped_this_pass), and the next second edge composes
 *    anyway.
 * Both cleared at the pass's end. */
static bool dbg_composed_this_pass = false;
static bool dbg_pumped_this_pass   = false;

/* ISR context, called from pwm_tick_cb() in ak820pro.c -- the CT16B3/GPTD4 20 kHz
 * tick, which ak820pro.c owns because the indicator LEDs share it. Full and zero
 * duty are handled without toggling so a static backlight is not switched
 * needlessly. */
/* The one effective level (C7), shared by the PWM ISR, the reporting and
 * display_set_power()'s GPIO write. A pure calculation over local copies of
 * byte-sized volatiles, which don't tear on this M0: it reads no menu state
 * beyond menu_visibility, no timer, and never moves the PWM's phase.
 *   - The menu's session lights the panel: powered, the cap lifted, the
 *     level at least 1. The requested power and level are never changed.
 *   - The wake hold is applied last. */
static inline uint8_t bkl_effective(void) {
    bool    powered = display_powered;
    uint8_t level   = bkl_level;
    uint8_t cap     = bkl_cap;
    if (menu_visibility) {
        powered = true;
        cap     = BKL_NO_CAP;
        if (level < 1) level = 1;
    }
    if (cap < level) level = cap;
    if (bkl_wake_hold) level = 0;
    return powered ? level : 0;
}

void display_backlight_tick(void) {
    /* P2b: the duty spread as the indicators' (indicator_levels.h); full and
     * zero hold the pin. Written every tick, so a restart needs nothing. */
    gpio_write_pin(PANEL_BKL, bkl_tick_pin(ind_level_duty[bkl_effective()], &bkl_acc));
}

uint8_t display_get_brightness_max(void) {
    return BKL_MAX_LEVEL;
}

uint8_t display_get_brightness(void) {
    return bkl_level;
}

void display_set_brightness(uint8_t level) {
    if (level > BKL_MAX_LEVEL) level = BKL_MAX_LEVEL;
    bkl_level = level;
    /* The raw setter deliberately does NOT persist -- the bootloader splash
     * forces max brightness through here, and persisting that would overwrite
     * the user's level on every flash cycle. The user-gesture paths below are
     * what persist. (The old "never persist" rule predated the
     * backing_store_pre_write_hook + coalesced-deferred-write machinery that
     * now makes a settled write safe -- phase 4.2.) */
}

void display_set_backlight_cap(uint8_t cap) {
    bkl_cap = cap;
}

uint8_t display_backlight_effective(void) {
    return bkl_effective();
}

void display_backlight_pin_off(void) {
    gpio_write_pin_low(PANEL_BKL);
}

/* In whole ticks of BKL_PWM_TICKS, 0-48, as battery.c's draw model has always
 * taken it (P2b: rounded from the fine duty, at most half a tick off, ~0.4 mW;
 * so battery.c and its host replays keep their scale). */
uint8_t display_backlight_duty(void) {
    return ind_duty_ticks(ind_level_duty[display_backlight_effective()]);
}
_Static_assert(IND_FULL == 256u * BKL_PWM_TICKS, "display_backlight_duty(): 1/256 ticks");

void display_brightness_up(void) {
    if (bkl_level < BKL_MAX_LEVEL) display_set_brightness(bkl_level + 1);
    kb_eeconfig_set_lcd_brightness(bkl_level);
}

void display_brightness_down(void) {
    if (bkl_level > 0) display_set_brightness(bkl_level - 1);
    kb_eeconfig_set_lcd_brightness(bkl_level);
}

void display_set_power(bool on) {
    display_powered = on;
    /* The ISR hook drives the pin from here on; write it once so power-off takes
     * effect immediately rather than at the next tick. From the effective
     * level, so the menu's session keeps the panel lit through a power-off. */
    gpio_write_pin(PANEL_BKL, ind_level_duty[bkl_effective()] > 0);
}

void display_toggle_power(void) {
    display_set_power(!display_powered);
}

static bool display_backlight_init(void) {
    /* Restore the persisted level (phase 4.2); a fresh/unset block keeps the
     * compile-time default. kb_eeconfig_init() ran earlier in post-init. */
    uint8_t lvl;
    if (kb_eeconfig_get_lcd_brightness(&lvl) && lvl <= BKL_MAX_LEVEL) bkl_level = lvl;
    gpio_set_pin_output(PANEL_BKL);
    gpio_write_pin(PANEL_BKL, display_powered); // initial state (on)
    return true;
}

// y position of the big clock (top of the glyphs).
/* Vertical budget, 128 rows total. A glyph blit paints its WHOLE cell including
 * background, so cells cannot overlap and a band costs exactly its cell height.
 *
 *   0..24    connection strip   25
 *   25..26   gap                 2
 *   27..55   text (2 lines)     29   two 14-row cells, at 27 and 42
 *   56..57   gap                 2
 *   58..79   clock              22   Regular-30, CROPPED to its ink
 *   80..82   gap                 3
 *   83..105  lock band          23   20px face; its last row is the battery's first
 *   105..127 battery            23   20px face
 *
 * SPACING IS SET BY INK, NOT BY BANDS. The 20px cell carries 4 blank rows above
 * its caps and 4 below its baseline, so a band boundary is nowhere near where
 * the eye puts the edge. Measured ink-to-ink the rhythm is:
 *
 *   icons -> text   2
 *   text  -> clock  2   Large: 3 in Cozette; between the lines 2, Cozette 4
 *   clock -> lock   7
 *   lock  -> batt   7
 *
 * (10-28: the clock down 2, the lock row down 1 and the line pitch 15, for
 * Terminus Bold's song lines, whose capitals are 10 rows to Cozette's 8. They
 * were 1, 1, 8 and 8: the text cramped against itself and the clock.)
 *
 * Those last two read as one visual gap each side of the lock row, and they
 * were 6 and 8 before -- visibly lopsided. Balancing them took THREE coupled
 * moves, not one: the lock row down 1, the battery down 1 (the 20px cell needs
 * all 23 rows, so the lock band cannot grow without pushing STATUS_Y), and the
 * clock up 1 to make the two gaps exactly equal rather than 7 and 8.
 *
 * THE CLOCK ATLAS IS CROPPED TO 15x22 AND THAT IS WHERE THE SPACE CAME FROM.
 * It was 15x34, cut for full ASCII with room for ascenders and descenders --
 * but the clock only ever draws 0-9 and ':', which use neither, so 12 of its
 * 34 rows were blank by construction (5 above the digits, 7 below). Cropping
 * to the measured ink freed those 12 rows AND cut 34 KB off the asset blob.
 * The glyphs themselves are untouched, pixel for pixel; only the cell moved.
 *
 * That is what paid for the 2px gaps and for keeping the battery percentage at
 * 20px. Before the crop the panel was full to the row and every one of these
 * was a trade against another.
 *
 * ⚠️ DESCENDERS ARE CLIPPED IN THAT ATLAS. g/p/q/y and friends lost their
 * tails, because only the clock draws with FONT_CLOCK (and, until 10-28, the
 * Fn+D camera page: digits . : % V < > -), and it draws no descender. If you
 * ever draw general text at this size, regenerate the atlas at its full 15x34
 * cell and hand these 12 rows back -- do not try to fix it by nudging offsets. */
#define CLOCK_Y 58
/* 23, not the clock cell's 22: the playback readout uses the 20px face, whose
 * cell is 23 rows, borrowing one row from the 4-row gap below. The clear rect
 * must cover everything either owner can draw, or switching between them
 * leaves a row behind -- the padlock mistake again. */
#define CLOCK_BAND_H 23

// Clock format: 1 = HH:MM:SS (per-second redraw of the changed cells), 0 = HH:MM.
#ifndef DISPLAY_CLOCK_SHOW_SECONDS
#    define DISPLAY_CLOCK_SHOW_SECONDS TRUE
#endif

// Forces a full clock+date repaint after the background is cleared.
static bool clock_force_repaint = true;
static uint16_t clock_gen_painted = 0;   /* rtc_clock_generation() as the clock last drew from it */

/* The status band is FOUR forced repaints (the old draw_status(), removed
 * 10-19 with the one-call dashboard repaint). Stepping them as one unit left
 * a 44 ms stall on the debug-page exit even after the clear was banded -- the
 * clear was never the whole cost. Declared individually so the restore can
 * spend one main-loop pass on each. */
static void draw_conn_number(bool force);
static void draw_battery(bool force);
static void draw_locks(bool force);
static bool draw_locks_staged(bool first);   // Fn+D restore: one lock-band component per call
static void draw_text_slot(bool force);
static void draw_debug_page(void);   // Fn+D full-panel diagnostics
static bool debug_pump_glyph(void);  // one changed debug cell, non-blocking
static void debug_restore_step(void); // one step of the restore's CLEAR and STAGES (C1)
static void draw_conn_row(void);      // three-transport strip, top row
static void shadow_mark_all_blank(void);   // the restore's clear done: every line and the clock known blank
static bool battery_outline_pending(void); // the battery's outline still has edges to paint
static uint8_t restore_sub = 0;            // a restore stage split over passes: its next part
#ifdef AK820_DEV_HOOKS
static void debug_done_note(void);          // C10: the debug page's completed generation
#endif
static void conn_status_update(void);   // the band's wireless status, before the restore's text stage

/* ---- Playback position ----------------------------------------------------
 *
 * Replaces the clock while media is playing, and hands the band straight back
 * when it stops. Showing a FROZEN timer while paused would be worse than the
 * time of day, which is why only the playing state takes the band.
 *
 * The host pushes an absolute position every few seconds and the firmware
 * advances it locally on the 1 Hz tick in between. That is what makes it read
 * as a running timer rather than a value that jumps every poll -- and it costs
 * no extra panel work, because this band already repaints once a second for
 * the clock's seconds.
 *
 * It expires on its own (PLAYBACK_TIMEOUT_MS). A stuck timer counting up
 * forever after the agent dies or the machine sleeps is exactly the kind of
 * confidently-wrong readout the text slot's expiry exists to prevent.  */
#define PLAYBACK_TIMEOUT_MS  20000u
#define PLAYBACK_MAX         24
_Static_assert(PLAYBACK_TEXT_MAX <= PLAYBACK_MAX, "playback_format()'s longest fits the band's buffer");

/* The host's anchor and a media key's guess (graphics/playback.c), and what
 * the band last showed. */
static playback_t pb     = {.timeout = PLAYBACK_TIMEOUT_MS};
static uint16_t   pb_pos = 0;
/* Set with a title (the lock-LED channel's type 3): it ends with that title,
 * cleared by anyone or expired (codex, the lease verify, P2 1 and P3 2).
 * Raw HID's readout keeps its own 20 s lease, apart from the text. */
static bool       pb_titled = false;
/* A host's word while the readout keeps the band (a new track's guess, its
 * type 3, a seek): painted on the next housekeeping tick through the diff
 * path, not at the band's next second, which left the old track's time
 * under a new title for up to ~1 s (codex, the clock-flash review, P3 1). */
static bool       pb_repaint = false;
/* The Music setting (plans/MUSIC-DISPLAY-PLAN.md; PLAYBACK_MUSIC_*): whether
 * the readout takes the clock's band (Elapsed, Remaining) and what it says
 * there, and whether the song's lines show (all but Off). Loaded at init;
 * display_set_music_mode() repaints what a change moves. The anchor and the
 * text are kept in every value, so a change shows the song at once. */
static uint8_t    music_mode = PLAYBACK_MUSIC_ELAPSED;
/* The band is the readout's: what draw_clock() and the wake's check decide
 * by. A start, stop or expiry under Music+clock or Off moves no owner, so it
 * clears nothing (the owner change's whole-band clear). */
static bool pb_owns(void) {
    return playback_owns_band(pb.active, music_mode);
}
static bool text_shown(void);   /* the text slot's, with its state below */

/* Raw HID pushes a position every poll, so 20 s of silence means the host is
 * gone. The lock-LED channel refreshes every 60 s and loses frames to the
 * radio, so its readout lives longer; whichever set it last decides. A host
 * word ends any media key's optimistic freeze. */
static void set_playback(uint8_t state, uint16_t pos, uint16_t dur, uint32_t timeout_ms, bool titled) {
    uint32_t now   = timer_read32();
    bool     owned = pb_owns();
    (void)playback_set(&pb, state, pos, dur, timeout_ms, now);
    if (pb_owns() != owned) clock_force_repaint = true;   // band changes owner: repaint it whole
    else if (pb_owns()) pb_repaint = true;
    pb_pos    = playback_shown(&pb, now);
    pb_titled = titled && pb.active;
}

void display_set_playback(uint8_t state, uint16_t pos, uint16_t dur) {
    set_playback(state, pos, dur, PLAYBACK_TIMEOUT_MS, false);
}

void display_set_playback_for(uint8_t state, uint16_t pos, uint16_t dur, uint32_t timeout_ms) {
    set_playback(state, pos, dur, timeout_ms, true);
}

/* The title went, cleared or expired: a readout set with it goes too. */
static void playback_title_gone(void) {
    bool owned = pb_owns();
    if (pb_titled && playback_off(&pb) && owned) clock_force_repaint = true;
    pb_titled = false;
}

/* Freeze/unfreeze on the media key, the same optimistic trick the transport
 * icon uses. Without it the timer kept counting for up to a poll after a pause,
 * which is the one thing a paused timer must not do.
 *
 * Resume needs no guesswork about the position: it does not change while
 * paused, so the value already held is still correct. Only whether it should be
 * ADVANCING is in doubt, and the host settles that within a poll either way.
 *
 * Freezing rather than handing the band straight back to the clock is
 * deliberate. The keypress may have gone to a browser tab this host agent
 * cannot see, in which case the player is still going and the host will re-
 * assert it -- a frozen timer that resumes is a much smaller lie than the clock
 * flashing up and being replaced. */
/* The guess has a deadline of its own, PLAYBACK_KEY_GUESS_MS: a host that
 * polls corrects it within a poll, but the lock lights send nothing when the
 * player ignored the key (nothing changed), so the freeze would otherwise last
 * the readout's whole 135 s (codex, the play-times review, P2 6). A resume is
 * a guess too, and never moves the host's anchor (verify, P2 2): past the
 * deadline it is as if the keys had not been pressed. */
void display_playback_key(void) {
    uint32_t now = timer_read32();
    playback_key(&pb, now);
    if (pb.active) pb_pos = playback_shown(&pb, now);
}

/* Once a second, from housekeeping: the expiry, the freeze's deadline, and
 * the position recomputed. It does not run past the end (at a track boundary
 * the host's next word is a poll or a frame away, and a timer beyond the
 * duration looks broken) and saturates rather than wraps (with dur == 0, a
 * live stream, it would otherwise roll 65535 -> 0 after 18h12m). */
void display_playback_tick(void) {
    uint32_t now   = timer_read32();
    bool     owned = pb_owns();
    if (playback_service(&pb, now)) {
        if (owned) clock_force_repaint = true;
        return;
    }
    if (pb.active) pb_pos = playback_shown(&pb, now);
}


/* Forward decls: the clock band shares the glyph queue defined further down. */
static void queue_line(uint8_t slot, uint16_t font, uint16_t x, uint16_t y,
                       const char *str);
static void band_clear(uint16_t x, uint16_t y, uint16_t w, uint16_t h);
static bool gq_pending(void);
static bool lq_pending(void);
static void lq_reset(void);
static void locks_forget(void);
static void display_queue_discard(void);
static void shadow_mark_empty(uint8_t slot, uint16_t font, uint16_t x, uint16_t y);
static void retire_line(uint8_t slot);
/* Slot 2 of the glyph queue is the CLOCK BAND -- the clock or the playback
 * timer, whichever owns it (defined with the queue further down). */
#define GQ_SLOT_CLOCK 2

/* ---- Clock format: 24h / 12h + AM-PM / off ---------------------------------
 *
 * Display-only (plans/CLOCK-FORMAT-PLAN.md): the rtc module keeps the time,
 * this only changes how the band draws it. 12h drops the leading zero
 * (H:MM:SS, 7 or 8 cells) and adds a 6px-wide stacked A/M or P/M to the
 * right of the digits in light grey.
 *
 * The letters are rasterised in firmware from 5x7 bitmaps into a RAM tile
 * (see draw_ampm), not drawn from an atlas, for two reasons: the atlases
 * have no colour (a glyph blit paints its whole cell, white on black), and a
 * new atlas PNG would shift every later asset id and force the coordinated
 * rebuild + re-provision (fonts-assets.md). Two 6x14 Cozette cells stacked
 * would also be 28 rows in a 22-row face.
 *
 * The glyph lives OUTSIDE the glyph queue's shadow, so `ampm` is its own
 * tiny shadow: where it is and which letter, so it can be cleared before it
 * moves (7 <-> 8 cells at 9:59:59 -> 10:00:00), flips (noon, midnight) or
 * goes away (mode change). That is a handful of times a day; the per-second
 * path never touches it. Clearing it never invalidates the clock run's own
 * shadow, because the glyph starts exactly where the run ends and
 * rects_overlap() is half-open. Every WHOLE-band clear goes through
 * clock_band_clear() so the two shadows cannot disagree. */
static uint8_t clock_mode = DISPLAY_CLOCK_DEFAULT;
static struct { bool shown; uint16_t x; bool pm; } ampm = {false, 0, false};
/* A format change RELAYOUTS the band; it does not wipe it. The first version
 * forced a whole-band clear and the eight digits then arrived one per main-
 * loop pass -- a visible black flash, the same wipe-was-the-flicker lesson
 * the text band learned. Now the run moves through queue_line's diff path
 * (which clears only the columns it vacates) and the old digits stay up
 * until each cell is overwritten. Only an OWNER change (playback) still
 * clears the band whole, via clock_force_repaint. */
static bool clock_relayout = false;

#define AMPM_W        6     /* 1px bearing + 5px of ink                          */
#define AMPM_INK_W    5
#define AMPM_LETTER_H 7     /* Cozette capitals are 5x7 of ink                    */
#define AMPM_GAP      2     /* rows between the stacked letters                  */
#define AMPM_STACK_H  (2 * AMPM_LETTER_H + AMPM_GAP)   /* 16 of the face's 22 rows */
#define AMPM_Y_OFF    ((22 - AMPM_STACK_H) / 2)         /* centred on the digits: 3 */
/* 12h sits 2px left of centre: 8 cells + glyph is 126 of 128 columns, and the
 * recessed panel's bezel clips the outermost ones (display.md). */
#define AMPM_X_SHIFT  2
#define COL_AMPM      0xCE79                            /* #CCCCCC light grey, RGB565: a hair off white -- mid grey (0x8410) was near-illegible at 5x7 */
_Static_assert(AMPM_Y_OFF + AMPM_STACK_H <= CLOCK_BAND_H, "AM/PM stack must fit the clock band");
_Static_assert(8 * 15 + AMPM_W <= PANEL_WIDTH, "12:MM:SS plus the AM/PM glyph must fit the panel");

/* 5x7 capitals after Cozette's shapes; bit 4 is the leftmost column. */
static const uint8_t ampm_A[AMPM_LETTER_H] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
static const uint8_t ampm_P[AMPM_LETTER_H] = {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
static const uint8_t ampm_M[AMPM_LETTER_H] = {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11};

/* Rasterise one letter into the 5x16 RAM tile at row `top`. */
static void ampm_rasterise(uint16_t *tile, const uint8_t *rows, uint8_t top) {
    for (uint8_t r = 0; r < AMPM_LETTER_H; r++)
        for (uint8_t c = 0; c < AMPM_INK_W; c++)
            if (rows[r] & (0x10u >> c)) tile[(top + r) * AMPM_INK_W + c] = COL_AMPM;
}

/* x is the glyph's cell origin (the run's end); y is the band top.
 *
 * ONE RAM tile, ONE transfer. The first version emitted the letters as ~28
 * lcd_fill_rect runs, the way the padlock is drawn -- and the profiled build
 * put that at ~24 ms for 160 pixels: every rectangle pays an 11-byte window
 * command sent BYTE BY BYTE through spiSend, and the ChibiOS call overhead
 * per byte dwarfs the pixels. A 5x16 tile is 160 bytes through lcd_blit_ram:
 * one window, one send. It also paints its own background, so a letter flip
 * (A -> P) needs no clear first. lcd_blit_ram is the CPU path (the SN32 DMA
 * cannot source RAM), which is fine at this size. */
static void draw_ampm(uint16_t x, uint16_t y, bool pm) {
    static uint16_t tile[AMPM_INK_W * AMPM_STACK_H];
    memset(tile, 0, sizeof(tile));                      /* black background */
    ampm_rasterise(tile, pm ? ampm_P : ampm_A, 0);
    ampm_rasterise(tile, ampm_M, AMPM_LETTER_H + AMPM_GAP);
    /* CPU pushes share SPI0 with the DMA blits and lcd_blit_ram does not
     * wait on its own. Every caller has just cleared (which waits), but the
     * padlock's reliance on caller ordering is not worth copying. Free when
     * the bus is idle. */
    lcd_blit_wait();
    lcd_blit_ram(tile, (uint16_t)(x + 1), (uint16_t)(y + AMPM_Y_OFF), AMPM_INK_W, AMPM_STACK_H);
}

/* The one way the clock band is wiped whole: an owner change (clock <->
 * playback) and the dashboard repaint. A format change does NOT come here --
 * it relayouts through the diff path (clock_relayout). band_clear only knows
 * the glyph queue's runs, so the AM/PM shadow is reset here, with the pixels. */
static void clock_band_clear(void) {
    band_clear(0, CLOCK_Y, PANEL_WIDTH, CLOCK_BAND_H);
    ampm.shown = false;
}

uint8_t display_get_clock_mode(void) {
    return clock_mode;
}

/* The status band's names for Fn+C and Fn+M (12 characters at most), and
 * (12-10) for the settings window's changes. */
const char *display_clock_label(uint8_t mode) {
    static const char *const names[DISPLAY_CLOCK_MODE_COUNT] = {
        "Clock 24h:ss", "Clock 12h:ss", "Clock off", "Clock date", "Clock 24h", "Clock 12h",
    };
    return mode < DISPLAY_CLOCK_MODE_COUNT ? names[mode] : "Clock";
}
const char *display_music_label(uint8_t music) {
    static const char *const names[PLAYBACK_MUSIC_MODES] = {"Music time", "Music left", "Music+clock", "Music off"};
    return music < PLAYBACK_MUSIC_MODES ? names[music] : "Music";
}

uint8_t display_clock_mode_next(uint8_t mode) {
    static const uint8_t order[DISPLAY_CLOCK_MODE_COUNT] = {
        DISPLAY_CLOCK_24H, DISPLAY_CLOCK_24H_HM, DISPLAY_CLOCK_12H, DISPLAY_CLOCK_12H_HM, DISPLAY_CLOCK_DATE, DISPLAY_CLOCK_OFF,
    };
    for (uint8_t i = 0; i < DISPLAY_CLOCK_MODE_COUNT; i++)
        if (order[i] == mode) return order[(i + 1u) % DISPLAY_CLOCK_MODE_COUNT];
    return DISPLAY_CLOCK_24H;
}

void display_set_clock_mode(uint8_t mode) {
    if (mode >= DISPLAY_CLOCK_MODE_COUNT) mode = DISPLAY_CLOCK_24H;
    if (mode == clock_mode) return;
    clock_mode = mode;
    /* The housekeeping pass paints a relayout on its next 100 ms tick rather
     * than waiting for the second edge. */
    clock_relayout = true;
}

static void draw_playback(void) {
    char buf[PLAYBACK_MAX + 1];
    uint8_t n = playback_format(buf, pb_pos, pb.dur, music_mode == PLAYBACK_MUSIC_REMAINING);   /* the Music setting's two readouts */

    /* Same adaptive rule as the text slot: the big face unless the string is
     * too wide for the panel, which only happens once a duration reaches an
     * hour. A 20px cell is 23 rows against this band's 22, so it borrows one
     * row from the 4-row gap below -- covered by the band clear. */
    bool     big  = (n * FONT_STATUS_ADV) <= PANEL_WIDTH;
    uint16_t font = big ? FONT_STATUS : FONT_SMALL;
    uint8_t  adv  = big ? FONT_STATUS_ADV : FONT_SMALL_ADV;
    uint16_t x0   = (uint16_t)((PANEL_WIDTH - n * adv) / 2);
    uint16_t y    = big ? CLOCK_Y : (CLOCK_Y + 4);

    /* Ownership change (clock <-> playback): clear the whole band through
     * band_clear so every overlapping shadow is invalidated -- then tell the
     * slot it is KNOWN EMPTY at the new layout, or queue_line's unknown path
     * clears the full width a second time (profiled: ~8 ms per clear). */
    if (clock_force_repaint) {
        clock_band_clear();
        shadow_mark_empty(GQ_SLOT_CLOCK, font, x0, y);
    }

    /* Through the glyph queue (audit BW-2): the per-second case still diffs
     * to 1-2 glyphs against the shadow, and a RELAYOUT -- font or length
     * change moves x0/y, which queue_line detects as a move -- clears the old
     * run and queues the full new one WITHOUT blocking the main loop. The old
     * blocking version cost ~22 ms at every start/stop/hour boundary. */
    queue_line(GQ_SLOT_CLOCK, font, x0, y, buf);
}

/* Bootloader splash.
 *
 * Bootloader mode is indistinguishable from a dead board -- no RGB, dark LCD,
 * no typing, and no subtle indicator. That has cost real diagnostic time.
 *
 * The GC9107 holds its own GRAM and has its own supply, so an image drawn here
 * survives the MCU reset that follows. Whether the BACKLIGHT survives is the
 * open question: PANEL_BKL (A16) goes high-impedance on reset, so if the board
 * has no pull-up the panel keeps the picture but goes unlit. If that turns out
 * to be the case the fix is to re-assert A16 after the reset, before the ROM
 * jump -- but this version is a pure no-op on failure, which is why it is
 * worth trying first.
 *
 * Layout is measured, not eyeballed. Cozette is 6x14 and Iosevka-Medium-20 is
 * 10x23; every line clears the recessed bezel by >=10px (BATT_X0 is 5 for the
 * same reason). Groups are 8px apart with 2 rows of margin:
 *
 *        BOOTLOADER        20px   y 2
 *     Awaiting firmware    13px   y 33
 *     Unplug and replug    13px   y 55
 *     to exit bootloader   13px   y 69
 *       USB Device ID:     13px   y 91
 *         0C45:7140        20px   y 105
 */
/* --- Fn+D debug page ---------------------------------------------------------
 *
 * EXISTS FOR UNTETHERED USE. With the cable attached, ak820health.py reads all
 * of this and more over raw HID in ANY slider position (commit 4b86d95014 sends
 * raw-HID replies over USB in wireless mode; ak820health.py's docstring still
 * claims otherwise and is stale). So this page is NOT the only way to see these
 * counters -- it is the only way to see them with no host attached, which is
 * exactly when the CH582F link is carrying your keystrokes and is the thing you
 * would want to look at.
 *
 * The second reason is that BT -> cable is a BROWNOUT RESET (readme.md's
 * measured transition matrix; cable -> BT is the only flip that survives). So
 * plugging in to investigate a wireless session destroys the very counters you
 * went to read. You read this page with your eyes, so the reset never happens.
 *
 * Owns the whole panel while active: display_housekeeping_task() returns here
 * instead of drawing the dashboard, and the toggle repaints the dashboard on
 * the way out. 21 columns x 9 rows in the 6x14 face -- cramming is fine, you
 * are already leaning in when you press Fn+D. */
/* A full-screen clear is 128*128*2 = 32 KB streamed flash->panel, and
 * lcd_clear_rect() ends in lcd_blit_wait(): measured 43-44 ms with the main
 * loop parked, which count_ge_25ms_nonflash correctly calls a keystroke hazard.
 *
 * Clearing in BANDS fixes it without going asynchronous. 128x16 is 4 KB, about
 * 5.5 ms -- under the 10 ms leading indicator, let alone the 25 ms alarm -- and
 * one band per main-loop pass costs the same total wire time while never
 * blocking for longer than a band.
 *
 * The earlier async attempt (lcd_clear_rect_async, reverted) HUNG THE BOARD:
 * arming the DMA and returning meant routing around the pump's stuck-blit
 * recovery and letting the dashboard draw over a restore still in progress.
 * Banding needs neither. Every call here is the same synchronous
 * lcd_clear_rect() that has always worked; there are just more, smaller ones. */
#define DBG_CLEAR_BAND_H 16
#define DBG_CLEAR_BANDS  (PANEL_HEIGHT / DBG_CLEAR_BAND_H)
_Static_assert(PANEL_HEIGHT % DBG_CLEAR_BAND_H == 0, "clear bands must tile the panel exactly");

#define DBG_ROWS      9
#define DBG_ROW_H     14
#define DBG_COLS      (PANEL_WIDTH / FONT_SMALL_ADV)   /* 21 */
_Static_assert(DBG_ROWS * DBG_ROW_H <= PANEL_HEIGHT, "debug page must fit the panel");

/* Composed row text, and what is currently ON the panel. Split because the page
 * must NOT paint everything it computes: see draw_debug_page(). */
static char dbg_text[DBG_ROWS][DBG_COLS + 1];
static char dbg_shown[DBG_ROWS][DBG_COLS + 1];

/* COMPOSE ONLY -- no LCD I/O. Right-aligns a value under a fixed-width label:
 * "sent" + 711 -> "sent            711". Fixed columns beat a running printf
 * because the numbers change every second and a jumping column is much harder
 * to read at 6px than a still one. Always fills the full width, so a staged
 * blit overwrites the previous row completely and short values cannot leave
 * stale characters behind. */
static bool dbg_isr_rebase = true;   /* Health's ISR window starts afresh (page entry) */
static bool dbg_text_changed;   /* C10: a Health row's composed text changed */
static void dbg_row(uint8_t row, const char *label, const char *value) {
    if (row >= DBG_ROWS) return;
    char line[DBG_COLS + 1];
    uint8_t i = 0;
    while (label[i] && i < DBG_COLS) { line[i] = label[i]; i++; }
    uint8_t vn = 0;
    while (value[vn]) vn++;
    if (vn > DBG_COLS) vn = DBG_COLS;
    uint8_t start = (vn >= DBG_COLS) ? 0 : (uint8_t)(DBG_COLS - vn);
    while (i < start) line[i++] = ' ';
    for (uint8_t k = 0; k < vn && i < DBG_COLS; k++) line[i++] = value[k];
    while (i < DBG_COLS) line[i++] = ' ';
    line[DBG_COLS] = '\0';
    if (memcmp(line, dbg_text[row], DBG_COLS + 1) != 0) {
        memcpy(dbg_text[row], line, DBG_COLS + 1);
        dbg_text_changed = true;
    }
}

/* u32 -> decimal, no printf.
 *
 * RETURNS THE END (the terminating NUL), like dbg_append, so the two compose.
 * It used to return the START, which silently ATE EVERY NUMBER THAT HAD A
 * SUFFIX: dbg_append(dbg_u32(p, 73), "%") wrote "73" and then overwrote it in
 * place with "%". The panel showed "ISR cpu  %", "up  m  s", "rowgap  ms r3" --
 * labels and units intact, values gone -- while bare numbers with nothing
 * appended (ISR/s, scan/s, BT drop) were correct, which is what made the
 * pattern legible. Both helpers must agree on which end they return. */
static char *dbg_u32(char *p, uint32_t v) {
    char tmp[11];
    uint8_t n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n) *p++ = tmp[--n];
    *p = '\0';
    return p;
}

static char *dbg_append(char *p, const char *s) {
    while (*s) *p++ = *s++;
    *p = '\0';
    return p;
}

static void dbg_compose(void);

/* Bit per row: this row's composed text differs from what is on the panel.
 * The pump drains it one GLYPH at a time; see debug_pump_glyph(). */
static uint16_t dbg_dirty = 0;

/* ⚠️ THIS PAGE ONCE MADE THE KEYBOARD UNTYPEABLE. Read before changing it.
 *
 * The first version drew all nine rows with lcd_draw_flash_text() on every
 * refresh. That call is SYNCHRONOUS and issues one LCD operation per glyph -- a
 * window command, a flash read and a DMA arm per 6x14 cell, almost all
 * overhead. Nine rows of 21 columns is ~189 of them: measured blit_gap_max_ms
 * 304 and seven unexplained >=25 ms main-loop stalls, and JD's typing
 * visibly collapsed the moment the page appeared. A page built to prove
 * keystrokes were not being lost was losing them.
 *
 * Note also that lcd_draw_flash_text_staged() -- which the comments around the
 * host-text band recommend for exactly this, and which the header declares --
 * DOES NOT EXIST. It has no definition anywhere in the tree; using it is a link
 * error. Do not reach for it on the strength of those comments.
 *
 * So this page does what the band actually does: compose in RAM here, and let
 * display_blit_pump() paint ONE CHANGED GLYPH PER MAIN-LOOP PASS with the
 * non-blocking lcd_draw_flash_glyph_try(). At ~340 Hz a full 189-cell repaint
 * settles in ~0.6 s and steady state is a handful of cells a second, because
 * only the digits that actually changed are repainted. No pass ever blocks. */
static bool dbg_force_recompose = false;

/* C10 (plans/CONFIG-MENU-BUILD-PLAN.md): which composition the page is on,
 * and which it has finished painting, so a script can tie a tested update to
 * its completion. dbg_gen moves when a composition's text differs from the
 * last one's, when the page is reset, and when a loss invalidates it: a
 * repair is a new generation. dbg_sec is the RTC second the composition
 * shows, from the draw's rtc_get_time() sample. */
#ifdef AK820_DEV_HOOKS
static uint8_t    dbg_gen, dbg_done_gen;
static uint8_t    dbg_sec = 0xFFu;
static bool       dbg_composed;        /* a composition since the page was entered or reset */
static void       dbg_note_composed(void);   /* after the page's grid */
#    define DBG_GEN(stmt) do { stmt; } while (0)
#else
#    define DBG_GEN(stmt) do { } while (0)
#endif
static rtc_time_t compose_now;         /* the sample this composition uses: dbg_sec's */
static bool       compose_now_ok;

/* Recompose on the next tick regardless of the second edge, so hold-Fn+D shows
 * its zeros immediately instead of up to a second later. Composition is
 * RAM-only and painting stays incremental, so this costs nothing. */
void display_debug_refresh(void) {
    dbg_force_recompose = true;
}

static void draw_debug_page(void) {
    static uint32_t last_sec = UINT32_MAX;
    uint32_t sec = rtc_get_seconds();
    if (sec == last_sec && !dbg_force_recompose) return;
    if (dbg_pumped_this_pass) return;   /* the pump painted this pass: compose in a later one */
    last_sec = sec;
    dbg_force_recompose = false;
    dbg_composed_this_pass = true;

    compose_now_ok = rtc_get_time(&compose_now);
    dbg_text_changed = false;
    dbg_compose();
    for (uint8_t r = 0; r < DBG_ROWS; r++)
        if (memcmp(dbg_text[r], dbg_shown[r], DBG_COLS) != 0)
            dbg_dirty |= (uint16_t)(1u << r);

    DBG_GEN(dbg_note_composed());
}

/* One changed cell per call, non-blocking. Returns true if it owned this pass.
 * Called from display_blit_pump() at MAIN-LOOP rate -- the housekeeping tick is
 * 10 Hz and is the wrong clock for this, the same lesson the glyph queue's own
 * comment records. */
static bool debug_pump_glyph(void) {
    /* Clear first, one band per pass. No glyph may land before the panel is
     * blank or a later band would wipe it. */
    if (debug_clear_band) {
        /* A band whose transfer was given up is retried, the band not
         * advanced: a clear completes only when every band succeeded (C3). */
        uint32_t t  = meas_ticks();
        bool     ok = lcd_clear_rect_ok(0, (uint16_t)((debug_clear_band - 1) * DBG_CLEAR_BAND_H),
                                        PANEL_WIDTH, DBG_CLEAR_BAND_H);
        meas_band(meas_ticks() - t);
        if (ok && ++debug_clear_band > DBG_CLEAR_BANDS) debug_clear_band = 0;
        return true;
    }
    if (!dbg_dirty) return false;
    for (uint8_t r = 0; r < DBG_ROWS; r++) {
        if (!(dbg_dirty & (1u << r))) continue;
        for (uint8_t c = 0; c < DBG_COLS; c++) {
            if (dbg_text[r][c] == dbg_shown[r][c]) continue;
            if (!lcd_draw_flash_glyph_try(FONT_SMALL, dbg_text[r][c],
                                          (uint16_t)(c * FONT_SMALL_ADV),
                                          (uint16_t)(r * DBG_ROW_H)))
                return true;   /* bus busy: keep the cell dirty, retry next pass */
            dbg_shown[r][c] = dbg_text[r][c];
            return true;
        }
        dbg_dirty &= (uint16_t)~(1u << r);   /* row fully painted */
    }
    return false;
}

/* 10-28: Fn+D's second page, the camera page (the pack, the level and the
 * clock in the clock's face, for filming a battery run), is gone (JD: the
 * bench's power cut and the INA228 logger replaced filming the screen; the
 * debug page shows the 5C). Fn+D's tap goes debug page <-> dashboard. */

#ifdef AK820_DEV_HOOKS
/* C10: a new generation when the page's composed text changed (each cell
 * compared as it was composed: dbg_row). The second it shows. */
static void dbg_note_composed(void) {
    if (!dbg_composed || dbg_text_changed) dbg_gen++;
    dbg_composed = true;
    dbg_sec      = compose_now_ok ? compose_now.seconds : 0xFFu;
}
#endif

static void dbg_compose(void) {
    char v[24], *p;

    /* Uptime -- the timebase for every since-boot counter below, and the thing
     * that says whether a reading is meaningful yet. */
    uint32_t up = timer_read32() / 1000u;
    p = v;
    if (up >= 3600u) { p = dbg_append(dbg_u32(p, up / 3600u), "h "); up %= 3600u; }
    p = dbg_append(dbg_u32(p, up / 60u), "m ");
    p = dbg_append(dbg_u32(p, up % 60u), "s");
    dbg_row(0, "Uptime", v);

    /* Row ISR occupancy. THE headline number: the row ISR is ~73% of this M0 at
     * idle, so it -- not the timer configuration -- sets the LED field rate,
     * the matrix scan rate and what is left for the main loop. A live
     * one-second window rather than a since-reset average, precisely so it can
     * be watched while changing RGB modes. */
    static uint32_t prev_entries = 0, prev_ticks = 0, prev_ms = 0;
    uint32_t entries, ticks;
    uint16_t tmin, tmax;
    health_isr_stats(&entries, &ticks, &tmin, &tmax);
    /* A fresh window on entering the page: the last sample may be minutes
     * old, or from before a health reset. "--" until the next whole second. */
    if (dbg_isr_rebase) {
        prev_ms        = 0;
        dbg_isr_rebase = false;
    }
    uint32_t now_ms = timer_read32();
    uint32_t d_ms   = now_ms - prev_ms;
    uint32_t d_ent  = entries - prev_entries;
    uint32_t d_tick = ticks - prev_ticks;
    uint32_t hz     = health_isr_tick_hz();

    if (prev_ms && d_ms && hz >= 1000u) {
        /* One row for both: "73% 3900". Occupancy and rate are read together --
         * the rate only means something against the share it costs -- and
         * merging them buys the row that stall>10 now occupies. Field rate is
         * the second number / 18.
         *
         * Scale by ticks-per-ms BEFORE multiplying by 100: at 73% of 187,500
         * ticks/s a full-precision d_tick * 100000 overflows u32. */
        p = dbg_append(dbg_u32(v, (d_tick / (hz / 1000u)) * 100u / d_ms), "% ");
        dbg_u32(p, d_ent * 1000u / d_ms);
        dbg_row(1, "ISR", v);
    } else {
        dbg_row(1, "ISR", "--");
    }
    prev_entries = entries; prev_ticks = ticks; prev_ms = now_ms;

    /* The two counters that can actually LOSE a keystroke.
     *   rowgap  -- worst interval between samples of one key row. A press lasts
     *              25-80 ms, so single digits is healthy and 25+ means a press
     *              can begin and end unseen. Read 156-169 ms before the
     *              2026-09-03 publish fix.
     *   stall   -- main-loop gaps >= 25 ms with flash EXCLUDED. Flash windows
     *              are understood and bounded; anything else at that length is
     *              not, and must stay at zero. This page itself put SEVEN on
     *              the counter in its first version. */
    uint8_t  grow = 0;
    uint16_t gap  = health_row_gap_max_ms(&grow);
    p = dbg_append(dbg_u32(v, gap), "ms r");
    dbg_u32(p, grow);
    dbg_row(2, "Rowgap", v);
    /* Two thresholds, and the difference matters. >=25 ms is the LOSS alarm:
     * 25 ms is the shortest keypress, so a stall that long can swallow one
     * whole. >=10 ms cannot lose anything by itself -- the key is still down
     * when the loop catches up -- so it is the LEADING indicator, and a rising
     * count there is the warning that arrives before a keystroke goes missing. */
    p = dbg_append(dbg_u32(dbg_append(v, "25:"), health_count_ge_25ms_nonflash()), " 10:");
    dbg_u32(p, health_count_ge_10ms());
    dbg_row(3, "Stall", v);

    /* HOW BIG, AND WHAT IT WAS. The first question after the alarm fires, and
     * until this row existed the panel could not answer it -- you needed a
     * cable to read loop_gap_max_mark. "flash" is a wear-levelling
     * consolidation: understood and bounded. "blit" during normal use is the
     * LCD, and today that means the Fn+D dismiss (~44 ms, known). Anything
     * else, or a mark you do not recognise, is worth reporting. */
    p = dbg_append(dbg_u32(v, health_loop_gap_max_ms()), "ms ");
    switch (health_loop_gap_max_mark()) {
        case LOOP_MARK_FLASH: dbg_append(p, "flash"); break;
        case LOOP_MARK_BLIT:  dbg_append(p, "blit");  break;
        case LOOP_MARK_I2C:   dbg_append(p, "i2c");   break;
        default:              dbg_append(p, "-");     break;
    }
    dbg_row(4, "Worst", v);

    /* NOT a per-key sampling rate: it counts matrix_scan() calls and the ISR
     * samples ~4 rows per call. rowgap above is the one that bounds loss. */
#ifdef DEBUG_MATRIX_SCAN_RATE
    dbg_u32(v, (uint32_t)get_matrix_scan_rate());
    dbg_row(5, "Scan/s", v);
#else
    dbg_row(5, "Scan/s", "n/a");
#endif

    /* CH582F link, SINCE BOOT -- these live in the CH582 driver, not health.c,
     * so health_reset() cannot clear them. drop is the one that matters: a
     * frame is abandoned only after CH582_TX_MAX_RETRIES consecutive timeouts,
     * so a non-zero drop over BT is a keystroke that never arrived. A high
     * tmout with drop 0 is just the 10 ms ACK deadline sitting at the module's
     * own turnaround -- nothing lost. See docs/wireless.md. */
    uint32_t sent, to, drop;
    ch582_tx_stats(&sent, &to, &drop);
    dbg_u32(v, drop);
    dbg_row(6, "BT Drop", v);
    p = dbg_u32(v, to);
    if (sent) { p = dbg_append(p, " "); p = dbg_u32(p, (to * 100u) / sent); dbg_append(p, "%"); }
    dbg_row(7, "BT T/O", v);   /* "352 49%" */

    /* Three readings, kept apart because they mean different things:
     *   - the module's last `5C` ("--" once it is 20 s stale: the module holds
     *     its last value forever);
     *   - the PACK in mV, from battery.c's trimmed mean of the last 64 reports -- or the
     *     clamp's bound, ">4036" at 100 and "<3161" at 0, never a number;
     *   - VDD, the SN32's rail. On battery that is a buck-boost's output pinned
     *     at ~3.90 V: it says which supply is on, not how full the pack is.
     * As "5C@age pack vdd", all mV: "59@4 3677 3901" is 5C 59 reported 4 s
     * ago, pack 3677 mV, VDD 3901 mV. Widest: "Batt" + "100@19 >4036 4790"
     * = 4 + 17 of 21. */
    uint8_t  batt = ch582_get_battery();
    uint32_t age  = ch582_battery_age_ms();
    uint8_t  med  = battery_5c_rounded();
    uint16_t pk   = battery_pack_mv();
    uint16_t mv   = battery_vdd_mv();
    /* "none" is the presence verdict, not a level: no pack fitted (indicators.c). */
    if (battery_is_absent()) {
        dbg_row(8, "Batt", "none");
    } else {
        if (batt <= 100 && age < 20000u) {
            p = dbg_u32(v, batt);
            p = dbg_append(p, "@");
            p = dbg_u32(p, age / 1000u);
        } else {
            p = dbg_append(v, "--");
        }
        p = dbg_append(p, " ");
        if (!pk) {
            p = dbg_append(p, "--");
        } else {
            if (med == 100u) p = dbg_append(p, ">");
            if (med == 0u)   p = dbg_append(p, "<");
            p = dbg_u32(p, pk);
        }
        if (mv) {
            p = dbg_append(p, " ");
            dbg_u32(p, mv);
        }
        dbg_row(8, "Batt", v);
    }
}

bool display_debug_active(void) {
    return OWNER_IS(PANEL_DEBUG);
}

/* Entering the debug page: the page's text
 * blanked NOW, not at the next compose (the clear takes eight passes and the
 * compose runs on the 10 Hz tick, so a stale dirty row could otherwise be
 * painted straight over it), and the clear handed to the pump, one band a pass.
 * This runs in process_record_kb or a raw-HID handler and can't span passes,
 * so it must not clear the panel itself: a full-screen clear is the 43 ms
 * stall the exit path was split up to avoid.
 *
 * A cleared panel is BLANK, which is exactly what a space paints, so the
 * shadows are seeded with spaces and the diff skips every blank cell. */
static void debug_page_reset(void) {
    debug_clear_band = 1;
    for (uint8_t r = 0; r < DBG_ROWS; r++) {
        memset(dbg_text[r], ' ', DBG_COLS);  dbg_text[r][DBG_COLS]  = '\0';
        memset(dbg_shown[r], ' ', DBG_COLS); dbg_shown[r][DBG_COLS] = '\0';
    }
    dbg_dirty = 0;
    dbg_force_recompose = true;
    dbg_isr_rebase      = true;
    DBG_GEN(dbg_composed = false; dbg_gen++; dbg_sec = 0xFFu);   /* C10: incomplete until its first composition is painted */
}

/* A loss under the debug page: the page is invalidated, so every one of its
 * cells repaints after the clear. Its shown cells advance when a glyph's DMA
 * starts, which is why a loss has to reset them. */
static void debug_page_invalidate(void) {
    for (uint8_t r = 0; r < DBG_ROWS; r++) memset(dbg_shown[r], 0x01, DBG_COLS);
    dbg_dirty = (uint16_t)((1u << DBG_ROWS) - 1u);
    debug_clear_band = 1;
    DBG_GEN(dbg_gen++);   /* C10: the repair is a new generation */
}

/* The DBG_PAGE key and op 1: dashboard -> Health -> dashboard on its own, and
 * inside the menu's session Health -> the menu (10-28: no Camera page). C1's
 * table decides; it refuses under the animation, which would tear the panel
 * between two painters, and while the menu's opening is pending. The way back
 * to the dashboard is the staged restore, one step a pass from the pump: the
 * one-call repaint was a 66 ms stall, long enough to lose a keypress. */
void display_debug_toggle(void) {
    po_apply(po_event(PO_EV_DBG_PAGE, bkl_wake_hold, timer_read32()));
}

void display_bootloader_splash(void) {
    /* Force the panel on and to full brightness -- the user may have been
     * running it at the dimmest step, and this is the one screen that must be
     * readable. */
    display_set_power(true);
    display_set_brightness(display_get_brightness_max());
    /* And lift the power ladder's cap, which a dark stage (or Minimal) left at
     * 0: the PWM tick would drive the pin low again on its next pass, and
     * nothing between here and the reset runs power_task() to lift it. */
    bkl_cap = BKL_NO_CAP;
    gpio_write_pin(PANEL_BKL, 1);   // and bypass the software PWM entirely

    display_queue_discard();
    lcd_clear_rect(0, 0, PANEL_WIDTH, PANEL_HEIGHT);

    lcd_draw_flash_text(FONT_STATUS, 14,   2, "BOOTLOADER");
    lcd_draw_flash_text(FONT_SMALL,  13,  33, "Awaiting firmware");
    lcd_draw_flash_text(FONT_SMALL,  13,  55, "Replug exits IF");
    lcd_draw_flash_text(FONT_SMALL,  10,  69, "firmware is intact");
    lcd_draw_flash_text(FONT_SMALL,  22,  91, "USB Device ID:");
    lcd_draw_flash_text(FONT_STATUS, 19, 105, "0C45:7140");

    /* Let the last blit drain before the caller resets the MCU, or the DMA is
     * cut mid-transfer and the panel keeps a half-drawn frame. */
    lcd_blit_wait();
}

void draw_clock(void) {
    pb_repaint = false;   /* whichever path paints, this paint serves it */
    /* The readout's expiry and position as of now, before the band's owner is
     * chosen: a paint after a stretch without housekeeping (Fn+D's exit, an
     * animation's) would otherwise show the old second, or an expired
     * readout, first (codex, the play-times verify, P3 4). */
    display_playback_tick();
    if (pb_owns()) {
        /* Leaving playback needs the band cleared of the wider/other-sized
         * glyphs before the clock is laid back down; entering needs the
         * clock's cells gone. Both are handled by clock_force_repaint, which
         * display_set_playback() sets on every ownership change. */
        draw_playback();
        clock_force_repaint = false;
        clock_relayout      = false;   /* every way the readout ends forces a repaint, in the mode then (F-037) */
        return;
    }
    /* A deep sleep's repaint hold reads it: the clock's own paint only, so a
     * readout painted during the wake that then hands the band back (its end,
     * or Fn+M to Music+clock or Off) leaves the hold waiting for the clock
     * (codex, the Music plan's review of the code, 4). */
    clock_gen_painted = rtc_clock_generation();
    bool cleared = clock_force_repaint;
    if (cleared) clock_band_clear();
    clock_force_repaint = false;
    bool relayout  = clock_relayout;
    clock_relayout = false;

    /* Off: retire what is up (the run exactly, plus the AM/PM cell) and the
     * per-second path does no work. Playback still takes the band, handled
     * before we get here. */
    if (clock_mode == DISPLAY_CLOCK_OFF) {
        if (relayout) {
            retire_line(GQ_SLOT_CLOCK);
            if (ampm.shown) {
                band_clear(ampm.x, CLOCK_Y, AMPM_W, CLOCK_BAND_H);
                ampm.shown = false;
            }
        }
        return;
    }
    (void)relayout;   /* 24h <-> 12h: nothing to pre-clear; the diff path moves the run */

    rtc_time_t shown;
    bool valid = rtc_get_time(&shown);
    if (!valid) memset(&shown, 0, sizeof(shown));

    /* Date: "Sep 1, 2026" in the 20px face -- the 30px atlas holds only
     * digits and the colon. 12 cells of 10 px at most, in the same 23-row
     * cell the playback timer uses. Redraws only when the string changes,
     * i.e. at midnight; the font change to/from the digits goes through
     * queue_line's moved path (a different face cannot overlap-paint, so
     * that one transition wipes, exactly as playback does). */
    if (clock_mode == DISPLAY_CLOCK_DATE) {
        static const char *const months[12] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun",
            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
        };
        char date_str[32];   /* oversized: the compiler cannot prove %u is short */
        if (valid && shown.month >= 1 && shown.month <= 12) {
            snprintf(date_str, sizeof(date_str), "%s %u, %u",
                     months[shown.month - 1], (unsigned)shown.day, (unsigned)shown.year);
        } else {
            snprintf(date_str, sizeof(date_str), "--- --, ----");
        }
        uint8_t  dn  = (uint8_t)strlen(date_str);
        if (dn > 12) dn = 12;
        date_str[dn] = '\0';
        uint16_t dx0 = (uint16_t)((PANEL_WIDTH - dn * FONT_STATUS_ADV) / 2);
        if (ampm.shown) {   /* leaving 12h: the glyph cell is outside any run */
            band_clear(ampm.x, CLOCK_Y, AMPM_W, CLOCK_BAND_H);
            ampm.shown = false;
        }
        if (cleared) shadow_mark_empty(GQ_SLOT_CLOCK, FONT_STATUS, dx0, CLOCK_Y);
        queue_line(GQ_SLOT_CLOCK, FONT_STATUS, dx0, CLOCK_Y, date_str);
        return;
    }

    bool     twelve = (clock_mode == DISPLAY_CLOCK_12H || clock_mode == DISPLAY_CLOCK_12H_HM);
    /* Seconds in 24H and 12H; the _HM modes (the menu's, 10-25) leave them
     * off. DISPLAY_CLOCK_SHOW_SECONDS still vetoes them in every mode. */
    bool     secs   = DISPLAY_CLOCK_SHOW_SECONDS && (clock_mode == DISPLAY_CLOCK_24H || clock_mode == DISPLAY_CLOCK_12H);
    bool     pm     = shown.hours >= 12;
    unsigned hh     = shown.hours;
    if (twelve) {
        hh %= 12;
        if (hh == 0) hh = 12;
    }

    char time_str[12];
    if (secs && twelve) snprintf(time_str, sizeof(time_str), "%u:%02u:%02u",
                                 hh, (unsigned)shown.minutes, (unsigned)shown.seconds);
    else if (secs)      snprintf(time_str, sizeof(time_str), "%02u:%02u:%02u",
                                 hh, (unsigned)shown.minutes, (unsigned)shown.seconds);
    else if (twelve)    snprintf(time_str, sizeof(time_str), "%u:%02u", hh, (unsigned)shown.minutes);
    else                snprintf(time_str, sizeof(time_str), "%02u:%02u", hh, (unsigned)shown.minutes);
    /* Through the glyph queue (audit BW-3): queue_line diffs against the
     * band's shadow, so the per-second case queues 1-2 glyphs exactly as the
     * old last_time[] compare did, and a force repaint (band_clear above
     * invalidated the shadow) queues all 8 -- painted by the pump at main-
     * loop rate instead of ~16 ms of blocking waits. */
    uint16_t adv = lcd_font_advance(FONT_CLOCK);
    if (!adv) return;
    uint8_t  n  = (uint8_t)strlen(time_str);   // 8/7 (with seconds) or 5/4
    uint16_t w  = (uint16_t)(n * adv + (twelve ? AMPM_W : 0));
    uint16_t x0 = (uint16_t)((PANEL_WIDTH - w) / 2);
    if (twelve) x0 = (x0 > AMPM_X_SHIFT) ? (uint16_t)(x0 - AMPM_X_SHIFT) : 0;
    uint16_t ax = (uint16_t)(x0 + n * adv);   // AM/PM cell origin: the run's end

    /* Retire a stale AM/PM glyph BEFORE the run is re-laid: when the run
     * grows from 7 to 8 cells the old glyph's columns fall inside the new
     * run, and the queue paints those cells asynchronously -- clearing after
     * the fact would erase a freshly painted digit. This clear does not
     * touch the run's shadow (half-open overlap, see above), so the per-cell
     * diff below still holds and the queue handles the moved run itself.
     * A letter flip (noon, midnight) needs no clear: the tile paints its
     * own background. */
    if (ampm.shown && (!twelve || ampm.x != ax)) {
        band_clear(ampm.x, CLOCK_Y, AMPM_W, CLOCK_BAND_H);
        ampm.shown = false;
    }
    /* After a whole-band clear the slot is KNOWN EMPTY at this layout; saying
     * so spares queue_line's unknown-path full-width clear (~8 ms). */
    if (cleared) shadow_mark_empty(GQ_SLOT_CLOCK, FONT_CLOCK, x0, CLOCK_Y);
    queue_line(GQ_SLOT_CLOCK, FONT_CLOCK, x0, CLOCK_Y, time_str);
    if (twelve && !ampm.shown) {
        /* The cell may hold the tail of the run's OLD layout (24h -> 12h
         * shifts the digits left, off the glyph's columns). Clear it AFTER
         * queue_line: the new run does not cover these columns, so this
         * cannot invalidate the fresh shadow -- before it, it would overlap
         * the old run and force the full-width unknown clear (the wipe). */
        band_clear(ax, CLOCK_Y, AMPM_W, CLOCK_BAND_H);
        draw_ampm(ax, CLOCK_Y, pm);
        ampm.shown = true;
        ampm.x     = ax;
        ampm.pm    = pm;
    } else if (twelve && ampm.pm != pm) {
        draw_ampm(ax, CLOCK_Y, pm);    /* the tile paints its own background */
        ampm.pm = pm;
    }
}

/* One step of the dashboard's restore, in its CLEAR and STAGES phases (C1):
 * the Fn+D exit's, the menu's close, the animation's stop and the boot's. The
 * whole repaint's work, in its order, split so no single main-loop pass
 * carries all of it (the one-call version's full clear was 43-44 ms). The
 * cursor is panel_owner.c's; everything left after the stages -- the queues
 * they filled, the battery's other parts, a stale logo -- is RESIDUAL's, run
 * from the pump. */
_Static_assert(PO_CLEAR_BANDS == DBG_CLEAR_BANDS, "the restore's clear is the debug page's bands");
_Static_assert(PO_STAGES == 6, "the restore's six components");
static void debug_restore_step(void) {
    uint8_t step = po_restore_step();
    if (!step) return;

    /* Anything queued belongs to the pre-clear frame; painting it afterwards
     * would scatter stale glyphs over the fresh dashboard. */
    if (step == 1) { display_queue_discard(); locks_stage_first = true; restore_sub = 0; }

    if (step <= DBG_CLEAR_BANDS) {
        /* A band whose transfer was given up is retried, the cursor not
         * advanced: the clear completes only when every band succeeded. */
        uint32_t t  = meas_ticks();
        bool     ok = lcd_clear_rect_ok(0, (uint16_t)((step - 1) * DBG_CLEAR_BAND_H),
                                        PANEL_WIDTH, DBG_CLEAR_BAND_H);
        meas_band(meas_ticks() - t);
        if (ok) {
            /* The last band: the whole panel is blank, so the text lines'
             * and the clock's shadows are known blank, not unknown, and the
             * text lines' first paint clears nothing. Their "unknown"
             * full-width clears were ~3.8 ms each of black on black: most of
             * the text slot stage's 16 ms (the display probe, 10-24). The
             * clock paints its own band in stage 2 (draw_clock, which still
             * clears it when forced) and keeps its shadow current. Nothing
             * else the stages paint lands in the text rows: the logo and the
             * connection row are y 0-24, the text band 27-57, the clock
             * 58-80, the locks 83-105 and the battery 105 down. */
            if (step == DBG_CLEAR_BANDS) shadow_mark_all_blank();
            po_restore_advance();
        }
        return;
    }
    switch (step - DBG_CLEAR_BANDS) {
        case 1:
            splash_cleared = true;
            lcd_draw_flash_image(mac_mode ? ASSET_APPLE_ICON_24X24 : ASSET_WINDOWS_ICON_24X24, 0, 0);
            logo_os_stale = false;
            break;
        case 2:
            /* The connection row (a 3.8 KB DMA) and the clock (its forced
             * band clear) in two passes: together they were 8.7 ms of one
             * (the display probe, 10-24). The stage holds until both. */
            if (!restore_sub) {
                draw_conn_row();
                logo_conn_stale = false;
                restore_sub     = 1;
                return;
            }
            restore_sub         = 0;
            clock_force_repaint = true;   /* draw_clock queues; cheap here */
            draw_clock();
            break;
        case 3: draw_conn_number(true); break;
        case 4:
            /* The outline, one edge a pass: five fills, each with its window
             * sent a byte at a time, were 9.6 ms of one pass. The stage holds
             * until the outline is up; the bolt, text and bar follow on the
             * housekeeping tick, as before. */
            draw_battery(!restore_sub);
            restore_sub = 1;
            if (battery_outline_pending()) return;
            restore_sub = 0;
            break;
        case 5:
            /* Lock band, ONE component per pass. A label is up to four
             * synchronous glyphs (~10 ms), and one draw_locks(true) with
             * CAPS, WIN and FN all lit was 25-30 ms -- the last stall on
             * the board long enough to lose a keypress (measured
             * 2026-09-03: `worst 30ms blit` on every Fn+D exit). Stays on
             * this stage until the band matches the lock state. */
            if (draw_locks_staged(locks_stage_first)) {
                locks_stage_first = false;
                return;                      /* painted one; the rest next pass */
            }
            break;                           /* nothing left: advance */
        default:
            /* The overlays re-prime here: the band's status first. */
            conn_status_update();
            draw_text_slot(true);
            break;
    }
    po_restore_advance();
}

/* The startup callback: the boot's defer_exec after the splash. C1 starts the
 * restore under the dashboard, or leaves it WAITING for another owner's exit.
 * The bootloader splash has its own clear. */
uint32_t display_redraw_dashboard(uint32_t trigger_time, void *cb_arg) {
    (void)trigger_time;
    (void)cb_arg;
    po_apply(po_event(PO_EV_STARTUP, bkl_wake_hold, timer_read32()));
    return 0;   /* one-shot */
}

/* 12-10, the orientation setting (plans/SETTINGS-WINDOW-PLAN.md): the stored
 * KB_ORIENT_* to the panel, 0 the build's own. Before lcd_init() the init
 * sequence's; after it, at once, the panel's owner repainting. */
void display_apply_orientation(void) {
    uint8_t o = kb_eeconfig_get_orientation();
    lcd_set_flipped(o == KB_ORIENT_DEFAULT ? lcd_flipped_default() : o == KB_ORIENT_FLIPPED);
}

bool display_init_kb(void) {
    display_apply_orientation();   // the setting's, read by kb_eeconfig_init() before this
    lcd_init();          // GC9107 bring-up, rotation 270

    // Splash logo, held until the deferred dashboard repaint below.
    lcd_clear_rect(0, 0, PANEL_WIDTH, PANEL_HEIGHT);
    // All art lives in external flash now, so nothing can be drawn until the
    // index is read. An unprovisioned keyboard therefore shows a BLANK panel and
    // says so on the console -- there is no embedded fallback left to draw with,
    // which is the whole point (it reclaimed ~32KB of firmware). Provision with:
    //   ak820ctl flash write 0x0CE0000 graphics/res/flash_assets.bin
    if (flash_assets_init()) {
        dprintf("[assets] index ok, %u entries\n", flash_assets_count());
        lcd_draw_flash_image(ASSET_SONIXQMK, 0, 0);
    } else {
        dprintf("[assets] NO VALID INDEX at 0x%06lX -- panel stays blank.\n"
                "[assets] provision with: ak820ctl flash write 0x%06lX flash_assets.bin\n",
                (unsigned long)FLASH_ASSET_BASE, (unsigned long)FLASH_ASSET_BASE);
    }

    display_backlight_init();

    /* Stored clock format, else the compile-time default (24h). Raw
     * assignment: the dashboard has not been drawn yet, so there is nothing
     * to relayout. */
    uint8_t cm;
    if (kb_eeconfig_get_clock_mode(&cm)) clock_mode = cm;
    music_mode = kb_eeconfig_get_music_mode();   /* Elapsed when unset; raw, as the clock's */

    bool res = display_init_user();
    if (res)
        defer_exec(1500, display_redraw_dashboard, NULL);

    return true;
}

__attribute__((weak)) bool display_init_user(void) {
    return true;
}

__attribute__((weak)) bool display_housekeeping_task_user(void) {
    return true;
}

#include "bluetooth/ch582f_ajazz.h"   // connection state enum + getters
extern uint8_t ch582_get_battery(void);

// General blink phase: true during the first half of each period_ms cycle, so any
// element can gate its visibility on it. period_ms == 0 means always on (solid).
bool display_blink(uint16_t period_ms) {
    if (!period_ms) return true;
    return (timer_read32() % period_ms) < (period_ms / 2u);
}

// Connection-digit blink rates.
#define CONN_BLINK_PAIRING_MS 200   // pairing: fast
#define CONN_BLINK_LINKING_MS 700   // linking/reconnecting: slow
/* Failed: a lazy pulse that reads as DORMANT rather than busy. The slot is still
 * the one you selected, so blanking the digit threw away real information -- but
 * solid already means "connected", so it cannot be reused here. Confirmed on
 * hardware: a connect to an unreachable slot gives `5B 33 33 36`, and the
 * following `5B 23` (idle) is ignored by the parser, so REJECTED persists
 * indefinitely and the digit stayed gone for good. */
#define CONN_BLINK_FAILED_MS 2000   // failed: very slow, "stopped" not "trying"

/* Connection strip: all three transports shown at once, ordered LEFT-TO-RIGHT TO
 * MATCH THE PHYSICAL SWITCH (2.4G / wired / BT as seen from the top of the
 * board), with the inactive two dimmed. You read it the way you read the switch
 * under your fingers instead of decoding a single glyph.
 *
 * It is ONE 76x24 asset per state, not three 24x24 icons composited at runtime,
 * because flash assets are RGB565 with colour baked in -- lcd_draw_flash_image()
 * has no tint parameter, so "dim" has to be authored, not computed. Baking whole
 * rows also means one blit and no alignment arithmetic. Generated by the snippet
 * in assets/ from the original three icons.
 *
 * This replaced the date, which was redundant next to a computer clock. */
#define CONN_ICON_X   29   /* 5px clear of the OS logo: it shows a different kind of thing */
#define CONN_ICON_W   79   /* 3x24 icons + gaps of 3 and 4 (BT nudged 1px right for optical balance) */
#define CONN_ICON_H   24   /* was implicit in CONN_ICON_W while the icon was square */
#define CONN_NUM_X    (CONN_ICON_X + CONN_ICON_W + 1)
#define CONN_NUM_W    12

// Paints the whole three-transport strip for the current mode.
static void draw_conn_row(void) {
    uint16_t id = (connection_mode == CONN_MODE_BLUETOOTH) ? ASSET_CONN_ROW_BT
                : (connection_mode == CONN_MODE_2_4G)      ? ASSET_CONN_ROW_24G
                                                           : ASSET_CONN_ROW_CABLE;
    lcd_draw_flash_image(id, CONN_ICON_X, 0);
}

// Channel digit next to the connection icon, blinking to show link state:
//   connected -> solid digit;  linking/reconnecting -> slow blink;
//   pairing -> fast blink;  failed -> very slow pulse;  idle / USB -> no digit.
// Driven every housekeeping tick (~10 Hz) so the blink animates; the redraw is
// self-guarded so it only touches the panel on a visible transition.
static void draw_conn_number(bool force) {
    uint8_t slot  = ch582_get_target_slot();               // 1-3, or 0
    char    digit = (slot >= 1 && slot <= 3) ? (char)('0' + slot) : 0;

    /* No digit in 2.4G: ch582_get_target_slot() reports 1 there so the rest of
     * the driver has something to work with, but there is exactly ONE dongle and
     * no slot concept at all -- a "1" implies "slot 1 of several" and is worse
     * than nothing. State is not lost: the icon strip shows the radio, and the
     * status band spells out every non-connected state in words. */
    if (connection_mode == CONN_MODE_2_4G) digit = 0;

    char     c      = 0;   // the digit this state wants to show (0 = none)
    uint16_t period = 0;   // blink period; 0 = solid
    switch (ch582_get_conn_state()) {
        case CH582_CONN_CONNECTED: c = digit; period = 0;                     break;
        case CH582_CONN_PAIRING:   c = digit; period = CONN_BLINK_PAIRING_MS; break;
        case CH582_CONN_LINKING:   c = digit; period = CONN_BLINK_LINKING_MS; break;
        case CH582_CONN_REJECTED:  c = digit; period = CONN_BLINK_FAILED_MS;  break;
        default:                   c = 0;                                     break;
    }
    char shown = (c && display_blink(period)) ? c : 0;     // current blink-phase visibility

    static char last_shown = -1; // force the first paint
    if (!force && shown == last_shown) return;
    last_shown = shown;

    lcd_clear_rect(CONN_NUM_X, 0, CONN_NUM_W + 1, CONN_ICON_H);
    if (shown) {
        char s[2] = {shown, 0};
        lcd_draw_flash_text(FONT_STATUS, CONN_NUM_X, 2, s);
    }
}

// Battery icon, bottom-left. Body + terminal nub, with a proportional fill.
// Geometry is inclusive coordinates (lcd_fill_rect takes x0,y0,x1,y1).
#define BATT_X0    5   /* was 2: the LCD is recessed, so the bezel clips the outermost pixels */
/* +4, not +3: rows 126-127 were dead space below the icon, which read as the
 * battery row floating. LCD_OFF_Y is a controller offset, not lost rows, so the
 * full 0..127 is visible. One row of bottom margin is kept deliberately -- the
 * LCD is recessed and the bezel clips the outermost pixels, which is the same
 * reason BATT_X0 is 5 rather than 0. */
#define BATT_Y0    (STATUS_Y + 5)   /* icon 110..121, centred on the 20px digits' ink (109..123) */
#define BATT_W     24
#define BATT_H     12
#define BATT_X1    (BATT_X0 + BATT_W - 1)
#define BATT_Y1    (BATT_Y0 + BATT_H - 1)
#define BATT_NUB_W 2
#define BATT_NUB_INSET 4          // nub is shorter than the body, top and bottom
// Inner (fillable) area, one pixel inside the 1px outline.
#define BATT_IN_X0 (BATT_X0 + 2)
#define BATT_IN_Y0 (BATT_Y0 + 2)
#define BATT_IN_X1 (BATT_X1 - 2)
#define BATT_IN_Y1 (BATT_Y1 - 2)
#define BATT_IN_W  (BATT_IN_X1 - BATT_IN_X0 + 1)

#define COL_BATT_OK    0x07E0   // green
#define COL_BATT_WARN  0xFFE0   // amber
#define COL_BATT_LOW   0xF800   // red
#define COL_BOLT       0xFFE0   // yellow, matching the padlock

extern bool charge_is_charging(void);   // ak820pro.c

/* 9x14 charging bolt, sat just right of the battery so the two read as one
 * unit. Drawn from horizontal runs of a rasterised polygon -- a hand-placed
 * zigzag of rectangles came out looking like the digit "4"; the diagonals only
 * read as a bolt once they step a pixel at a time.
 *
 * Colour already signals charging (the icon goes cyan), but that is a subtle cue
 * if you do not know the code, and the gap between icon and percentage was dead
 * space anyway. */
#define BOLT_X  (BATT_X0 + BATT_W + BATT_NUB_W + 4)
#define BOLT_Y  (BATT_Y0 - 1)

/* The bolt's horizontal runs, {x0, y0, x1, y1} from the slot's origin. */
static const uint8_t bolt_runs[][4] = {
    {6, 0, 6, 0}, {5, 1, 6, 2}, {4, 3, 5, 4}, {3, 5, 5, 5}, {3, 6, 8, 6}, {2, 7, 7, 7},
    {4, 8, 7, 8}, {4, 9, 6, 9}, {4, 10, 5, 10}, {3, 11, 4, 12}, {3, 13, 3, 13},
};

// Bottom row: battery icon (left) + percentage (right-aligned).
/* Bolt footprint: bolt_runs paint x+2..x+8, y+0..y+13. */
#define BOLT_W    9
#define BOLT_H    14

/* 9x9 "no battery" cross, drawn in the bolt's slot -- the two are mutually
 * exclusive by construction (a board with no pack can never be charging), so
 * they can share the rect without either needing to know about the other.
 * Two-pixel strokes, clamped at the edges: the bolt's diagonals needed the same
 * weight before they read as anything at arm's length. */
#define CROSS_WH 12
/* Geometric centring puts it a pixel high against the battery outline beside it,
 * because the outline's visual mass sits low of its own bbox (the nub is inset).
 * Nudged by eye on hardware rather than by arithmetic. */
#define CROSS_Y_NUDGE 1
#define CROSS_Y_OFF (((BOLT_H - CROSS_WH) / 2) + CROSS_Y_NUDGE)

/* The power mode's bulb (plans/POWER-MODE-ICONS-PLAN.md) in the same slot:
 * its art and colours are graphics/power_bulb.c's since 10-27, which the
 * menu's Power page draws too. */
_Static_assert(BULB_MODES == POWER_MODE_COUNT && COL_FG == 0xFFFF, "power_bulb.c's modes and glass are this row's");
#define SLOT_NO_BULB 0xFFu

/* The slot is the union of the three: the bulb's rays make it 13 wide and
 * start it a row above the bolt, which moves down a row inside it to stay
 * where it was. Clearing less than the widest would leave the last columns of
 * whatever is taken down. Right edge x 47, so the row's text (at most 7
 * cells, from x 54: draw_battery's txt[8]) clears it. */
#define ICON_SLOT_W 13
#define ICON_SLOT_H 15
#define SLOT_Y      (BOLT_Y - 1)
#define BOLT_DY     (BOLT_Y - SLOT_Y)
_Static_assert(ICON_SLOT_W >= CROSS_WH && ICON_SLOT_W >= BOLT_W && ICON_SLOT_W >= BULB_W, "slot width");
_Static_assert(ICON_SLOT_H >= BOLT_H + BOLT_DY && ICON_SLOT_H >= BULB_H, "slot height");

static void slot_run(uint16_t *t, uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1, uint16_t col) {
    for (uint8_t y = y0; y <= y1 && y < ICON_SLOT_H; y++)
        for (uint8_t x = x0; x <= x1 && x < ICON_SLOT_W; x++) t[y * ICON_SLOT_W + x] = col;
}

/* The bolt slot -- the bolt, the cross, the mode's bulb, or blank -- as ONE
 * RAM tile in ONE transfer (flash 2c). It was a clear and 11 lcd_fill_rect
 * runs for the bolt, 24 for the cross, each paying an 11-byte window command
 * sent byte by byte: 19 ms at every plug-in, measured on flash 2b and 2c alike
 * (the plug-in snapshots of 2026-10-11), the lesson draw_ampm learned first.
 * The tile paints its own background, so no clear goes first, and it is
 * always the whole slot, so none leaves pixels under another. The bulb is
 * rasterized from its art into the same tile: no runs, no second transfer.
 * bulb is a power_mode_t, or SLOT_NO_BULB. */
static void draw_bolt_slot(bool absent, bool chrg, uint8_t bulb) {
    static uint16_t tile[ICON_SLOT_W * ICON_SLOT_H];
    memset(tile, 0, sizeof(tile));                      /* black background */
    if (absent) {
        /* Two-pixel strokes, clamped at the edges, CROSS_Y_OFF down. */
        for (uint8_t i = 0; i < CROSS_WH; i++) {
            uint8_t y = (uint8_t)(BOLT_DY + CROSS_Y_OFF + i);
            uint8_t a = i;                              /* the "\" stroke */
            uint8_t b = (uint8_t)(CROSS_WH - 1 - i);    /* the "/" stroke  */
            slot_run(tile, a, y, (a < CROSS_WH - 1) ? (uint8_t)(a + 1) : a, y, COL_BATT_LOW);
            slot_run(tile, (b > 0) ? (uint8_t)(b - 1) : b, y, b, y, COL_BATT_LOW);
        }
    } else if (chrg) {
        for (uint8_t i = 0; i < sizeof(bolt_runs) / sizeof(bolt_runs[0]); i++)
            slot_run(tile, bolt_runs[i][0], (uint8_t)(bolt_runs[i][1] + BOLT_DY), bolt_runs[i][2],
                     (uint8_t)(bolt_runs[i][3] + BOLT_DY), COL_BOLT);
    } else if (bulb < POWER_MODE_COUNT) {
        for (uint8_t y = 0; y < BULB_H; y++)
            for (uint8_t x = 0; x < BULB_W; x++)
                tile[y * ICON_SLOT_W + x] = power_bulb_px(bulb, x, y, tile[y * ICON_SLOT_W + x]);
    }
    /* CPU pushes share SPI0 with the DMA blits. lcd_blit_ram quiesces the bus
     * itself (bus_quiesce); the explicit wait is draw_ampm's pattern, and free
     * when the bus is idle. */
    lcd_blit_wait();
    lcd_blit_ram(tile, BOLT_X, SLOT_Y, ICON_SLOT_W, ICON_SLOT_H);
}
#define BATT_IN_H (BATT_IN_Y1 - BATT_IN_Y0 + 1)

/* draw_battery()'s pending components, one painted per call (flash 2c). */
#define BATT_DIRTY_OUTLINE 0x01u
#define BATT_DIRTY_BOLT    0x02u
#define BATT_DIRTY_TEXT    0x04u
#define BATT_DIRTY_BAR     0x08u
#define BATT_DIRTY_ALL     0x0Fu
static uint8_t batt_dirty = 0;
static uint8_t outline_edge = 0;     /* the outline's next edge: 0-4 */
static uint8_t txt_done   = 0;       /* glyphs of the current text painted */
static bool battery_outline_pending(void) { return (batt_dirty & BATT_DIRTY_OUTLINE) != 0; }
static bool    txt_placed = false;   /* its x is set and its vacated cells cleared */
/* At most ONE component per main-loop pass. display_housekeeping_task() runs
 * from the RTC second edge AND the 10 Hz tick, and a forced repaint (the
 * restore's battery stage) can run before both, so two or three can land in one pass
 * (codex, flash 2c finding 1 and its verification). display_pass_end(), the
 * last thing housekeeping_task_kb() does, clears this once a pass. */
static bool    batt_painted_this_pass = false;
#define BATT_TXT_CHUNK   3           /* glyphs per call: 10x23 is ~2.5 ms each */
/* The text slot, from the icon slot's right edge to the bezel margin: 76 px,
 * 7 cells of the 10 px face. An 8-cell text (BATT_TEXT_MAX: Both's "99% 160h")
 * closes its space to BATT_TXT_THIN px: 74 px, its first glyph 3 px clear of
 * the bulb (JD, 10-26). */
#define BATT_TXT_ROOM    (PANEL_WIDTH - 4 - (BOLT_X + ICON_SLOT_W))
#define BATT_TXT_THIN    4
static uint8_t batt_last_bulb = SLOT_NO_BULB;   /* the mode's bulb draw_battery() last wanted */

/* A bulb is up and the mode it shows has changed (Fn+B, or the low cap): the
 * 10 Hz tick calls draw_battery() for it, so the bulb follows Fn+B's overlay
 * rather than the next RTC second (codex, power-icons review, note 3). Only a
 * change of the lights' mode triggers it: Fn+B, or the low cap set or
 * cleared, which a plug-in at the cap does once (codex's verify). CHRG alone
 * never moves that mode, so an unsmoothed CHRG cannot repaint the slot faster
 * than before; a call made for a mode change samples it as any call does. */
static bool batt_bulb_stale(void) {
    return batt_last_bulb != SLOT_NO_BULB && (uint8_t)power_lights_mode() != batt_last_bulb;
}

static void draw_battery(bool force) {
    static bool     last_chrg  = false;
    /* A byte each where a value fits one (the panel is 128 px wide): the dev
     * build's RAM floor (P4, codex). */
    static uint8_t  last_fw    = 0;            /* fill bar width on the panel, px */
    static uint16_t last_col   = 0;            /* ...and its colour               */
    static uint8_t  last_txt_x = PANEL_WIDTH;  /* where the percent text starts   */
    static uint8_t  last_txt_w = 0;            /* ...and how wide it is            */
    static bool     last_absent = false;       /* no pack fitted: cross, no number */
    static char     last_txt[BATT_TEXT_MAX + 1] = "\x01";   /* what the text slot says ("\x01": never drawn) */

    /* The level is battery.c's, from the CH582F's `5C` -- a voltmeter on the
     * pack -- in whole percent (tenths with BATTERY_SHOW_TENTHS). Never VDD, which this row used to show: on battery
     * it is a buck-boost's output, pinned at 3.90 V, as informative as the
     * stock firmware's hardcoded 100. "Low" at the bottom rather than a "0%"
     * that reads as dead while the board still runs. When nothing is known
     * yet the bar stays down and the slot says what is known instead. */
    battery_state_t st   = battery_state();
    uint8_t         batt = battery_level_pct();   /* 0xFF unknown */
    char            txt[BATT_TEXT_MAX + 1];
#ifdef BATTERY_SHOW_TENTHS
    uint16_t        pm   = battery_level_permille();
#endif
    if (batt == 0 && st == BATTERY_STATE_BATTERY) snprintf(txt, sizeof(txt), "Low");
#ifdef BATTERY_SHOW_TENTHS
    /* Calibration view: "85.9%". 100% stays whole. 6 glyphs at most is 60 px
     * of the slot's 78, and a redraw is one text blit per 0.1% change. */
    else if (batt <= 100 && pm < 1000u)           snprintf(txt, sizeof(txt), "%u.%u%%", pm / 10u, pm % 10u);
#endif
    else if (batt <= 100) {
        /* The percent, with the hours of use under 10 h ("18% 6h"); or the
         * hours of use ("160h", the menu's Battery: JD, 10-25), or both
         * ("85% 160h", JD 10-26), once the estimate is ready; or nothing,
         * Icon only (10-30), where the bar alone shows the level. "Low",
         * "Charge", "USB" and "No Batt" stay in every view: they say what an
         * empty or red bar means. graphics/batt_text.c has the rules. */
        _Static_assert(sizeof(txt) == BATT_TEXT_MAX + 1u, "the text slot's cells and its NUL");
        batt_level_text(txt, batt, st == BATTERY_STATE_BATTERY, battery_time_left_min(),
                        battery_avg_minutes() >= 60u, kb_eeconfig_get_batt_view());
    }
    /* "Charge", not "Charging": at 10 px a cell that is 80 px against the 76
     * between the icon slot and the bezel margin, and it would start inside
     * the slot that a bolt toggle clears. */
    else if (st == BATTERY_STATE_CHARGING)        snprintf(txt, sizeof(txt), "Charge");
    else if (st == BATTERY_STATE_USB || st == BATTERY_STATE_FULL) snprintf(txt, sizeof(txt), "USB");
    else txt[0] = '\0';
    bool    chrg   = charge_is_charging();
    /* Latches false-to-true at most once per boot (indicators.c), so this costs
     * one repaint, not a flicker. */
    bool    absent = battery_is_absent();
    /* With no pack fitted the charger's state is meaningless, and on a charger
     * that cycles into an empty output it TOGGLES about once a second. Left
     * live it would retrigger this whole function -- repainting the cross and
     * re-blitting the 7-glyph label, ~11 ms of synchronous LCD work -- every
     * cycle, forever, for no change on the panel. Freeze it. */
    if (absent) chrg = false;

    // Charging state changes the bolt, so it has to retrigger a redraw as well
    // -- the level alone is not enough. Same for presence: it owns the same rect
    // as the bolt and suppresses the number.
    if (absent) snprintf(txt, sizeof(txt), "No Batt");
    bool same_txt = strcmp(txt, last_txt) == 0;

    /* ONE component per call (flash 2c). A plug-in changes the bolt, the text
     * and the bar at once, and painting all three in one pass made a 27 ms
     * pass, 19 ms of it here: over the 25 ms line where a keypress can be lost
     * (the plug-in snapshot of 2026-10-11; flash 2's plug-ins were 33 ms). The
     * bolt was a clear and 11 synchronous rects (one RAM tile since, which was
     * the real fix: draw_bolt_slot), the text one synchronous glyph each
     * (lcd_draw_flash_text_staged() never existed; see draw_debug_page),
     * and the bar a clear and a rect. What changed is marked in batt_dirty, and
     * each call paints the first mark: the outline (after a clear), the bolt,
     * the text, then the bar. The housekeeping tick calls back while marks
     * remain, so a plug-in settles in three ticks, ~300 ms. The restore's
     * battery stage paints only the outline itself. */
    if (force) {
        /* The caller (the staged restore) has just cleared the panel:
         * nothing of ours is on it. */
        last_fw = 0; last_txt_x = PANEL_WIDTH; last_txt_w = 0;
        txt_done = 0; txt_placed = false;
        outline_edge = 0;
        batt_dirty = BATT_DIRTY_ALL;
    }
    /* The bar the panel should show. Marked by the fill it would paint, not by
     * the level: at 0% the supply alone moves "Low"'s red sliver (codex, flash
     * 2c finding 3), and a level step inside one column needs no paint. */
    uint16_t want_fw = 0, want_col = 0;
    if (batt <= 100 && !absent) {
        // Proportional fill. Round up so any nonzero charge shows at least one
        // column -- an empty-looking icon at 3% would read as "dead".
        want_fw = (uint16_t)(((uint32_t)batt * BATT_IN_W + 99u) / 100u);
        if (want_fw > BATT_IN_W) want_fw = BATT_IN_W;
        /* "Low" keeps a red sliver: the text glyphs cannot be recoloured, and
         * an empty white outline beside it would not read as a warning. */
        if (want_fw == 0 && batt == 0 && st == BATTERY_STATE_BATTERY) want_fw = 2;
        /* Red where the low cap starts saving the lights (power.c's LOW_CAP_PM,
         * ~2 days at JD's logged use), amber from a third (~4 days): 50/20 was
         * set before the drains showed how far 20% goes. */
        want_col = (batt <= 15) ? COL_BATT_LOW
                 : (batt <= 33) ? COL_BATT_WARN
                                : COL_BATT_OK;
    }
    /* The mode's bulb: on battery only, where the ladder runs; on USB every
     * mode is Always on and the slot is the bolt's, or blank. Saver's while
     * the low cap holds the lights to its stages (power_lights_mode). */
    uint8_t bulb = (!absent && !chrg && battery_on_battery()) ? (uint8_t)power_lights_mode() : SLOT_NO_BULB;
    /* Charging state changes the bolt, and presence and the bulb own the same
     * rect: one mark, one tile, one transfer, whichever changed. */
    if (chrg != last_chrg || absent != last_absent || bulb != batt_last_bulb) batt_dirty |= BATT_DIRTY_BOLT;
    if (!same_txt) { batt_dirty |= BATT_DIRTY_TEXT; txt_done = 0; txt_placed = false; }
    if (want_fw != last_fw || (want_fw && want_col != last_col)) batt_dirty |= BATT_DIRTY_BAR;
    last_chrg      = chrg;
    last_absent    = absent;
    batt_last_bulb = bulb;
    memcpy(last_txt, txt, sizeof(last_txt));
    if (!batt_dirty || batt_painted_this_pass) return;
    batt_painted_this_pass = true;

    /* Repaint only what moved. This used to clear the whole 128x22 strip -- a
     * 5.6 KB DMA, ~7.6 ms with the main loop parked -- on every percent tick
     * and then redraw all of it, which with the four synchronous glyphs on top
     * came to ~20 ms: three milliseconds under the line where a keypress can
     * be lost (docs/display.md). None of that clearing was needed. The outline
     * never changes, a glyph blit overpaints its whole cell, and the bar and
     * the bolt have known rects -- so the outline is painted once, after a
     * forced repaint's clear, and everything else clears exactly the pixels it
     * vacates. */
    if (batt_dirty & BATT_DIRTY_OUTLINE) {
        uint16_t outline = COL_FG;
        // Body outline: four 1px edges rather than a filled rect, so the
        // interior stays background and the fill below can be drawn
        // independently. One edge a call: each fill's window goes a byte at
        // a time, and the five together were 9.6 ms of one pass (the display
        // probe, 10-24).
        switch (outline_edge) {
            case 0: lcd_fill_rect(BATT_X0, BATT_Y0, BATT_X1, BATT_Y0, outline); break;   // top
            case 1: lcd_fill_rect(BATT_X0, BATT_Y1, BATT_X1, BATT_Y1, outline); break;   // bottom
            case 2: lcd_fill_rect(BATT_X0, BATT_Y0, BATT_X0, BATT_Y1, outline); break;   // left
            case 3: lcd_fill_rect(BATT_X1, BATT_Y0, BATT_X1, BATT_Y1, outline); break;   // right
            default:   // terminal nub on the right
                lcd_fill_rect(BATT_X1 + 1, BATT_Y0 + BATT_NUB_INSET,
                              BATT_X1 + BATT_NUB_W, BATT_Y1 - BATT_NUB_INSET, outline);
                break;
        }
        if (++outline_edge > 4) {
            outline_edge = 0;
            batt_dirty &= (uint8_t)~BATT_DIRTY_OUTLINE;
        }
        return;
    }

    /* Outline stays white and the fill stays level-coloured even while
     * charging: the bolt carries that signal, so the two are orthogonal. The
     * earlier version recoloured the whole icon cyan, which hid the level
     * exactly when "15% and charging" is the most useful thing to know. */
    if (batt_dirty & BATT_DIRTY_BOLT) {
        /* One rect, four kinds of state, one transfer (draw_bolt_slot). */
        draw_bolt_slot(absent, chrg, bulb);
        batt_dirty &= (uint8_t)~BATT_DIRTY_BOLT;
        return;
    }

    /* The text slot: the level, "Low", a state word while the level is
     * unknown, or -- with no pack -- "No Batt", which at 10px/cell is 70px
     * against the 76px between the icon slot and the bezel margin.
     *
     * Right-aligned, so a SHORTER string starts further right and would leave
     * its old leftmost cells behind ("100%" -> "99%", and "No Batt" -> "5%").
     * Clear exactly what is vacated; a longer string overpaints every old cell
     * itself. 20px face: the clock crop freed the rows the small one was forced
     * into. Cell 23 at STATUS_Y = 104..126, ink 108..122, row 127 margin.
     * PANEL_WIDTH - 4 and not - 1, because viewed from the right the bezel
     * hides the last couple of columns -- which was clipping the '%'.
     *
     * Painted BATT_TXT_CHUNK glyphs a call, since one glyph is ~2.5 ms of
     * synchronous LCD work and "No Batt" whole was ~17.5 ms (codex, flash 2c
     * finding 2). The font is monospaced, so glyph i sits at x + i * adv,
     * less `thin` past a text's space when the text is wider than the slot:
     * every cell paints its background, the space's too, so the glyph after
     * it overpaints the space's right part and the cells still cover x to the
     * margin. A text that changes mid-way restarts at its own x: everything
     * left of it is cleared, and the rest is overpainted. */
    if (batt_dirty & BATT_DIRTY_TEXT) {
        uint8_t     n    = (uint8_t)strlen(txt);
        uint16_t    adv  = lcd_font_advance(FONT_STATUS);
        const char *sp   = strchr(txt, ' ');
        uint16_t    thin = (sp && n * adv > BATT_TXT_ROOM && adv > BATT_TXT_THIN)
                               ? (uint16_t)(adv - BATT_TXT_THIN) : 0u;
        if (!n) {
            if (last_txt_w) {
                lcd_clear_rect(last_txt_x, STATUS_Y, last_txt_w, lcd_font_height(FONT_STATUS));
                last_txt_x = PANEL_WIDTH; last_txt_w = 0;
            }
            txt_placed = false;
            batt_dirty &= (uint8_t)~BATT_DIRTY_TEXT;
            return;
        }
        if (!txt_placed) {
            uint16_t w     = (uint16_t)(n * adv - thin);
            uint16_t x     = (uint16_t)(PANEL_WIDTH - 4 - w);
            bool     clear = x > last_txt_x;
            if (clear)
                lcd_clear_rect(last_txt_x, STATUS_Y, (uint16_t)(x - last_txt_x), lcd_font_height(FONT_STATUS));
            last_txt_x = (uint8_t)x;
            last_txt_w = (uint8_t)w;
            txt_placed = true;
            /* A shortening text's clear is this call's work; its glyphs start
             * on the next (codex, flash 2c verification: clear plus three
             * glyphs in one pass). */
            if (clear) return;
        }
        uint8_t k = (uint8_t)(n - txt_done);
        if (k > BATT_TXT_CHUNK) k = BATT_TXT_CHUNK;
        for (uint8_t i = txt_done; i < txt_done + k; i++) {
            uint16_t gx = (uint16_t)(last_txt_x + i * adv - (sp && &txt[i] > sp ? thin : 0u));
            lcd_draw_flash_glyph(FONT_STATUS, txt[i], gx, STATUS_Y);
        }
        txt_done = (uint8_t)(txt_done + k);
        if (txt_done >= n) { txt_done = 0; txt_placed = false; batt_dirty &= (uint8_t)~BATT_DIRTY_TEXT; }
        return;
    }

    batt_dirty &= (uint8_t)~BATT_DIRTY_BAR;   /* the only mark left */
    /* With no level to fill (nothing known yet, or no pack, where a "0%" bar
     * next to the cross would state a flat battery and a missing one in the
     * same breath) want_fw is 0 and the bar comes down. A drop vacates columns
     * on the right; a rise, or a colour change at the 20/50 thresholds, is
     * covered by repainting the whole bar. */
    if (want_fw < last_fw)
        lcd_clear_rect((uint16_t)(BATT_IN_X0 + want_fw), BATT_IN_Y0, (uint16_t)(last_fw - want_fw), BATT_IN_H);
    if (want_fw > 0)
        lcd_fill_rect(BATT_IN_X0, BATT_IN_Y0, BATT_IN_X0 + want_fw - 1, BATT_IN_Y1, want_col);
    last_fw  = (uint8_t)want_fw;
    last_col = want_col;
}

// --- Lock indicator band ---------------------------------------------------
//
// The clock (Regular-30, 34 tall at CLOCK_Y 49) ends at y82 and the battery row
// starts at STATUS_Y 106, leaving exactly 23px -- which is the Medium-20 cell
// height, so one row of status text fits precisely.
//
// A single padlock marks "something is locked"; fixed-position labels say which.
// Labels never reflow, so their positions are learnable. The band is left black
// whenever nothing is locked -- this board lives on a desk in a dark room, and a
// permanently-lit row of words would defeat the point.
//
// Labels are white because lcd_draw_flash_text() has no colour parameter: the
// atlases are RGB565 with colour baked in, and a glyph blit paints its whole
// cell including the black background (no transparency). Colour is therefore
// only available from lcd_fill_rect, which is what draws the padlock.
//
// Labelled "WIN" even though the underlying flag is keymap_config.no_gui (which
// technically disables Cmd on a Mac). Deliberate: GUI-lock exists so the Windows
// key cannot yank you out of a fullscreen game. On macOS, locking Cmd would
// disable most hotkeys and nobody would enable it on purpose -- so the label is
// for the only context where the feature is meaningful. The padlock conveys
// "disabled"; the label says which key.
#define LOCK_Y      83
#define LOCK_PAD_X  4
/* 16px padlock inside the 23px band -> LOCK_Y+3 .. LOCK_Y+18, which the clear
 * rect (STATUS_Y - LOCK_Y = 22 since 10-28) fully covers. It did NOT while the band was
 * 17px: the padlock ran to LOCK_Y+18 against a clear of LOCK_Y+16, leaving its
 * bottom two rows on screen forever once the locks cleared. */
#define LOCK_PAD_Y  (LOCK_Y + 3)

/* Layout invariants the panel budget depends on (phase 3.3). The padlock one
 * was a real bug: while the lock band was briefly 17px, the 16px padlock at
 * LOCK_Y+3 overhung the band's clear rect and stayed lit forever. */
_Static_assert(STATUS_Y - LOCK_Y >= 19, "lock band must contain the 16px padlock drawn at LOCK_Y+3");
_Static_assert(STATUS_Y + 23 <= 128, "battery band (20px face, 23-row cell) must fit the panel");
_Static_assert(CLOCK_Y + CLOCK_BAND_H <= LOCK_Y, "clock band must not overlap the lock band");
#define LOCK_CAP_X  20                    // "CAPS" 4 glyphs = 40px -> 20..59
#define LOCK_WIN_X  64                    // "WIN"  3 glyphs = 30px -> 64..93
#define LOCK_SLOT3_X 96                   // shared: "FN" 20px, "SCR" 30px -> 96..125
#define COL_PADLOCK 0xFFE0                // yellow

extern bool lock_state_caps(void);        // ak820pro.c
extern bool lock_state_gui(void);
extern bool lock_state_fn(void);
extern bool lock_state_scroll(void);

// 13x16 padlock. The first attempt was 11x14 with a 5px-wide flat-topped
// shackle over an 11px body, which read as a blob -- too narrow relative to the
// body and visibly square on top. This widens the shackle to 9px and steps the
// crown in two rows (5 wide, then 7) so it reads as an arch at this size; a
// single-pixel step is all the rounding 16px affords.
static void draw_padlock(uint16_t x, uint16_t y, uint16_t col) {
    lcd_fill_rect(x + 4, y + 0, x + 8,  y + 0,  col);   // crown, narrowest
    lcd_fill_rect(x + 3, y + 1, x + 9,  y + 1,  col);   // crown, stepping out
    lcd_fill_rect(x + 2, y + 2, x + 3,  y + 7,  col);   // shackle left post
    lcd_fill_rect(x + 9, y + 2, x + 10, y + 7,  col);   // shackle right post
    lcd_fill_rect(x + 0, y + 7, x + 12, y + 15, col);   // body
}

/* Per-slot diffing, for the same reason the text band does it: this used to
 * clear the whole band and repaint every label whenever ANY bit changed, so
 * pressing Fn visibly flickered CAPS and the padlock -- pixels that were not
 * changing. The four slots are at fixed, non-overlapping x positions, so each
 * can be left alone unless its own content moves. */
#define LOCK_PAD_W  13
#define LOCK_PAD_H  16
#define LOCK_TXT_H  23                    /* FONT_STATUS cell height */
#define LOCK_CAP_W  40                    /* "CAPS" 4 glyphs @10px            */
#define LOCK_WIN_W  30                    /* "WIN"  3 glyphs                  */
#define LOCK_SL3_W  30                    /* "SCR" 3; covers "FN" shrinking   */
/* draw_battery() no longer clears its whole strip, so nothing erases lock-band
 * pixels that stray below LOCK_Y + LOCK_TXT_H. Since 10-28 the lock cells
 * reach ONE row into the battery strip (83 + 23 = 106 against STATUS_Y 105),
 * which is safe only because that row is blank on both sides, measured from
 * Iosevka-Medium-20.png: no glyph of the face has ink in its cell's row 0 (the
 * battery's row 105), and the labels CAPS, WIN, FN and SCR end at row 18, as
 * the padlock ends at LOCK_Y+18. Either repaint paints black over black there,
 * and the labels' clears of 23 rows clear a row the battery never inks. A label
 * with a descender (row 22 inked) would break it: keep them capitals, or move
 * LOCK_Y back to 82 and the clock with it. */
#define FONT_STATUS_ROW0_BLANK 1          /* rows at the 20px cell's top no glyph inks */
#define LOCK_LABEL_INK_END     18         /* the labels' and padlock's last inked row */
_Static_assert(LOCK_Y + LOCK_TXT_H <= STATUS_Y + FONT_STATUS_ROW0_BLANK, "lock band text cells may reach only the battery strip's blank row");
_Static_assert(LOCK_Y + LOCK_LABEL_INK_END < STATUS_Y && LOCK_PAD_Y + LOCK_PAD_H - 1 <= LOCK_Y + LOCK_LABEL_INK_END, "no lock ink in the battery strip");

static bool        shown_pad = false, shown_caps = false, shown_gui = false;
static const char *shown_sl3 = NULL;

/* The labels' own queue, which the pump serves ahead of the text queue: a
 * label's four synchronous glyphs (~10 ms) on the same 10 Hz tick as the
 * band's other owners made a Caps press's pass reach 25 ms (10-19, once in
 * ~600 toggles; plans/OVERRUN-CAPS-PLAN.md, part 2). Ten entries hold every
 * label at once (4 + 3 + 3). A label goes in whole or not at all, and
 * housekeeping waits for this queue as for the text queue, so a batch never
 * builds up behind another: a refused label leaves shown_* as it was, and the
 * next tick's diff tries again, with nothing of it on the panel. Served first
 * so the label follows its padlock within a few passes, never behind a
 * line of queued text. */
#define LQ_MAX 10u
static struct { uint16_t x; char c; } lq[LQ_MAX];   /* FONT_STATUS, at LOCK_Y */
static uint8_t  lq_n = 0, lq_i = 0;
static uint16_t lq_refused = 0;   /* labels refused for room: never expected */

static void lq_reset(void) { lq_n = lq_i = 0; }
static bool lq_pending(void) { return lq_i < lq_n; }

static bool lq_push_label(uint16_t x, const char *s) {
    uint16_t adv = lcd_font_advance(FONT_STATUS);
    uint8_t  n   = (uint8_t)strlen(s);
    if (!adv || lq_n + n > LQ_MAX) {
        if (lq_refused < 0xFFFFu) lq_refused++;
        return false;
    }
    for (uint8_t i = 0; i < n; i++) {
        lq[lq_n].x = (uint16_t)(x + i * adv);
        lq[lq_n].c = s[i];
        lq_n++;
    }
    return true;
}

/* A label: queued on the normal path; painted at once in the Fn+D restore,
 * which already stages the band one component a pass and runs while the pump
 * serves no queue. False if the queue had no room: nothing was queued. */
static bool lock_label(uint16_t x, const char *s, bool queued) {
    if (queued) return lq_push_label(x, s);
    lcd_draw_flash_text(FONT_STATUS, x, LOCK_Y, s);
    return true;
}

/* The band has just been cleared: nothing of ours is on it. */
static void locks_forget(void) {
    shown_pad = shown_caps = shown_gui = false;
    shown_sl3 = NULL;
}

/* Paint whatever differs from what is on the panel. With `one` set, stop after
 * the first component painted, so a caller stepping the Fn+D restore never
 * spends more than one label -- up to four synchronous glyphs, ~10 ms -- in a
 * single main-loop pass. `queued`: labels through the lock queue (the normal
 * path), else painted now (the restore). Returns true if anything was painted
 * or queued. */
static bool draw_locks_diff(bool one, bool queued) {
    bool caps = lock_state_caps();
    bool gui  = lock_state_gui();
    bool fn   = lock_state_fn();
    bool scr  = lock_state_scroll();

    /* The padlock means "locked", so it tracks the lock states only. A held Fn
     * layer is not a lock -- it lights its slot without one. That stays correct
     * if Fn is ever made a toggle (TG/TT) rather than momentary. */
    bool pad = caps || gui || scr;

    /* Third slot is shared. Scroll Lock wins when actually set -- this board has
     * no Scroll Lock key and macOS effectively never sets it, so in practice the
     * slot is Fn, but the state is not thrown away on the rare occasion some
     * other host or app does set it. A pointer compare is enough: both are
     * string literals. */
    const char *slot3 = scr ? "SCR" : (fn ? "FN" : NULL);

    bool did = false;
    if (pad != shown_pad) {
        if (pad) draw_padlock(LOCK_PAD_X, LOCK_PAD_Y, COL_PADLOCK);
        else     lcd_clear_rect(LOCK_PAD_X, LOCK_PAD_Y, LOCK_PAD_W, LOCK_PAD_H);
        shown_pad = pad;
        did = true;
        if (one) return true;
    }
    if (caps != shown_caps) {
        if (caps) { if (!lock_label(LOCK_CAP_X, "CAPS", queued)) return did; }
        else      lcd_clear_rect(LOCK_CAP_X, LOCK_Y, LOCK_CAP_W, LOCK_TXT_H);
        shown_caps = caps;
        did = true;
        if (one) return true;
    }
    if (gui != shown_gui) {
        if (gui) { if (!lock_label(LOCK_WIN_X, "WIN", queued)) return did; }
        else     lcd_clear_rect(LOCK_WIN_X, LOCK_Y, LOCK_WIN_W, LOCK_TXT_H);
        shown_gui = gui;
        did = true;
        if (one) return true;
    }
    if (slot3 != shown_sl3) {
        /* Clear first: "SCR" -> "FN" would otherwise strand the third glyph,
         * since a glyph blit only paints its own cell. The slot is blank
         * from here, whether or not its new label fits the queue. */
        lcd_clear_rect(LOCK_SLOT3_X, LOCK_Y, LOCK_SL3_W, LOCK_TXT_H);
        shown_sl3 = NULL;
        did = true;
        if (slot3 && !lock_label(LOCK_SLOT3_X, slot3, queued)) return true;
        shown_sl3 = slot3;
    }
    return did;
}

/* Normal path (10 Hz housekeeping): everything that changed, in one call, so a
 * Caps press shows its padlock and its label on the same tick. `force` means
 * the caller has just cleared the screen and nothing is drawn. */
static void draw_locks(bool force) {
    if (force) locks_forget();
    draw_locks_diff(false, true);
}

/* Fn+D restore: ONE component per call; `first` forgets the freshly cleared
 * band. Returns true while a call painted something -- keep calling. */
static bool draw_locks_staged(bool first) {
    if (first) locks_forget();
    return draw_locks_diff(true, false);
}


// --- Host text slot --------------------------------------------------------
//
// One line pushed from the host over raw HID, drawn in the 24px band between
// the top row and the clock (y25..48). The firmware assigns no meaning to the
// text -- a script decides what it says and how to abbreviate it.
//
// Deliberately NOT scrolling in v1. A marquee would redraw at ~10 Hz and keep
// the flash->LCD DMA busy far more than the current roughly-once-a-second
// cadence, and DMA contention is exactly what the eeconfig-write freeze was
// about (see rgb_matrix_eeprom_flush_allowed in ak820pro.c). Truncating to what
// fits is also just less distracting to sit next to.
//
// The whole payload fits one raw-HID packet: 12 characters at a 10px advance
// fills the 128px band, against ~27 usable bytes per packet. So there is no
// framing, no offsets and no partial-render window to design around.
#define TEXT_Y        27
#define TEXT_H        (CLOCK_Y - TEXT_Y)     // 31 rows, 27-57
#define TEXT_ICON_W   12
#define TEXT_ICON_GAP 2   /* tightened with the denser face: one more glyph */
#define TEXT_X        (TEXT_ICON_W + TEXT_ICON_GAP)
/* The per-line budgets in display.h (mirrored by MAXLEN in ak820text.py) are
 * derived facts; keep them provably in sync with the geometry. */
_Static_assert(DISPLAY_TEXT_MAX_L0 == (PANEL_WIDTH - TEXT_X) / FONT_SMALL_ADV, "line-0 budget vs icon gutter");
_Static_assert(DISPLAY_TEXT_MAX_L1 == (PANEL_WIDTH - TEXT_X2) / FONT_SMALL_ADV, "line-1 budget vs full width");
/* The faces' budgets (text_fit.h), cut when a line is queued: Small's are the
 * host's, so Small shows what it always has; Large's follow from the same x
 * and its 8 px advance (B6). text_buf keeps the host's whole line either way. */
_Static_assert(TEXT_FACE_LARGE == KB_FONT_LARGE && TEXT_FACE_SMALL == KB_FONT_SMALL && TEXT_FACE_REGULAR == KB_FONT_REGULAR,
               "text_fit.h's faces are kb_eeconfig's");
_Static_assert(TEXT_FIT_SMALL_L0 == DISPLAY_TEXT_MAX_L0 && TEXT_FIT_SMALL_L1 == DISPLAY_TEXT_MAX_L1, "Small's budgets are the host's");
_Static_assert(TEXT_FIT_LARGE_L0 == (PANEL_WIDTH - TEXT_X) / FONT_SONG_LARGE_ADV, "Large's line-0 budget vs icon gutter");
_Static_assert(TEXT_FIT_LARGE_L1 == (PANEL_WIDTH - TEXT_X2) / FONT_SONG_LARGE_ADV, "Large's line-1 budget vs full width");
/* Every cell a Large line can ask for is on the panel, which is what lets the
 * pseudo font's failure path be a fault's alone (lcd_bus.c): across for each
 * line's x, down for the two lines' y and the single line's. They stay in the
 * band besides, above the clock, as Cozette's do (the cell is 14 rows too). */
_Static_assert(TEXT_X + TEXT_FIT_LARGE_L0 * FONT_SONG_LARGE_ADV <= PANEL_WIDTH, "Large's line 0 on the panel");
_Static_assert(TEXT_X2 + TEXT_FIT_LARGE_L1 * FONT_SONG_LARGE_ADV <= PANEL_WIDTH, "Large's line 1 on the panel");
_Static_assert(LCD_FONT_SONG_LARGE_H + 1 == TEXT_LINE_H, "Large's cell is Cozette's 14 rows, the lines a row apart");
_Static_assert(TEXT_Y + TEXT_LINE_H + LCD_FONT_SONG_LARGE_H <= PANEL_HEIGHT && TEXT_Y + TEXT_FONT_DY + LCD_FONT_SONG_LARGE_H <= PANEL_HEIGHT,
               "Large's lines on the panel");
_Static_assert(TEXT_Y + TEXT_LINE_H + LCD_FONT_SONG_LARGE_H < CLOCK_Y && TEXT_Y + TEXT_FONT_DY + LCD_FONT_SONG_LARGE_H < CLOCK_Y,
               "and in the band, its gap row kept");

// Blank after this long with no update. Without it the panel would happily show
// last night's track forever if the host agent dies, the machine sleeps, or the
// cable is pulled -- and stale data presented confidently is worse than none.
#ifndef DISPLAY_TEXT_TIMEOUT_MS
#    define DISPLAY_TEXT_TIMEOUT_MS 180000u   /* 3 minutes */
#endif

#define COL_ICON_PLAY  0x07E0                 // green
#define COL_ICON_PAUSE 0xFFE0                 // amber
#define COL_ICON_STOP  0xF800                 // red

/* TWO lines, in the producer's order: ak820text.py's push_line() and the
 * daemon put the ARTIST on line 0, beside the icon, and the TITLE on line 1,
 * the wider line; a title alone takes line 0. Kept as separate buffers rather
 * than one wrapped string because the producer knows the semantic split and
 * we do not -- wrapping "Bohemian Rhapsody" mid word would look worse than
 * truncating it. Each keeps the host's whole line (19 and 21); the face's
 * budget cuts it when it is queued (queue_text_line), so a change of face
 * needs nothing resent. */
#define TEXT_LINES 2
static char     text_buf[TEXT_LINES][DISPLAY_TEXT_MAX + 1] = {{0}};
static uint8_t  text_icon    = DISPLAY_ICON_NONE;
static uint32_t text_stamp   = 0;
static bool     text_present = false;
static bool     text_dirty   = false;
/* A media key's guess at the icon, held apart from the host's so that it can
 * be taken back (icon_guess_expire). */
static bool     icon_guessed  = false;
static uint8_t  icon_host     = DISPLAY_ICON_NONE;
static uint32_t icon_guess_ms = 0;

/* What the slot draws: the host's text, unless the Music setting is Off
 * (plans/MUSIC-DISPLAY-PLAN.md). Off keeps the text (text_present: the
 * expiry, the readout's lease, the icon's updates, the getters run on it),
 * so a change back shows the song at once; only the drawing asks this. An
 * Off slot paints as an empty one, BAND_NONE, so it notes no message and
 * Lights out stays dark for a new song. */
static bool text_shown(void) {
    return text_present && music_mode != PLAYBACK_MUSIC_OFF;
}

/* A message appeared in the band: the power ladder's Minimal mode, which keeps
 * the backlight off on battery, lights it for a moment after one, or the
 * message would go unseen and the key that caused it would seem broken.
 *
 * Noted when a message is first PAINTED, not when it is posted: a link state
 * that changes under an alert, or an alert posted while the boot animation
 * owns the panel, is first seen when the band shows it, and a wake started
 * at the post could be over by then. Each source bumps its generation when
 * its content is new -- a setting's overlay, an alert, a link state or slot,
 * host text that differs -- and draw_text_slot() notes a generation the first
 * time it paints one. A message the band returns to (a failed link's two
 * texts alternating, the host text after an overlay expires) is a generation
 * already painted, so a persistent one cannot hold the screen lit all night;
 * nor can a host keepalive, which changes nothing. The pair gesture is noted
 * continuously by conn_status_update() instead, for as long as it shows. */
enum { BAND_NONE, BAND_ALERT, BAND_PARAM, BAND_PAIR, BAND_LINK, BAND_TEXT, BAND_KINDS };
static uint16_t band_gen[BAND_KINDS];       /* bumped when a source's content is new */
static uint16_t band_painted[BAND_KINDS];   /* the generation last painted, per source */
static uint32_t message_at   = 0;
static bool     message_seen = false;

static void note_message(void) {
    message_at   = timer_read32();
    message_seen = true;
}

bool display_message_recent(uint32_t ms) {
    return message_seen && timer_elapsed32(message_at) < ms;
}

static void band_mark_painted(uint8_t kind) {
    if (kind == BAND_NONE || kind == BAND_PAIR) return;
    if (band_painted[kind] != band_gen[kind]) {
        band_painted[kind] = band_gen[kind];
        note_message();
    }
}

void display_set_text_line(uint8_t line, uint8_t icon, const char *s, uint8_t len) {
    if (line >= TEXT_LINES) return;
    /* Per-line budget: line 0 loses the icon gutter, line 1 does not. */
    uint8_t max = (line == 0) ? DISPLAY_TEXT_MAX_L0 : DISPLAY_TEXT_MAX_L1;
    if (len > max) len = max;
    char prev[DISPLAY_TEXT_MAX + 1];
    strcpy(prev, text_buf[line]);          // for the change check below
    uint8_t n = 0;
    for (uint8_t i = 0; i < len && s[i]; i++) {
        char c = s[i];
        text_buf[line][n++] = (c >= 0x20 && c < 0x7F) ? c : '?';
    }
    text_buf[line][n] = '\0';
    uint8_t new_icon = (line == 0) ? ((icon <= DISPLAY_ICON_STOP) ? icon : DISPLAY_ICON_NONE)
                                   : text_icon;

    /* Redraw only on a real change. The host re-pushes on a keepalive to correct
     * the optimistic play/pause guess (see process_record_kb), so identical
     * pushes are routine -- repainting on each one would run the flash->LCD DMA
     * for nothing, and that DMA is one half of the eeconfig-write freeze.
     *
     * text_stamp still advances on EVERY push: it is the liveness heartbeat
     * behind DISPLAY_TEXT_TIMEOUT_MS, and gating it on change would expire the
     * band mid-track whenever a track ran longer than the timeout.
     *
     * A push that brings an EXPIRED slot back is a change too, though its
     * content is not: expiry keeps the buffers, so the same text after a
     * silence would otherwise leave the band blank (codex, Minimal verify). */
    bool changed     = strcmp(text_buf[line], prev) != 0 || new_icon != text_icon;
    bool was_present = text_present;
    if (line == 0) icon_guessed = false;   /* the host's icon; line 1 keeps the slot's */
    text_icon    = new_icon;
    text_stamp   = timer_read32();
    text_present = text_buf[0][0] || text_buf[1][0] || (text_icon != DISPLAY_ICON_NONE);
    if (!text_present) playback_title_gone();   /* an empty slot ends a readout set with it (codex, the stray-diagnostic review, P2 1) */
    if (changed || (text_present && !was_present)) {
        text_dirty = true;
        band_gen[BAND_TEXT]++;
    }
}

void display_set_text(uint8_t icon, const char *s, uint8_t len) {
    /* Legacy single-line entry point: line 0, and clear line 1 so a producer
     * that only knows about one line cannot leave a stale artist behind. The
     * clear is a change of its own: line 0 alone may be unchanged. */
    if (text_buf[1][0]) {
        text_buf[1][0] = '\0';
        text_dirty     = true;
        band_gen[BAND_TEXT]++;
    }
    display_set_text_line(0, icon, s, len);
}

/* Optimistic local flip when the user presses play/pause.
 *
 * The host poll is the authority, but it only runs every few seconds, and the
 * one moment the delay is annoying is when YOU pressed the key and are looking
 * at the screen. So guess immediately; the next host push overwrites it with
 * the truth, and a wrong guess self-corrects within one poll interval. That is
 * the crucial difference from tracking playback locally: this always converges.
 *
 * Deliberately does NOT touch text_stamp. The flip is a guess, not evidence the
 * host agent is still alive, so it must not extend the staleness window -- an
 * agent that died should still let the slot expire on schedule.
 *
 * The lock lights send nothing when the player ignored the key, so the guess
 * is taken back after PLAYBACK_KEY_GUESS_MS, as the readout's freeze is: the
 * host's icon is kept while the guess shows the other. */
static void icon_guess_expire(uint32_t now) {
    if (!icon_guessed || now - icon_guess_ms <= PLAYBACK_KEY_GUESS_MS) return;
    icon_guessed = false;
    if (text_icon == icon_host) return;
    text_icon  = icon_host;
    text_dirty = true;
    band_gen[BAND_TEXT]++;
}

void display_toggle_play_icon(void) {
    uint32_t now = timer_read32();
    icon_guess_expire(now);     /* a stale guess first: this press flips the host's icon */
    uint8_t flipped;
    if (text_icon == DISPLAY_ICON_PLAY) {
        flipped = DISPLAY_ICON_PAUSE;
    } else if (text_icon == DISPLAY_ICON_PAUSE) {
        flipped = DISPLAY_ICON_PLAY;
    } else {
        return;                 /* nothing playing -> nothing to guess about */
    }
    if (!icon_guessed) icon_host = text_icon;
    text_icon     = flipped;
    icon_guessed  = (text_icon != icon_host);   /* pressed back: the host's again */
    icon_guess_ms = now;
    text_dirty    = true;
    band_gen[BAND_TEXT]++;
}

/* The text slot's icon alone, keeping its lines: the lock-LED channel's
 * transport frame (type 3), which carries a play/pause without resending the
 * title. A no-op when no text is shown, since an icon alone brings nothing
 * back. It ends a media key's guess, but does NOT restart the slot's expiry:
 * a type 3 does not say which title it belongs to, so if the next title's
 * frame was lost it would keep the old one up indefinitely (codex, the
 * play-times verify, P2 1). Only a title renews the title. */
void display_set_text_icon(uint8_t icon) {
    if (!text_present) return;
    uint8_t new_icon = (icon <= DISPLAY_ICON_STOP) ? icon : DISPLAY_ICON_NONE;
    icon_guessed = false;
    if (new_icon == text_icon) return;
    text_icon    = new_icon;
    text_present = text_buf[0][0] || text_buf[1][0] || (text_icon != DISPLAY_ICON_NONE);
    if (!text_present) playback_title_gone();   /* an empty slot ends a readout set with it (codex, the stray-diagnostic review, P2 1) */
    text_dirty   = true;
    band_gen[BAND_TEXT]++;
}

void display_clear_text(void) {
    playback_title_gone();
    text_buf[0][0] = '\0';
    text_buf[1][0] = '\0';
    icon_guessed = false;
    text_icon    = DISPLAY_ICON_NONE;
    text_present = false;
    text_dirty   = true;
}

/* The face changed (font_set(): the menu's Font page, Reset settings, or the
 * live record over raw HID, which comes with the menu closed and the same
 * track up, so nothing else would mark the slot). The slot is queued again
 * through its ordinary paths, which read the face as each line is queued;
 * queue_line sees a line in another font as moved and queues every glyph,
 * and each new cell paints whole, so only columns the old run covered and
 * the new one doesn't are cleared. Not a new message: band_gen is left alone,
 * so Lights out lights nothing for it. How each case ends in the new face:
 *   - another owner (the menu, Fn+D, the animation): housekeeping skips the
 *     slot and text_dirty waits; the restore at the exit discards the queue,
 *     clears the panel and its forced text stage queues the lines afresh,
 *     clearing text_dirty, in the face of that moment;
 *   - the restore under way: its forced stage, if it is still to come, reads
 *     the new face; if it has run, text_dirty outlives it (only
 *     draw_text_slot() clears it) and the next tick after DONE repaints;
 *   - an overlay holding the band: the line is the overlay's, in its own
 *     face, and diffs to nothing; its release marks the slot again and the
 *     text comes back in the new face;
 *   - mid-repaint: queued glyphs keep their own font ids and finish, as does
 *     a staged sequence; the shadows say what was queued, so the next
 *     sequence moves whatever went out in the old face;
 *   - the 20px single line: its font doesn't change, so it diffs to nothing.
 * No new state: a flag already read every tick. */
void display_text_refont(void) {
    text_dirty = true;
}

/* How long the shown title has left before its expiry, from its stamp, not
 * from text_present: only draw_text_slot() services the expiry, and Fn+D or
 * an animation can hold that off (codex, the play-times fixes, P2 1). 0 when
 * nothing is shown or the lease is spent. Read-only. */
uint32_t display_text_lease_left(void) {
    if (!text_present) return 0;
    uint32_t age = timer_elapsed32(text_stamp);
    return age >= DISPLAY_TEXT_TIMEOUT_MS ? 0 : DISPLAY_TEXT_TIMEOUT_MS - age;
}

/* Read-only: what the text slot holds, for a test to compare against what it
 * sent (raw HID over the 2.4G dongle, stage 2: plans/RAWHID-24G-PLAN.md,
 * R3-6). Copies the line, NUL-terminated within max, and returns its length;
 * *icon and *present are the slot's. No drawing, no state change. */
uint8_t display_get_text_line(uint8_t line, char *out, uint8_t max, uint8_t *icon, bool *present) {
    if (icon) *icon = text_icon;
    if (present) *present = text_present;
    if (!out || max == 0) return 0;
    out[0] = '\0';
    if (line >= TEXT_LINES) return 0;
    uint8_t n = 0;
    while (n + 1u < max && text_buf[line][n]) {
        out[n] = text_buf[line][n];
        n++;
    }
    out[n] = '\0';
    return n;
}

/* Read-only: the playback state as last set, the position as set (not
 * advanced by the 1 Hz tick). */
void display_get_playback(bool *active, bool *ticking, uint16_t *pos, uint16_t *dur) {
    if (active) *active = pb.active;
    if (ticking) *ticking = playback_ticking(&pb);
    if (pos) *pos = pb_pos;
    if (dur) *dur = pb.dur;
}

// 12x12 transport glyphs from rectangles -- colour is only available here, not
// from the font atlases (their colour is baked in and a glyph blit paints its
// whole cell). Play is a stepped triangle, the same trick as the padlock crown.
static void draw_text_icon_runs(uint16_t x, uint16_t y, uint8_t icon);
static void draw_text_icon(uint16_t x, uint16_t y, uint8_t icon) {
    DPROBE(DP_TEXT_ICON, draw_text_icon_runs(x, y, icon));
}

/* The transport icon as ONE RAM tile in ONE transfer (flash 2e). Drawn as
 * lcd_fill_rect runs, the play triangle was ~9 ms (the flash 2d probe, music
 * playing), and draw_text_slot() can draw it twice in a call (icon_clobbered):
 * that pair was most of the page exit's 28 ms and the overlay retirement's
 * 23 ms. Same shapes, same colours; the tile paints its own black background
 * over x..x+11, y..y+11, the icon gutter, which holds nothing else whenever an
 * icon is wanted (the overlay draws none; line 0's text starts at TEXT_X, and
 * line 1 starts below the icon in the two-line layout). */
#define TEXT_ICON_PX 12
static void icon_run(uint16_t *t, uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1, uint16_t col) {
    for (uint8_t y = y0; y <= y1 && y < TEXT_ICON_PX; y++)
        for (uint8_t x = x0; x <= x1 && x < TEXT_ICON_PX; x++) t[y * TEXT_ICON_PX + x] = col;
}

static void draw_text_icon_runs(uint16_t x, uint16_t y, uint8_t icon) {
    static uint16_t tile[TEXT_ICON_PX * TEXT_ICON_PX];
    memset(tile, 0, sizeof(tile));                      /* black background */
    switch (icon) {
        case DISPLAY_ICON_PLAY:
            for (uint8_t i = 0; i < 6; i++)
                icon_run(tile, (uint8_t)(i * 2), i, (uint8_t)(i * 2 + 1), (uint8_t)(11 - i), COL_ICON_PLAY);
            break;
        case DISPLAY_ICON_PAUSE:
            icon_run(tile, 1, 0, 4, 11, COL_ICON_PAUSE);
            icon_run(tile, 7, 0, 10, 11, COL_ICON_PAUSE);
            break;
        case DISPLAY_ICON_STOP:
            icon_run(tile, 1, 0, 10, 11, COL_ICON_STOP);
            break;
        default:
            return;                                     /* no icon: draw nothing, as before */
    }
    lcd_blit_wait();                                    /* draw_ampm's pattern */
    lcd_blit_ram(tile, x, y, TEXT_ICON_PX, TEXT_ICON_PX);
}

/* --- Wireless status overlay ----------------------------------------------
 *
 * The icon strip says WHICH link and the channel digit says which slot, but
 * neither says what the link is DOING -- a blinking digit is only legible if you
 * already know that ~200 ms means pairing and ~700 ms means connecting. This
 * puts that in words.
 *
 * It borrows the host text band rather than adding a row: there is no spare
 * vertical space (top strip 0..24, this band 25..48, clock 49..82, locks 83..105,
 * battery 106..). Link events are transient and actionable while a track title
 * is ambient, so the overlay OUTRANKS host text while active and hands the band
 * straight back afterwards -- a title is displaced for seconds, never lost.
 *
 * CONNECTED is deliberately a brief confirmation, not a steady readout: the
 * solid digit already says "connected" indefinitely, so holding the words there
 * would permanently cost the music slot to say nothing new.
 *
 * ELEVEN characters, not DISPLAY_TEXT_MAX (12). Text is drawn from TEXT_X (16)
 * to leave the icon gutter, so 12 glyphs at a 10px advance would end at x=136 on
 * a 128px panel -- and the bezel clips the outermost columns besides. */
#define CONN_STATUS_HOLD_MS 3000u

/* The overlay draws no icon, so unlike the host slot it need not start at
 * TEXT_X (16). Drawing from 4 gives TWELVE glyphs (4 + 12*10 = 124) inside the
 * 128px panel while keeping the same 4px margin the battery row uses -- the LCD
 * is recessed and the bezel clips the outermost columns. */
#define CONN_STATUS_X   4
#define CONN_STATUS_MAX 12

/* Full period of the symptom/remedy alternation: half of it on each message.
 * Slow enough to finish reading, fast enough not to look frozen. */
#define CONN_STATUS_ALT_MS 3000

/* <0 = not holding; 0-100 = how far through BT_PAIR_HOLD_MS the hold is. */
static int16_t     pair_hint_pct = -1;
#define PAIR_BAR_CELLS 6
static char        conn_status_buf[CONN_STATUS_MAX + 1] = {0};

void display_set_pair_hint(int16_t pct) {
    pair_hint_pct = pct;
}

#ifdef PARAM_OVERLAY
static char     param_status_buf[CONN_STATUS_MAX + 1] = {0};
static uint32_t param_status_since                    = 0;
static bool     param_status_on                       = false;

void display_set_param_status(const char *s) {
    /* Every post is dropped while the menu's session is PENDING or OPEN,
     * Diagnostics included (C1); one already showing was cleared at entry. */
    if (s && po_session() != SESSION_NONE) return;
    if (!s) {
        if (param_status_on) { param_status_on = false; text_dirty = true; }
        return;
    }
    strncpy(param_status_buf, s, CONN_STATUS_MAX);
    param_status_buf[CONN_STATUS_MAX] = '\0';
    param_status_since = timer_read32();
    param_status_on    = true;
    text_dirty       = true;
    band_gen[BAND_PARAM]++;
}
#endif
/* --- Boot alert -------------------------------------------------------------
 * A recovery the user should KNOW ABOUT (a watchdog reset) is silent by
 * design in the daily build -- no console -- so it announces itself here:
 * top of the band priority (below only an active pair gesture) for
 * ALERT_HOLD_MS, then the band goes back to normal. Set once at post-init. */
#define ALERT_HOLD_MS 60000u
static char     alert_buf[CONN_STATUS_MAX + 1] = {0};
static uint32_t alert_since = 0;
static bool     alert_on    = false;

void display_set_alert(const char *msg) {
    strncpy(alert_buf, msg, CONN_STATUS_MAX);
    alert_buf[CONN_STATUS_MAX] = '\0';
    alert_since = timer_read32();
    alert_on    = true;
    text_dirty  = true;
    band_gen[BAND_ALERT]++;
}

/* The alert taken down early, only if it is still `msg`: the reserve's
 * "Charge now" when the cable arrives (power.c), not whatever replaced it. */
void display_clear_alert(const char *msg) {
    if (alert_on && strncmp(alert_buf, msg, CONN_STATUS_MAX) == 0) {
        alert_on   = false;
        text_dirty = true;
        band_gen[BAND_ALERT]++;
    }
}

static bool alert_active(void) {
    if (alert_on && timer_elapsed32(alert_since) >= ALERT_HOLD_MS) {
        alert_on   = false;
        text_dirty = true;
    }
    return alert_on;
}

bool display_band_busy(void) {
    /* The band isn't on the panel: another owner, a session (PENDING too:
     * param posts are dropped then), or a restore. The tests below stay. */
    if (po_owner_band_busy()) return true;
    if (pair_hint_pct >= 0) return true;
    if (alert_on && timer_elapsed32(alert_since) < ALERT_HOLD_MS) return true;
#ifdef PARAM_OVERLAY
    /* From the post, not the paint: an overlay the band has yet to draw is
     * one a notice would replace. */
    if (param_status_on && timer_elapsed32(param_status_since) < PARAM_OVERLAY_HOLD_MS) return true;
#endif
    return false;
}

static const char *conn_status_str   = NULL;   /* NULL = host text owns the band */
static uint8_t     conn_status_kind  = BAND_NONE;   /* conn_status_str's source */
static uint32_t    conn_status_since = 0;

static void conn_status_update(void) {
    /* In wired mode the CH582F is bypassed entirely, so its state is stale --
     * report nothing rather than whatever the last wireless session left. */
    uint8_t st = (connection_mode == CONN_MODE_WIRED)
                     ? (uint8_t)CH582_CONN_IDLE
                     : (uint8_t)ch582_get_conn_state();
    uint8_t slot = ch582_get_target_slot();

    static uint8_t last_st   = 0xFF;  /* 0xFF: force evaluation on the first tick */
    static uint8_t last_slot = 0xFF;

    /* `changed` means "conn_status_buf may now hold different text". Both the
     * state and the slot feed it: the state selects WHICH string is formatted
     * and the slot is embedded IN it. Tracking only the slot was a latent bug --
     * switching REJECTED -> PAIRING on the same slot rewrites the buffer while
     * its POINTER is unchanged, so a pointer compare alone would have left the
     * previous message on the panel. */
    bool changed = false;
    if (st != last_st) {
        last_st           = st;
        conn_status_since = timer_read32();
        changed           = true;
    }
    if (slot != last_slot) {
        last_slot = slot;
        changed   = true;
    }
    if (changed) band_gen[BAND_LINK]++;   /* even while hidden: first painted later */
    /* The pair bar shares conn_status_buf with the formatted link messages, and
     * a state change during the hold is used up under it: when the hold ends,
     * a link message formatted into the buffer has the same pointer, so it is
     * repainted on this alone (the 10-31 audit, F-036: the bar stayed up to
     * 1.5 s). */
    bool was_pair = conn_status_kind == BAND_PAIR;

    const char *want = NULL;

    /* The boot alert outranks everything except an active pair gesture: the
     * user must learn the board crashed and recovered, and a passive link
     * state or an RGB readout can wait a minute. */
    if (alert_active() && pair_hint_pct < 0) {
        if (conn_status_str != alert_buf) {
            conn_status_str = alert_buf;
            text_dirty      = true;
        }
        conn_status_kind = BAND_ALERT;
        return;
    }

#ifdef PARAM_OVERLAY
    /* Sits below the pair hint but above the link state: adjusting a setting is
     * an active gesture and wants immediate feedback, while a link state is
     * passive and will still be there in two seconds. */
    if (param_status_on) {
        if (timer_elapsed32(param_status_since) >= PARAM_OVERLAY_HOLD_MS) {
            param_status_on = false;
            text_dirty    = true;      /* expired: fall through and repaint */
        } else if (pair_hint_pct < 0) {
            if (conn_status_str != param_status_buf) {
                conn_status_str = param_status_buf;
                text_dirty      = true;
            }
            conn_status_kind = BAND_PARAM;
            return;
        }
    }
#endif

    /* Outranks every link state: during the hold the link state is whatever the
     * press kicked off (LINKING, or REJECTED if the slot is unreachable), and
     * showing "Link failed" while the user is mid-gesture is both wrong and
     * discouraging. The hold is what matters until it resolves. */
    if (pair_hint_pct >= 0) {
        note_message();   /* the gesture is in progress: keep the screen lit */
        /* A filling bar, not a static label: at 2 s a motionless message reads as
         * "nothing is happening" and invites letting go early, which is the exact
         * frustration a longer hold would otherwise cost. Progress makes the wait
         * legible, which is what makes 2 s strictly better than 1 s rather than
         * merely safer. */
        uint8_t filled = (uint8_t)((pair_hint_pct * PAIR_BAR_CELLS) / 100);
        if (filled > PAIR_BAR_CELLS) filled = PAIR_BAR_CELLS;
        char bar[CONN_STATUS_MAX + 1];
        int  n = 0;
        bar[n++] = 'P'; bar[n++] = 'a'; bar[n++] = 'i'; bar[n++] = 'r';
        bar[n++] = ':'; bar[n++] = ' ';
        for (uint8_t i = 0; i < PAIR_BAR_CELLS; i++)
            bar[n++] = (i < filled) ? '=' : ' ';
        bar[n] = '\0';

        if (conn_status_str != conn_status_buf || strcmp(conn_status_buf, bar) != 0) {
            strcpy(conn_status_buf, bar);
            conn_status_str = conn_status_buf;
            text_dirty      = true;
        }
        conn_status_kind = BAND_PAIR;
        return;
    }

    switch (st) {
        case CH582_CONN_PAIRING:
            if (connection_mode == CONN_MODE_2_4G) {
                want = "Pairing 2.4G";     /* the dongle pairs; no advertised name */
            } else {
                /* Show the EXACT advertised name, slot digit included, because
                 * the whole point is telling you what to look for in the phone's
                 * list. The module appends the slot to a stored prefix, giving
                 * "AK820 5.1-1". The "5.1" is Bluetooth-version marketing and
                 * means nothing -- but it IS what the host displays, so putting
                 * a tidier name here would be a lie.
                 *
                 * To actually rename it you would have to send 0xA9 (which this
                 * port never does) with framing documented only as "AK820 5.1-$",
                 * writing to module storage THAT CANNOT BE READ BACK. Verify the
                 * framing on the wire before attempting it. */
                if (display_blink(CONN_STATUS_ALT_MS)) {
                    /* The name alone is cryptic; the verb makes the two halves
                     * read as one sentence: "Pair with:" -> "AK820 5.1-2". */
                    want = "Pair with:";
                } else {
                    if (slot >= 1 && slot <= 3)
                        snprintf(conn_status_buf, sizeof(conn_status_buf), "AK820 5.1-%u", slot);
                    else
                        snprintf(conn_status_buf, sizeof(conn_status_buf), "AK820 5.1");
                    want = conn_status_buf;
                }
            }
            break;
        case CH582_CONN_LINKING:   want = "Connecting"; break;
        /* 0x36 is NOT in CH582F_PROTOCOL.md's 5B state table -- the "host
         * refused" reading is disassembly guesswork, never seen on the wire. So
         * describe the OBSERVABLE (no working link) and claim nothing about the
         * cause: "Refused" or "Not paired" would both assert more than is known.
         * This state also draws no digit, so without a word here the panel says
         * nothing at all. */
        case CH582_CONN_REJECTED:
            /* Alternate the symptom with the REMEDY. A failed link is the one
             * state where the panel can say something actionable, and we know
             * WHICH slot failed -- so name the single key rather than listing
             * Fn+Q/W/E and making the reader pick (which is 13 chars anyway,
             * one over budget).
             *
             * Deliberately NOT done for a long-lived LINKING. That state is
             * ambiguous: it is equally a dropped `5B 32` on a link that is
             * actually UP, and telling someone to hold the slot key there would
             * tear down a working connection to fix a display bug.
             *
             * The advice survives even if the 0x36 reading is wrong: re-pairing
             * the slot is a sane remedy for any stuck wireless state, which is
             * more than can be said for the label.
             *
             * Not after a deep sleep, until the module names a state again
             * (the 10-31 audit, F-023): a link that came up while the MCU
             * slept leaves REJECTED stale, and the remedy would tear it down. */
            if (ch582_link_state_stale() || display_blink(CONN_STATUS_ALT_MS)) {
                want = "Link failed";
            } else {
                /* Stock keymap: Fn+Q/W/E select BT slots 1-3, Fn+R the dongle. */
                char key = (connection_mode == CONN_MODE_2_4G) ? 'R'
                         : (slot == 1) ? 'Q' : (slot == 2) ? 'W' : (slot == 3) ? 'E' : 0;
                if (key) {
                    /* Name the duration: the hold is BT_PAIR_HOLD_MS (2 s) and
                     * now fires under the finger, so "2s" is a promise the
                     * firmware actually keeps. 12 chars exactly. */
                    snprintf(conn_status_buf, sizeof(conn_status_buf), "Hold Fn+%c 2s", key);
                } else {
                    snprintf(conn_status_buf, sizeof(conn_status_buf), "Fn+Q/W/E");
                }
                want = conn_status_buf;
            }
            break;
        case CH582_CONN_CONNECTED:
            if (timer_elapsed32(conn_status_since) < CONN_STATUS_HOLD_MS)
                want = "Connected";
            break;
        default: break;
    }

    /* Pointer compare covers the literals; `changed` covers the formatted
     * buffer, whose pointer is stable while its contents are not. */
    if (want != conn_status_str || ((changed || was_pair) && want == conn_status_buf)) {
        conn_status_str = want;
        text_dirty      = true;   /* overlay appeared, changed, or was released */
    }
    conn_status_kind = want ? BAND_LINK : BAND_NONE;
}

/* ---- Text band: draw a BOUNDED number of glyphs per pass -------------------
 *
 * lcd_draw_flash_text() issues one DMA blit PER GLYPH and spins on each, so a
 * two-line update was ~40 sequential blocking waits on the main loop -- the
 * same loop that scans the matrix. Measured at 53 ms, which at typing speed
 * (a character roughly every 125 ms) is ample to swallow a keystroke. Isolated
 * by experiment: with the host text producer stopped, four reboots produced
 * zero stalls over 15 ms; with it running, 53 ms on both boots.
 *
 * Most of that is per-glyph OVERHEAD, not data: a 6x14 glyph is 168 bytes, but
 * each one pays a window command, a flash read command, and a DMA arm.
 *
 * SUPERSEDED: the next design was to paint ONE LINE per housekeeping pass,
 * composed in RAM and blitted once (lcd_draw_flash_text_staged). That function
 * was declared and never defined (see draw_debug_page's note). The glyph queue
 * below is what the band uses.
 *
 * The clear rect and icon are drawn ONCE per repaint, on the first pass --
 * repeating them on every resume would erase the glyphs already painted. */
/* One LINE per housekeeping pass, composed in RAM and blitted once.
 *
 * The first attempt at this budgeted per GLYPH, which bounded the stall but
 * made every update crawl in letter by letter -- visibly worse, and it hit the
 * RGB readout too, where instant feedback is the whole point.
 *
 * SUPERSEDED, as above: lcd_draw_flash_text_staged() was to pay the per-glyph
 * setup once and blit a line whole. It never existed. The glyph queue below
 * bounds every pass instead, one glyph per main-loop pass. */
/* Glyph queue: up to two runs (line 0, line 1), painted ONE GLYPH PER MAIN-LOOP
 * ITERATION by display_blit_pump(). Each turn either arms a DMA or returns on a
 * single lcd_blit_busy() compare, so the band never blocks the matrix scan.
 *
 * At ~390 Hz a 20-glyph line completes in ~50 ms -- below the threshold where
 * anyone sees it arrive. The earlier one-glyph-per-HOUSEKEEPING-tick version
 * looked identical on paper and took 2 s, because 10 Hz was the wrong clock.
 * Granularity was never the problem; the tick was. */
#define GQ_RUNS  3                      /* line 0, line 1, clock band      */
/* Slot 2 (GQ_SLOT_CLOCK, defined above) carries the clock band. Routing it
 * through the same queue+shadow machinery is what removed the blocking full
 * repaints (audit BW-2/3: playback relayout ~22 ms, clock force repaint
 * ~16 ms, both on the loop that scans the matrix). */
/* Longest single run any slot can queue (the playback buffer). Text callers
 * clamp to their own budgets before reaching queue_line. */
#define GQ_LINE_MAX PLAYBACK_MAX
#define GQ_MAX  (DISPLAY_TEXT_MAX_L0 + DISPLAY_TEXT_MAX_L1 + GQ_LINE_MAX)

/* The queue holds INDIVIDUAL GLYPHS, not runs, because a repaint normally
 * touches only the cells whose character actually changed -- "Bright 25%" to
 * "Bright 26%" is one blit, not eleven. */
static struct { uint16_t font, x, y; char c; } gq[GQ_MAX];
static uint8_t gq_n = 0, gq_i = 0;

/* What is CURRENTLY on the panel, so the next repaint can diff against it. */
static struct {
    uint16_t font, x, y;
    char     s[GQ_LINE_MAX + 1];
    bool     valid;
    bool     dropped;   /* the last queue_line lost a glyph: some of it may be up */
    bool     blank;     /* valid, and blank under ANY rect the slot could own (after a full clear) */
} shadow[GQ_RUNS];
/* Every shadow was marked blank by the restore's clear and nothing has
 * forgotten them since: the restore's text slot stage can trust them. */
static bool shadows_trusted = false;
static bool gq_retry_clock = false;   /* housekeeping turns it into clock_force_repaint */

static uint8_t last_icon_drawn = DISPLAY_ICON_NONE;
static uint16_t last_icon_y    = 0;

#define TEXT_ICON_H 12          /* draw_text_icon paints rows y..y+11 */
_Static_assert(TEXT_ICON_H == TEXT_ICON_PX && TEXT_ICON_W == TEXT_ICON_PX, "the icon tile is the icon's whole box");

static bool icon_clobbered = false;

static bool rects_overlap(uint16_t ax, uint16_t ay, uint16_t aw, uint16_t ah,
                          uint16_t bx, uint16_t by, uint16_t bw, uint16_t bh) {
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

/* EVERY clear in this band goes through here, and it is the invariant the whole
 * diffing scheme rests on: a shadow may only claim "already painted" for pixels
 * that are still on the panel.
 *
 * The band has three overlapping owners in a 14px-wide gutter -- the transport
 * icon (x 0..11), the overlay (x 4.., it starts left of TEXT_X to buy a twelfth
 * character) and line 1 (x 2..). So one owner's cleanup routinely erases
 * another's pixels, and a diffing renderer will then never repaint them,
 * because its shadow still says they are there. That is not an edge case; it
 * happened twice, and both times it was permanent damage rather than a flicker:
 *
 *   - the retiring overlay's clear (x 4..) ate the icon, leaving columns 0..3
 *   - the icon block's gutter clear (full band height) ate the first two
 *     glyphs of line 1, which never came back
 *
 * Rather than hand-patching each pair as it is discovered, any clear now
 * invalidates every shadow it touches, so the next pass repaints them. Add a
 * new owner to this band and it is covered automatically.
 *
 * ⚠️ DO NOT "FIX" THE ICON/OVERLAP BY DRAWING THE ICON AFTER THE TEXT. That
 * breaks the other direction: entering the overlay, the icon's clear erases the
 * overlay's first glyph at x=4. Icon-first is required. */
static uint16_t band_clears;   /* every band_clear: the staged text slot's measure of a heavy step */
static void band_clear(uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    DPROBE(DP_BAND_CLEAR, lcd_clear_rect(x, y, w, h));
    band_clears++;

    if (last_icon_drawn != DISPLAY_ICON_NONE &&
        rects_overlap(x, y, w, h, 0, last_icon_y, TEXT_ICON_W, TEXT_ICON_H))
        icon_clobbered = true;

    for (uint8_t i = 0; i < GQ_RUNS; i++) {
        if (!shadow[i].valid) continue;
        uint16_t adv = lcd_font_advance(shadow[i].font);
        uint16_t hh  = lcd_font_height(shadow[i].font);
        if (!adv || !hh) continue;
        if (rects_overlap(x, y, w, h, shadow[i].x, shadow[i].y,
                          (uint16_t)(strlen(shadow[i].s) * adv), hh))
            shadow[i].valid = false;   /* forces a full repaint of that line */
    }
}

static void gq_reset(void) { gq_n = gq_i = 0; }
static bool gq_pending(void) { return gq_i < gq_n; }

bool display_bus_idle(void) {
    return !gq_pending() && !lq_pending() && !po_restoring() && !lcd_blit_busy();
}

static void shadow_invalidate(void) {
    for (uint8_t i = 0; i < GQ_RUNS; i++) shadow[i].valid = shadow[i].dropped = shadow[i].blank = false;
    shadows_trusted = false;
    last_icon_drawn = DISPLAY_ICON_NONE;
    icon_clobbered  = false;
    ampm.shown      = false;   /* the AM/PM glyph is its own shadow */
}

/* GQ_MAX holds the largest batch one tick queues (both text lines and the
 * clock band), and housekeeping waits for the queue to empty, so a full
 * queue is not expected. If it ever happens, the glyph is counted and the
 * caller hears of it: queue_line then forgets its shadow and asks again. */
static uint16_t gq_dropped = 0;
static bool gq_push(uint16_t font, uint16_t x, uint16_t y, char c) {
    if (gq_n >= GQ_MAX) {
        if (gq_dropped < 0xFFFFu) gq_dropped++;
        return false;
    }
    gq[gq_n].font = font; gq[gq_n].x = x; gq[gq_n].y = y; gq[gq_n].c = c;
    gq_n++;
    return true;
}

/* Called every main-loop iteration. Cheap by construction: one compare while
 * the DMA is running, one DMA arm when it is not. */
/* The bus stayed busy for this pass. A healthy blit completes in well under a
 * millisecond; one whose completion was lost never does. Give it a generous
 * grace, then run the bounded recovery -- teardown, counter, [lcd] console
 * line -- exactly as a blocking wait would. */
static void pump_bus_busy(bool *blocked, uint32_t *since) {
    if (!*blocked) {
        *blocked = true;
        *since   = timer_read32();
    } else if (timer_elapsed32(*since) > 50) {
        lcd_blit_wait();
        *blocked = false;
    }
}

/* One queued label or glyph: the ordinary drain, and RESIDUAL's. The labels
 * first (see LQ_MAX). Nothing on this path calls lcd_blit_wait() (the old
 * gq_flush did, as a side effect), so a wedged blit would park the queue AND
 * the deferring housekeeping pass forever, freezing every band.
 * pump_bus_busy() bounds it. */
static void pump_one_queued(bool *blocked, uint32_t *since) {
    if (lq_pending()) {
        if (!lcd_draw_flash_glyph_try(FONT_STATUS, lq[lq_i].c, lq[lq_i].x, LOCK_Y)) {
            pump_bus_busy(blocked, since);
            return;
        }
        *blocked = false;
        if (++lq_i >= lq_n) lq_reset();
        return;
    }
    if (gq_i >= gq_n) {
        *blocked = false;
        return;
    }
    if (!lcd_draw_flash_glyph_try(gq[gq_i].font, gq[gq_i].c, gq[gq_i].x, gq[gq_i].y)) {
        pump_bus_busy(blocked, since);
        return;                        /* try again next iteration */
    }
    *blocked = false;
    if (++gq_i >= gq_n) gq_reset();
}

static void restore_done(void);

/* RESIDUAL (C1): what the stages left, one thing a pass, run by the restore
 * itself: the dashboard's own painters stay gated until DONE. The pump's
 * restore dispatch used to return before the queue drain, so the restore
 * drains the queues itself. */
static void residual_step(bool *blocked, uint32_t *since) {
    po_residual_in_t in = {
        .busy      = lcd_blit_busy(),
        .lq        = lq_pending(),
        .gq        = gq_pending(),
        .batt      = batt_dirty || batt_bulb_stale(),
        .logo_os   = logo_os_stale,
        .logo_conn = logo_conn_stale,
        .lost      = lcd_blit_lost_pending(),
    };
    switch (po_residual_next(&in, timer_read32())) {
        case PO_RES_RECOVER:
            pump_bus_busy(blocked, since);
            return;
        case PO_RES_LQ:
        case PO_RES_GQ:
            pump_one_queued(blocked, since);
            return;
        case PO_RES_BATT:
            *blocked = false;
            draw_battery(false);   /* one component; incremental, and not gated on the owner */
            return;
        case PO_RES_LOGO_OS:
            *blocked = false;
            logo_os_stale = false;
            lcd_draw_flash_image(mac_mode ? ASSET_APPLE_ICON_24X24 : ASSET_WINDOWS_ICON_24X24, 0, 0);
            return;
        case PO_RES_LOGO_CONN:
            *blocked = false;
            logo_conn_stale = false;
            draw_conn_row();
            return;
        case PO_RES_DONE:
            restore_done();
            return;
        default:   /* WAIT, RESTART (its band 1 next pass) */
            *blocked = false;
            return;
    }
}

/* A transfer given up for good, taken once a pass at the pump's top and handed
 * to the owner's handler (C1, "Loss"). Nothing else takes it. Under the
 * dashboard panel_owner.c records it as damage at once, and the restore's
 * RESIDUAL repairs it when the 5 s cooldown allows, so a bus that keeps
 * failing can't become a repaint loop. */
static void display_loss(void) {
    uint16_t a = po_loss(timer_read32());
    menu_note_loss();
    if (a & PO_ACT_RESET_BUFFERS) menu_screen_invalidate();
    if (a & PO_ACT_DEBUG_ENTER) debug_page_invalidate();
    if (a & PO_ACT_ANIM_STOP) anim_toggle();   /* its stop hands the panel back (display_anim_end) */
    dprintf("[display] a blit was given up: owner %u repairs\n", (unsigned)po_owner());
}

void display_blit_pump(void) {
    static uint32_t blocked_since = 0;
    static bool     blocked       = false;

    if (pass_deferred) return;   /* a deep sleep's recovery used the PCF this pass */
    if (clock_ticked_this_pass) return;   /* the second's clock diff ran this pass */
    if (dbg_composed_this_pass) return;   /* the debug page composed this pass */

    /* A blit given up for good left pixels unpainted that a shadow claims are
     * there (codex review, 2026-09-23, finding 13). */
    if (lcd_blit_lost_take()) display_loss();

    switch (po_owner()) {
        case PANEL_DEBUG:
            /* The debug page owns the panel outright, so the band queue is idle
             * and there is no contention. One cell per pass, same budget as a
             * queued glyph -- and the same grace-then-recover on a busy bus,
             * which it used to retry forever (codex review, finding 12). */
            if (lcd_blit_busy()) { pump_bus_busy(&blocked, &blocked_since); return; }
            blocked = false;
            DPROBE(DP_DBG_GLYPH, dbg_pumped_this_pass = debug_pump_glyph());
#ifdef AK820_DEV_HOOKS
            debug_done_note();   /* C10: the completed generation catches up as it happens */
#endif
            return;
        case PANEL_MENU:
            /* The menu's one bounded operation (C3), the same recovery. */
            if (lcd_blit_busy()) { pump_bus_busy(&blocked, &blocked_since); return; }
            blocked = false;
            menu_pump();
            return;
        case PANEL_ANIM:
            /* The animation's frames are its own DMAs, and anim_task() only
             * waits for blit_done: a lost completion was never given up. The
             * same bounded recovery here, and its loss stops the animation. */
            if (lcd_blit_busy()) pump_bus_busy(&blocked, &blocked_since);
            else blocked = false;
            return;
        case PANEL_DASH:
            break;
    }

    /* Restoring the dashboard: one step per pass, ahead of the queue because
     * the first band discards whatever is in it. */
    if (po_phase() == RESTORE_RESIDUAL) {
        residual_step(&blocked, &blocked_since);
        return;
    }
    if (po_restoring()) {
        blocked = false;
#ifdef AK820_DEV_HOOKS
        uint8_t st = po_restore_step();   /* 1..14, before the step advances it */
        DPROBE(DP_RESTORE0 + st - 1u, debug_restore_step());
#else
        debug_restore_step();
#endif
        return;
    }

    pump_one_queued(&blocked, &blocked_since);
}

/* Throw away everything queued and forget the panel contents. For the two
 * moments the queue's contents become lies: a full-screen clear, and the
 * bootloader splash. NOT a flush -- the old synchronous gq_flush() drained up
 * to a full two-line repaint (~40 glyphs ~= 52 ms, the original keystroke-
 * eater number) on the loop that scans the matrix whenever a band transition
 * met another owner's redraw (audit BW-1). Nothing waits for the pump any
 * more; owners DEFER instead (see display_housekeeping_task). */
static void display_queue_discard(void) {
    gq_reset();
    shadow_invalidate();
    /* The labels' queue too, and the lock band is blank (or under the
     * splash): forget it here, beside the shadows, never on a queue's
     * ordinary completion, or a Caps-off would skip its clear. */
    lq_reset();
    locks_forget();
}

/* Queue one line, drawing ONLY what differs from what is already on the panel.
 *
 * This is what the clock does, and it is why the clock never flickered while
 * this band did: a glyph blit paints its whole cell INCLUDING the background,
 * so overwriting a cell fully replaces it and no clear is needed. Clearing
 * first is what made a one-character change read as a flash -- the band spent
 * the paint time empty.
 *
 * Only a shorter string needs any clearing, and only of the cells it vacates. */
static void queue_line(uint8_t slot, uint16_t font, uint16_t x, uint16_t y,
                       const char *str) {
    if (slot >= GQ_RUNS) return;
    uint16_t adv = lcd_font_advance(font);
    uint16_t h   = lcd_font_height(font);
    if (!adv || !h) return;

    uint8_t n = (uint8_t)strlen(str);
    if (n > GQ_LINE_MAX) n = GQ_LINE_MAX;

    /* Two distinct non-diffable states, and conflating them was a real bug:
     *
     *   moved   -- the shadow is VALID but the run is elsewhere (font/x/y
     *              changed): the old cells are KNOWN, clear exactly them.
     *   unknown -- the shadow is INVALID (some clear overlapped this run and
     *              band_clear dropped it): the panel content here is UNKNOWN,
     *              and may be WIDER than the new run. Treating this as
     *              "nothing there" skipped the trailing-cell clear and left
     *              "Connectedg" on the panel (the retiring line-1 clear
     *              invalidates the overlay's shadow every time the band
     *              changes hands, so the shrink-by-one-cell transition never
     *              saw its vacated-cell clear). Clear the FULL band width at
     *              this line's rect -- the only safe answer to unknown. The
     *              cascade is convergent: invalidating a neighbour makes IT
     *              full-clear its own rect next paint, and the text-line
     *              rects don't mutually overlap. */
    bool unknown = !shadow[slot].valid;
    bool moved   = !unknown && !shadow[slot].blank &&
                   (shadow[slot].font != font || shadow[slot].x != x || shadow[slot].y != y);
    uint8_t old_n = (moved || unknown) ? 0 : (uint8_t)strlen(shadow[slot].s);

    if (moved) {
        uint16_t oadv = lcd_font_advance(shadow[slot].font);
        uint16_t oh   = lcd_font_height(shadow[slot].font);
        uint16_t ox   = shadow[slot].x, oy = shadow[slot].y;
        uint16_t ow   = (uint16_t)(strlen(shadow[slot].s) * oadv);
        uint16_t nw   = (uint16_t)(n * adv);
        if (oadv && oh) {
            if (oy == y && oh == h) {
                /* Same row, same height (the clock format change, a playback
                 * relayout at the same size, the song text's change of face:
                 * both its faces are 14 rows, B6): the new cells will
                 * overwrite everything they cover, so clear ONLY the columns
                 * the old run vacates. The old digits stay up until each cell
                 * is repainted -- no black flash. */
                if (ox < x) band_clear(ox, oy, (uint16_t)(x - ox), oh);
                if (ox + ow > x + nw)
                    band_clear((uint16_t)(x + nw), oy, (uint16_t)(ox + ow - (x + nw)), oh);
            } else {
                band_clear(ox, oy, ow, oh);
            }
        }
    } else if (unknown) {
        band_clear(0, y, PANEL_WIDTH, h);
    }

    bool dropped = false;
    for (uint8_t i = 0; i < n; i++)
        if (moved || unknown || i >= old_n || shadow[slot].s[i] != str[i])
            if (!gq_push(font, (uint16_t)(x + i * adv), y, str[i])) dropped = true;

    /* Cells the new string no longer occupies keep their old glyphs otherwise. */
    if (old_n > n)
        band_clear((uint16_t)(x + n * adv), y,
                   (uint16_t)((old_n - n) * adv), h);

    memcpy(shadow[slot].s, str, n);
    shadow[slot].s[n] = '\0';
    shadow[slot].font = font; shadow[slot].x = x; shadow[slot].y = y;
    shadow[slot].valid   = !dropped;
    shadow[slot].dropped = dropped;
    shadow[slot].blank   = false;
    /* A glyph that did not fit: the shadow is unknown, so the next paint
     * clears the row and draws it all, and the owner is asked again (the
     * clock through housekeeping: draw_clock clears clock_force_repaint
     * after its own call). retire_line clears such a row whole. */
    if (dropped) {
        if (slot == GQ_SLOT_CLOCK) gq_retry_clock = true;
        else text_dirty = true;
    }
}

/* Declare a slot KNOWN EMPTY at a layout: the caller has just cleared the
 * whole band (every pixel the slot could own), so the next queue_line at
 * this font/x/y paints every cell WITHOUT the unknown-path full-width clear.
 * Only valid right after such a clear -- lying here is the stray-glyph bug. */
/* The panel was just cleared whole (the restore's last band succeeded):
 * every slot is blank wherever it lands, so its first paint clears nothing.
 * Only true right after such a clear -- lying here is the stray-glyph bug. */
static void shadow_mark_all_blank(void) {
    for (uint8_t i = 0; i < GQ_RUNS; i++) {
        shadow[i].s[0]    = '\0';
        shadow[i].valid   = true;
        shadow[i].dropped = false;
        shadow[i].blank   = true;
    }
    last_icon_drawn = DISPLAY_ICON_NONE;
    icon_clobbered  = false;
    ampm.shown      = false;
    shadows_trusted = true;
}

static void shadow_mark_empty(uint8_t slot, uint16_t font, uint16_t x, uint16_t y) {
    if (slot >= GQ_RUNS) return;
    shadow[slot].blank = false;
    shadow[slot].font  = font;
    shadow[slot].x     = x;
    shadow[slot].y     = y;
    shadow[slot].s[0]  = '\0';
    shadow[slot].valid = true;
    shadow[slot].dropped = false;
}

/* Retire a line that is no longer shown, clearing only what it occupied. */
static void retire_line(uint8_t slot) {
    if (slot >= GQ_RUNS) return;
    if (shadow[slot].valid && shadow[slot].blank) return;   /* nothing of it is up */
    if (!shadow[slot].valid) {
        /* A line that lost a glyph may be partly up: clear its whole row. */
        uint16_t dh = lcd_font_height(shadow[slot].font);
        if (shadow[slot].dropped && dh) band_clear(0, shadow[slot].y, PANEL_WIDTH, dh);
        shadow[slot].dropped = false;
        return;
    }
    uint16_t adv = lcd_font_advance(shadow[slot].font);
    uint16_t h   = lcd_font_height(shadow[slot].font);
    if (adv && h)
        band_clear(shadow[slot].x, shadow[slot].y,
                       (uint16_t)(strlen(shadow[slot].s) * adv), h);
    shadow[slot].valid = false;
}

/* The housekeeping repaint, staged (C10's whole-pass target; GREMLIN-RESULTS
 * §19b-c): a track change from two lines to one cleared the old icon, drew
 * the new one, cleared the vacated cells and the retired line, and redrew the
 * icon if a clear reached it -- 13.4 ms of one pass (the probe: the icon
 * 3.7 ms, each clear up to 2.7), and a 19.6 ms pass with the rest.
 *
 * Now at most one HEAVY step (a clear, or an icon drawn) a main-loop PASS --
 * ts_heavy_this_pass, cleared by display_pass_end(), since the RTC edge and
 * the 10 Hz block can both call in one pass (codex) -- and a step that does
 * neither goes straight on to the next. The icon first (see band_clear).
 *
 * ⚠️ THE LINES' ORDER IS ABOUT PIXELS, NOT CALLS. Staged, a line's glyphs
 * can finish painting before the next step runs, so no later step may clear
 * over a line already painted. The big face's line 0 (y 30-52) overlaps line
 * 1's row (y 42-55): a sequence that retires line 1 (one line, the overlay,
 * none) retires it FIRST, then paints line 0. Two lines keep 0 then 1: line
 * 1's clears stay in its own row, below line 0's small one (y 27-40). Painting
 * line 0 first and retiring line 1 after cut the new title's bottom off for
 * good (codex, f78e1157). The forced path, all in one pass with line 0's
 * glyphs still queued during line 1's clear, keeps its old order.
 *
 * The layout and the icon are decided at the start; the strings are read as
 * each line is queued. A change mid-sequence leaves text_dirty set for the
 * next one. The forced path (the restore's text stage, after a whole-panel
 * clear) still runs it all at once and cancels a staged sequence. */
typedef enum { TS_IDLE = 0, TS_ICON_CLEAR, TS_ICON_DRAW, TS_LINE_A, TS_LINE_B, TS_ICON_FIX } ts_step_t;
typedef enum { TS_NONE = 0, TS_STATUS, TS_TWO, TS_ONE } ts_layout_t;
static ts_step_t   ts_step = TS_IDLE;
static ts_layout_t ts_layout;
static uint8_t     ts_icon;
static uint16_t    ts_icon_y;
static bool        ts_heavy_this_pass = false;

/* Host text line `line` into its slot (the same number) at x, y, in the face
 * the menu's Font setting picks now: Small, Cozette, exactly as before; Large,
 * the pseudo font. Cut to the face's budget on the way (text_fit.c), the
 * buffer kept whole, so queue_line diffs and shadows only what is shown. The
 * 20px single line doesn't come here: its face is the setting's in neither. */
static void queue_text_line(uint8_t line, uint16_t x, uint16_t y) {
    const uint8_t face = kb_eeconfig_get_font();
    char          cut[DISPLAY_TEXT_MAX + 1];   /* the stack's, for the call: no static RAM */
    const uint8_t n = text_fit_len(face, line, text_buf[line]);
    memcpy(cut, text_buf[line], n);
    cut[n] = '\0';
    /* Regular keeps the song's title in Bold (JD, 10-28: "we still judiciously
     * use bold"): line 1, or line 0 alone, which is the title then; the
     * artist above it in Regular. Line 1's arrival or retirement moves line
     * 0's font id, which queue_line repaints as a moved run. */
    const bool title = line == 1u || !text_buf[1][0];
    queue_line(line, face == TEXT_FACE_SMALL ? FONT_SMALL : face == TEXT_FACE_REGULAR && !title ? FONT_SONG_REGULAR : FONT_SONG_LARGE,
               x, y, cut);
}

static void text_line_step(uint8_t line) {
    /* What the sequence started with, unless it has gone since (the text
     * expired, the overlay released): then the line retires, and text_dirty
     * brings the next sequence. */
    ts_layout_t lay = ts_layout;
    if ((lay == TS_STATUS && !conn_status_str) || ((lay == TS_TWO || lay == TS_ONE) && !text_shown())) lay = TS_NONE;
    if (line == 0) band_mark_painted(lay == TS_STATUS ? conn_status_kind : lay == TS_NONE ? BAND_NONE : BAND_TEXT);
    if (lay == TS_STATUS) {
        if (line == 0) queue_line(0, FONT_STATUS, CONN_STATUS_X, TEXT_Y + TEXT_BIG_DY, conn_status_str);
        else retire_line(1);
    } else if (lay == TS_TWO) {
        if (line == 0) queue_text_line(0, TEXT_X, TEXT_Y);
        else queue_text_line(1, TEXT_X2, TEXT_Y + TEXT_LINE_H);
    } else if (lay == TS_ONE) {
        if (line == 0) {
            if (strlen(text_buf[0]) <= TEXT_BIG_MAX) queue_line(0, FONT_STATUS, TEXT_X, TEXT_Y + TEXT_BIG_DY, text_buf[0]);
            else queue_text_line(0, TEXT_X, TEXT_Y + TEXT_FONT_DY);
        } else retire_line(1);
    } else {
        retire_line(line);
    }
}

/* Steps until one is heavy, or this pass has had its heavy step. */
static void text_slot_steps(void) {
    /* Two lines: 0 then 1. Otherwise line 1 retires first (the comment above). */
    const uint8_t first = ts_layout == TS_TWO ? 0 : 1;
    while (ts_step != TS_IDLE && !ts_heavy_this_pass) {
        /* The icon the sequence began with, unless the lines have gone since
         * (the Music setting's Off, a host's clear, the expiry): then its
         * steps draw none and clear the one up, and the next sequence, which
         * text_dirty brings, decides from there (codex, the Music plan's
         * reviews: a sequence dropped instead left a line or a clipped icon). */
        const uint8_t icon  = text_shown() ? ts_icon : (uint8_t)DISPLAY_ICON_NONE;
        bool          moved = icon != last_icon_drawn || ts_icon_y != last_icon_y;
        uint16_t clears = band_clears;
        bool     heavy  = false;
        switch (ts_step) {
            case TS_ICON_CLEAR:
                if (moved && last_icon_drawn != DISPLAY_ICON_NONE) {
                    band_clear(0, last_icon_y, TEXT_ICON_W, TEXT_ICON_H);
                    /* The truth from here: nothing is drawn there, so nothing
                     * of it is damaged either. */
                    last_icon_drawn = DISPLAY_ICON_NONE;
                    icon_clobbered  = false;
                    heavy           = true;
                }
                ts_step = TS_ICON_DRAW;
                break;
            case TS_ICON_DRAW:
                /* None to draw: last_icon_drawn stays what is up (an icon the
                 * clear above passed over, the lines hidden since). */
                if (moved && icon != DISPLAY_ICON_NONE) {
                    draw_text_icon(0, ts_icon_y, icon);
                    last_icon_drawn = icon;
                    last_icon_y     = ts_icon_y;
                    icon_clobbered  = false;   /* just painted it; only LATER clears matter */
                    heavy           = true;
                }
                ts_step = TS_LINE_A;
                break;
            case TS_LINE_A:
                text_line_step(first);
                heavy   = band_clears != clears;
                ts_step = TS_LINE_B;
                break;
            case TS_LINE_B:
                text_line_step((uint8_t)(1u - first));
                heavy   = band_clears != clears;
                ts_step = TS_ICON_FIX;
                break;
            case TS_ICON_FIX:
                /* Repaint the icon if a text clear reached into it. The damage
                 * is kept until then: a sequence that ends with the lines
                 * hidden leaves it for the next to repair (codex). */
                if (icon_clobbered && icon != DISPLAY_ICON_NONE && last_icon_drawn == icon) {
                    draw_text_icon(0, ts_icon_y, icon);
                    icon_clobbered = false;
                    heavy          = true;
                }
                ts_step = TS_IDLE;
                break;
            default:
                ts_step = TS_IDLE;
                break;
        }
        if (heavy) ts_heavy_this_pass = true;
    }
}

static void draw_text_slot(bool force) {
    // Expire before drawing, so a stale slot blanks itself without the host
    // having to send anything; and a media key's guess at the icon likewise.
    if (text_present && timer_elapsed32(text_stamp) > DISPLAY_TEXT_TIMEOUT_MS) {
        text_present = false;
        text_dirty   = true;
        playback_title_gone();
    }
    icon_guess_expire(timer_read32());
    if (!force && ts_step != TS_IDLE) {   /* a staged repaint under way: its next step */
        text_slot_steps();
        return;
    }
    if (!force && !text_dirty) return;
    /* A previous diff is still being pumped: computing a new one against a
     * half-painted panel would corrupt the shadows. Keep the dirty flag and
     * come back next tick -- the pump finishes a full line in ~50 ms at
     * main-loop rate, so the deferral is at most one 100 ms tick. */
    if (!force && gq_pending()) return;
    text_dirty = false;
    /* icon_clobbered is kept: damage done since the icon was last painted is
     * repaired by this sequence's fix (or the forced path's, below), not
     * forgotten (codex, the Music plan's review of the code, 3). */
    ts_step    = TS_IDLE;   /* forced: whatever was staged is repainted whole below */

    if (force) {
        /* A forced repaint follows a full-screen clear (the Fn+D restore's
         * clear bands; display_redraw_dashboard's lcd_clear_rect), so the band
         * is already blank, and nothing the callers draw between lands in it.
         * A band clear here as well was ~8 ms of the page exit's 28 ms for
         * nothing (flash 2d probe). The restore marks the shadows blank when
         * its clear completes (shadow_mark_all_blank), and those are kept:
         * forgetting them made each line's first paint a full-width clear of
         * black on black, most of this stage's 16 ms (the probe, 10-24).
         * Anything else forgets them, and each line clears its own row. */
        if (!shadows_trusted) shadow_invalidate();
        shadows_trusted = false;
    }

    /* --- icon: only when it actually changes ------------------------------ */
    uint8_t  want_icon = DISPLAY_ICON_NONE;
    uint16_t icon_y    = 0;
    if (!conn_status_str && text_shown() && text_icon != DISPLAY_ICON_NONE) {
        want_icon = text_icon;
        /* Centre on the CAP band, not the cell -- see the measured figures at
         * the top of this file. The icon centre is y+5.5; the 13px cap band
         * centre is cell_top+5.5, so the icon's y IS the text's cell top.
         * Large's crop has the same centre at the same y, so neither y here
         * depends on the face, and a change of face leaves the icon alone.
         *
         * The 20px case cannot land exactly: its cap centre is cell_top+11
         * against the icon's +5.5, so the ideal y is fractional (x.5). It is
         * rounded up, leaving the icon 0.5px high -- the direction optical
         * centring prefers, and the only alternative is 0.5px low. */
        if (text_buf[1][0])                       icon_y = TEXT_Y;
        else if (strlen(text_buf[0]) <= TEXT_BIG_MAX)
                                                  icon_y = TEXT_Y + TEXT_BIG_DY + 5;
        else                                      icon_y = TEXT_Y + TEXT_FONT_DY;
    }
    if (!force) {   /* staged: this tick's first heavy step, the rest on later ticks */
        ts_icon   = want_icon;
        ts_icon_y = icon_y;
        ts_layout = conn_status_str                ? TS_STATUS
                  : text_shown() && text_buf[1][0] ? TS_TWO
                  : text_shown() && text_buf[0][0] ? TS_ONE
                                                   : TS_NONE;
        ts_step   = TS_ICON_CLEAR;
        text_slot_steps();
        return;
    }
    if (want_icon != last_icon_drawn || icon_y != last_icon_y) {
        /* Clear only where the OLD icon actually was. This used to wipe the
         * full gutter for the whole band height, which reached down into
         * line 1 and took its first two glyphs with it. */
        if (last_icon_drawn != DISPLAY_ICON_NONE)
            band_clear(0, last_icon_y, TEXT_ICON_W, TEXT_ICON_H);
        if (want_icon != DISPLAY_ICON_NONE) draw_text_icon(0, icon_y, want_icon);
        last_icon_drawn = want_icon;
        last_icon_y     = icon_y;
        icon_clobbered  = false;   /* just painted it; only LATER clears matter */
    }

    /* --- text ------------------------------------------------------------- */
    band_mark_painted(conn_status_str ? conn_status_kind : text_shown() ? BAND_TEXT : BAND_NONE);
    if (conn_status_str) {
        queue_line(0, FONT_STATUS, CONN_STATUS_X, TEXT_Y + TEXT_BIG_DY, conn_status_str);
        retire_line(1);
    } else if (text_shown() && text_buf[1][0]) {
        queue_text_line(0, TEXT_X,  TEXT_Y);
        queue_text_line(1, TEXT_X2, TEXT_Y + TEXT_LINE_H);
    } else if (text_shown() && text_buf[0][0]) {
        if (strlen(text_buf[0]) <= TEXT_BIG_MAX) queue_line(0, FONT_STATUS, TEXT_X, TEXT_Y + TEXT_BIG_DY, text_buf[0]);
        else queue_text_line(0, TEXT_X, TEXT_Y + TEXT_FONT_DY);
        retire_line(1);
    } else {
        retire_line(0);
        retire_line(1);
    }

    /* Repaint the icon if a text clear reached into it. Costs one blit, and
     * only on a transition that is already repainting -- in the steady state
     * nothing clears the gutter and this never fires. */
    if (icon_clobbered && want_icon != DISPLAY_ICON_NONE) {
        draw_text_icon(0, icon_y, want_icon);
        icon_clobbered = false;
    }
}

/* The Music setting, from the menu, Fn+M and a profile's load (the raw
 * setter: the callers persist it, as the clock's). It repaints what the
 * change moves, through the paths a song's own changes take: the band's
 * owner (the whole-band clear), Elapsed <-> Remaining (the readout's diff
 * path), the song's lines into or out of Off (the staged text slot). A staged
 * sequence under way runs on: its steps read text_shown() as they go, so it
 * paints no icon after Off (codex, the plan's review, 7), and text_dirty
 * brings the next. Dropping it instead could leave an old line's remains or
 * a clipped icon (codex, the code's review, 2 and 3). */
void display_set_music_mode(uint8_t music) {
    if (music >= PLAYBACK_MUSIC_MODES) music = PLAYBACK_MUSIC_ELAPSED;
    if (music == music_mode) return;
    bool owned = pb_owns(), shown = text_shown();
    music_mode = music;
    if (pb_owns() != owned) clock_force_repaint = true;
    else if (pb_owns()) pb_repaint = true;
    if (text_shown() != shown) text_dirty = true;
}

uint8_t display_get_music_mode(void) {
    return music_mode;
}

uint8_t display_music_mode_next(uint8_t music) {
    return (uint8_t)((music + 1u) % PLAYBACK_MUSIC_MODES);   /* the page's order: Elapsed, Remaining, Music+clock, Off */
}


/* Clock-sync plan 3.9: on an RTC second edge, run ONE extra pass of the
 * fully gated task below so the digits change within a main-loop pass
 * (~2.5 ms) of the tick instead of 0-100 ms later at the 10 Hz cadence.
 * Every gate (user hook, pause, splash, gq_pending, the last_shown_sec
 * latch) is inside display_housekeeping_task(); nothing is moved. Fires at
 * most once per RTC second, never per iteration. */
/* Clock-sync plan 3.6: boot phase acquisition waits for the splash to be
 * gone before it starts polling the PCF. */
bool display_splash_done(void) { return splash_cleared; }

#ifdef AK820_DEV_HOOKS
/* C10 (op 27 sub 10 and sub 5 byte 31). The page counts as painted when its
 * clear is done, its grid clean, no composition pending -- neither forced
 * nor an RTC second not yet composed -- and no transfer or loss is waiting;
 * then dbg_done_gen catches up with dbg_gen. */
static bool debug_painted(void);
static void debug_done_note(void) {
    if (debug_painted()) dbg_done_gen = dbg_gen;
}
static bool debug_painted(void) {
    if (!OWNER_IS(PANEL_DEBUG) || !dbg_composed || debug_clear_band || dbg_force_recompose) return false;
    if (dbg_dirty != 0) return false;
    if (lcd_blit_busy() || lcd_blit_lost_pending()) return false;
    rtc_time_t t;
    uint8_t    now = rtc_get_time(&t) ? t.seconds : 0xFFu;
    return now == dbg_sec;
}
void display_debug_meas(uint8_t *page, uint8_t *gen, uint8_t *done_gen, uint8_t *sec) {
    if (debug_painted()) dbg_done_gen = dbg_gen;
    *page     = OWNER_IS(PANEL_DEBUG) ? 1u : 0u;   /* 2 was the camera page's */
    *gen      = dbg_gen;
    *done_gen = dbg_done_gen;
    *sec      = dbg_sec;
}
bool display_debug_done(void) {
    if (!debug_painted()) return false;
    dbg_done_gen = dbg_gen;
    return true;
}

/* HC_DEVHOOK op 2: probe page 0 or 1 as 14 u16 microsecond values. */
void display_probe_fill(uint8_t page, uint8_t *out28) {
    memset(out28, 0, 28);
    for (uint8_t k = 0; k < 14; k++) {
        uint16_t i = (uint16_t)(page * 14u + k);
        if (i >= DP_N) break;
        uint64_t us = (uint64_t)dprobe_max[i] * 1000000u / CH_CFG_ST_FREQUENCY;
        if (us > 0xFFFFu) us = 0xFFFFu;
        out28[2 * k]     = (uint8_t)us;
        out28[2 * k + 1] = (uint8_t)(us >> 8);
    }
}

void display_probe_reset(void) { memset(dprobe_max, 0, sizeof(dprobe_max)); }
#endif

/* --- A deep sleep's wake (sleep.c; plans/DEEP-SLEEP-BUILD-PLAN.md, section 4,
 * steps 6 and 9) ---------------------------------------------------------------
 * At the wake: host content expired (no host refreshes it while the board
 * sleeps, and a 3 min text could otherwise come back hours later), the
 * backlight held dark. Once the clock is set and the level debited
 * (display_wake_corrected): both repaints scheduled, one component a pass
 * rather than at the second's or the 10 Hz cadence, and the hold released
 * when both are painted from the corrected state and the bus is idle (the
 * final DMA done, not just the queue empty). With no clock to wait for (off,
 * playback's band, Fn+D or the animation owning the panel), only the row. */
static bool     wake_painting     = false;
static bool     wake_clock_due    = false;
static bool     wake_batt_due     = false;
static uint16_t wake_clock_target = 0;

void display_defer_pass(void) {
    pass_deferred = true;
}

bool display_pass_deferred(void) {
    return pass_deferred;
}

void display_sleep_wake(void) {
    bkl_wake_hold = true;
    wake_painting = false;
    /* Not expected: DSB_MENU keeps the board awake while a session is open.
     * Recorded (op 27's sticky bits), and the session closes when the hold
     * lifts (C1). */
    if (po_session() == SESSION_OPEN) (void)display_po_event(PO_EV_WAKE_WHILE_OPEN);
    if (text_present) {
        text_present = false;
        text_dirty   = true;
    }
    bool owned = pb_owns();
    if (playback_off(&pb) && owned) clock_force_repaint = true;
    pb_titled = false;
}

void display_wake_corrected(void) {
    wake_clock_target = rtc_clock_generation();
    wake_clock_due    = true;
    wake_batt_due     = true;
    wake_painting     = true;
}

static void wake_paint_step(void) {
    if (pass_deferred || !splash_cleared || !po_dash_paints()) return;
    if (gq_pending() || lq_pending() || lcd_blit_busy()) return;   /* the pump finishes what is queued first */
    if (wake_clock_due) {
        wake_clock_due = false;
        draw_clock();
        return;
    }
    if (wake_batt_due || batt_dirty) {
        wake_batt_due = false;
        draw_battery(false);   /* one component; it self-guards on what changed */
    }
}

/* Under another owner (the Fn+D page, the menu, the animation) no dashboard
 * work is expected: the dashboard is WAITING, and the restore at that owner's
 * exit repaints the clock and the battery. So only the bus is waited for. It
 * used to wait for a batt_dirty that a gated painter never cleared, until
 * RC_HOLD_MAX_MS. Under the dashboard a running restore keeps the bus busy,
 * and its DONE settles the wake's flags (restore_done). */
bool display_wake_repainted(void) {
    if (!OWNER_IS(PANEL_DASH)) return !lcd_blit_busy();
    /* A repaint of the band still pending (the readout handing it back: its
     * end, or Fn+M to Music+clock or Off; a format change) holds it, whoever
     * owns the band and whatever the format: the generation can match from a
     * paint the readout has since covered, or from before the sleep, and with
     * the clock Off the band still owes the clear of the readout's digits
     * (codex, the Music plan's verifies, 4). Housekeeping paints it on its
     * next tick; before the splash is cleared nothing paints the band. */
    bool band_owed = clock_force_repaint || clock_relayout;
    bool no_clock  = clock_mode == DISPLAY_CLOCK_OFF || pb_owns();
    bool clock_ok  = !splash_cleared ||
                    (!band_owed && (no_clock || (!wake_clock_due && (int16_t)(clock_gen_painted - wake_clock_target) >= 0)));
    return clock_ok && !wake_batt_due && !batt_dirty && display_bus_idle();
}

/* The menu's pending opening waits for this (C1): the notice is taken by
 * menu_task(). */
static bool wake_released_notice = false;

void display_wake_release(void) {
    bkl_wake_hold  = false;
    wake_painting  = false;
    wake_clock_due = wake_batt_due = false;
    wake_released_notice = true;
}

bool display_wake_held(void) { return bkl_wake_hold; }

bool display_wake_notice_take(void) {
    bool n = wake_released_notice;
    wake_released_notice = false;
    return n;
}

void display_pass_end(void) {
    batt_painted_this_pass = false;
    ts_heavy_this_pass     = false;
    pass_deferred          = false;
    clock_ticked_this_pass = false;
    dbg_composed_this_pass = false;
    dbg_pumped_this_pass   = false;
}

void display_second_edge_task(void) {
    if (wake_painting) wake_paint_step();
    static uint32_t edge_seen = UINT32_MAX;
    uint32_t sec = rtc_get_seconds();
    if (sec != edge_seen) {
        edge_seen = sec;
        display_housekeeping_task();
    }
}

void display_housekeeping_task(void) {
    if (!display_housekeeping_task_user())
        return;
    if (pass_deferred) return;   /* a deep sleep's recovery used the PCF this pass */

    if (OWNER_IS(PANEL_ANIM)) return;   // animation owns the bus
    if (OWNER_IS(PANEL_DEBUG)) { DPROBE(DP_DEBUG_PAGE, draw_debug_page()); return; }   // Fn+D owns the panel
    if (OWNER_IS(PANEL_MENU)) return;   // the menu paints from the pump (menu_pump)
    /* The restore owns the panel too, one step per main-loop pass from
     * display_blit_pump(). A 10 Hz tick landing inside it would paint into a
     * clear band still sweeping down, or run draw_locks(false) and collapse the
     * staged lock repaint back into one 25-30 ms call. It is over in ~40 ms;
     * every owner below self-guards and simply catches up on the next tick.
     *
     * ⚠️ THIS GATE IS SAFE ONLY BECAUSE display_blit_pump() IS CALLED FROM ITS
     * OWN SITE in housekeeping_task_kb() (ak820pro.c), not from here. The pump
     * is the only thing that advances the restore. Fold the pump into this
     * function -- the obvious tidy-up, both are display work -- and this line
     * blocks the one caller that can finish it: the restore never finishes,
     * the dashboard never comes back, and the main loop stays alive so the
     * watchdog does not save you. */
    if (po_restoring()) return;

    if (splash_cleared) {
        /* A queued line is mid-paint: let the pump finish before any owner
         * draws or diffs. The pump completes a worst-case line in ~50 ms at
         * main-loop rate, so this defers at most one 100 ms tick -- where the
         * old synchronous gq_flush() here could block ~52 ms on the matrix-
         * scanning loop (audit BW-1). The 1 Hz clock latch below is only
         * reached when this passes, so a deferred second paints on the next
         * tick rather than being skipped. */
        if (gq_pending() || lq_pending()) return;
        if (gq_retry_clock) { gq_retry_clock = false; clock_force_repaint = true; }

        /* A logo region whose state changed (the OS switch, the slider): one
         * a tick, in this owner's turn, never over another owner's page. */
        if (logo_os_stale) {
            logo_os_stale = false;
            lcd_draw_flash_image(mac_mode ? ASSET_APPLE_ICON_24X24 : ASSET_WINDOWS_ICON_24X24, 0, 0);
        } else if (logo_conn_stale) {
            logo_conn_stale = false;
            draw_conn_row();
        }

        // Connection digit every tick (~10 Hz) so its blink animates; self-guarded.
        LOOP_SITE(LOOP_SITE_CONN, DPROBE(DP_CONN, draw_conn_number(false)));

        // Wireless status overlay: recompute before the slot is drawn so an
        // appearing/releasing overlay repaints on this same tick.
        LOOP_SITE(LOOP_SITE_STATUS, DPROBE(DP_STATUS, conn_status_update()));

        // Host text slot: self-guards, and expires itself on the same tick.
        LOOP_SITE(LOOP_SITE_TEXT, DPROBE(DP_TEXT_SLOT, draw_text_slot(false)));

        // Lock band: self-guards, only redraws when a lock state actually
        // changes. Needs the ~10 Hz tick rather than the 1 Hz clock path so a
        // Caps press shows up immediately.
        LOOP_SITE(LOOP_SITE_LOCKS, DPROBE(DP_LOCKS, draw_locks(false)));

        /* A forced clock-band repaint (owner or format change, or a host's
         * word on the readout) paints on this tick rather than up to a
         * second later at the edge; the per-second pass below then diffs to
         * nothing. */
        if (clock_force_repaint || clock_relayout || pb_repaint) LOOP_SITE(LOOP_SITE_CLOCKF, draw_clock());

        // Clock + battery only need refreshing once per RTC second.
        static uint32_t last_shown_sec = UINT32_MAX;
        uint32_t sec = rtc_get_seconds();
        if (sec != last_shown_sec) {
            last_shown_sec         = sec;
            clock_ticked_this_pass = true;   /* a pump call later in this pass skips (its declaration) */
            /* draw_clock() services the playback timer first, so it runs at
             * the same cadence the band already repaints at -- no extra DMA. */
            LOOP_SITE(LOOP_SITE_CLOCK, DPROBE(DP_CLOCK, draw_clock()));
            LOOP_SITE(LOOP_SITE_BATT,  DPROBE(DP_BATT, draw_battery(false))); // self-guards, only draws on change
        } else if (batt_dirty || batt_bulb_stale()) {
            /* The rest of a battery repaint, one component per tick; or a new
             * mode's bulb (batt_bulb_stale). */
            LOOP_SITE(LOOP_SITE_BATT, DPROBE(DP_BATT, draw_battery(false)));
        }
    }
}

/* The logo painters set the state at once and leave the paint to the
 * dashboard's housekeeping, or to the restore's RESIDUAL. Painting at once
 * drew over the Fn+D page (and would over the menu). */
void display_draw_mac_logo(void) {
    mac_mode      = true;
    logo_os_stale = true;
}

void display_draw_windows_logo(void) {
    mac_mode      = false;
    logo_os_stale = true;
}

void display_draw_usb_logo(void) {
    connection_mode = CONN_MODE_WIRED;
    logo_conn_stale = true;
}

void display_draw_bluetooth_logo(void) {
    connection_mode = CONN_MODE_BLUETOOTH;
    logo_conn_stale = true;
}

void display_draw_2_4_g_logo(void) {
    connection_mode = CONN_MODE_2_4G;
    logo_conn_stale = true;
}

/* --- The panel's owner (C1) --------------------------------------------------- */

/* RESIDUAL's DONE: the sticky check from fresh reads, then the wake's flags.
 * The restore painted the battery, so wake_batt_due is settled; the clock is
 * settled only if the painted generation reached the wake's target (a later
 * correction is wake_paint_step()'s, once the dashboard paints again). */
static void restore_done(void) {
    if (gq_pending() || lq_pending() || lcd_blit_busy() || lcd_blit_lost_pending() || batt_dirty ||
        logo_os_stale || logo_conn_stale || po_damaged())
        po_note_fail(PO_FAIL_EARLY_DONE);
    wake_batt_due = false;
    if ((int16_t)(clock_gen_painted - wake_clock_target) >= 0) wake_clock_due = false;
}

/* What an event decided, done in C1's order. */
static void po_apply(uint16_t a) {
    if (a & PO_ACT_REFUSED) return;
    bool dropped = false;
    if (a & PO_ACT_QUIESCE_DROP) {
        /* The owner changes: the bus quiesced (bounded), and a loss latched by
         * then dropped. Every new owner starts with a full clear, so nothing of
         * the old owner's survives to repair. Leaving the dashboard, its queued
         * glyphs are dropped too: nothing drains them under another owner, and
         * left there they'd hold display_bus_idle() false, and with it the
         * wake's release and rtc.c's admission. The restore at the owner's
         * exit repaints from a clear and fresh shadows. */
        if (lcd_blit_busy()) lcd_blit_wait();
        dropped = lcd_blit_lost_take();
        if (!OWNER_IS(PANEL_DASH)) display_queue_discard();
    }
    if (a & PO_ACT_RESET_BUFFERS) {
        for (uint8_t r = 0; r < DBG_ROWS; r++) {
            memset(dbg_text[r], ' ', DBG_COLS);  dbg_text[r][DBG_COLS]  = '\0';
            memset(dbg_shown[r], ' ', DBG_COLS); dbg_shown[r][DBG_COLS] = '\0';
        }
        dbg_dirty = 0;
    }
    if (a & PO_ACT_OVERLAYS_OFF) {
#ifdef PARAM_OVERLAY
        if (param_status_on) { param_status_on = false; text_dirty = true; }
#endif
        param_overlay_cancel();
    }
    if (a & PO_ACT_REPEAT_CANCEL) param_repeat_cancel();
    if (a & PO_ACT_DEBUG_ENTER) debug_page_reset();
    if (a & PO_ACT_OVERLAYS_REPRIME) param_status_reprime();
    /* The menu's side: the input cleared, its screen opened, an injected loss
     * that was dropped ended (menu_ops.c). */
    menu_ops_apply(a, dropped, timer_read32());
    /* C7: published after the setup, read by the PWM ISR. */
    menu_visibility = po_visible();
}

uint16_t display_po_event(po_event_t ev) {
    uint16_t a = po_event(ev, bkl_wake_hold, timer_read32());
    po_apply(a);
    return a;
}

bool display_anim_begin(void) {
    uint16_t a = po_event(PO_EV_ANIM_START, bkl_wake_hold, timer_read32());
    if (a & PO_ACT_REFUSED) return false;
    po_apply(a);
    return true;
}

void display_anim_end(void) {
    (void)display_po_event(PO_EV_ANIM_STOP);
}

bool display_panel_lit_for_owner(void) { return po_panel_lit_for_owner(); }

/* The reserve's (power.c): whatever holds the panel lit let go, as its own
 * close would -- the menu's session (its Diagnostics page with it) by the
 * close its 60 s idle sends, which rolls back an open edit, or the
 * standalone Fn+D page by its tap. True if something closed. */
bool display_owner_close(void) {
    uint16_t a;
    if (po_session() != SESSION_NONE)  a = display_po_event(PO_EV_CLOSE);
    else if (OWNER_IS(PANEL_DEBUG))    a = display_po_event(PO_EV_DBG_PAGE);
    else                               return false;
    return !(a & PO_ACT_REFUSED);
}
bool display_anim_admissible(void) { return po_anim_admissible(); }

#ifdef AK820_DEV_HOOKS
/* Op 27 sub 5's view of the dashboard's outstanding work. */
bool display_batt_dirty(void) { return batt_dirty != 0 || batt_bulb_stale(); }
bool display_logo_stale(void) { return logo_os_stale || logo_conn_stale; }
/* Op 27 sub 9 (plans/CONFIG-MENU-S0-BOARD-TESTS.md, A3): the dashboard's
 * queues made non-empty, then handed to the Fn+D page in the same call, so the
 * drop at the boundary is seen with work in both queues. Its glyphs would
 * never paint: the handoff discards them, and the Fn+D page owns the panel.
 * out4: gq and lq before, then after. False unless the dashboard is DONE. */
bool display_probe_handoff(uint8_t *out4) {
    if (!OWNER_IS(PANEL_DASH) || po_session() != SESSION_NONE || po_phase() != RESTORE_DONE ||
        !splash_cleared || gq_pending() || lq_pending())
        return false;
    for (uint8_t i = 0; i < 3; i++) gq_push(FONT_SMALL, (uint16_t)(i * FONT_SMALL_ADV), 0, ' ');
    lq_push_label(0, "X");
    out4[0] = (uint8_t)(gq_n - gq_i);
    out4[1] = (uint8_t)(lq_n - lq_i);
    (void)display_po_event(PO_EV_DBG_PAGE);
    out4[2] = (uint8_t)(gq_n - gq_i);
    out4[3] = (uint8_t)(lq_n - lq_i);
    return true;
}

uint8_t display_queue_depths(void) {
    uint8_t g = (uint8_t)(gq_n - gq_i), l = (uint8_t)(lq_n - lq_i);
    if (g > 15) g = 15;
    if (l > 15) l = 15;
    return (uint8_t)(g | (l << 4));
}
#endif
bool display_menu_sleep_blocked(void) { return po_sleep_blocked(); }
