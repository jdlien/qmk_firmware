// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
/* The power caps: the idle ladder and its modes, and the low-battery lights
 * cut. See power.h; the design is plans/PHASE2-BUILD-PLAN.md, section 4, and
 * the timings and Power saver's typing ceiling are
 * plans/POWER-MODES-REVISION-PLAN.md's.
 *
 * Why: nothing ever turned anything off. The RGB matrix and the LCD backlight
 * ran at the user's settings for as long as the board had power, touched or
 * not, and the MCU never slept (config.h, CORTEX_ENABLE_WFI_IDLE) until the
 * deep sleep below. Measured
 * at JD's settings (R1, 10-15): the RGB is 189 of the board's 306 mW, and the
 * keyboard sits idle ~88% of the time.
 *
 * Every stage is a CAP below the user's settings, never a change to them: the
 * dim, and Power saver while typing, through a ceiling on the lighting's own
 * value (rgb_matrix_hsv_to_rgb, below), the off stages through the driver's
 * power scale (sn32f2xx_set_power_scale), the screen through a backlight
 * ceiling (display_set_backlight_cap). So nothing reaches the EEPROM, VIA's
 * view of the lighting is unchanged, and the parameter overlay -- which polls
 * the rgb_matrix config -- does not fire. It is also why the low-battery cut
 * lives here: as a cap, the user's own RGB toggle cannot turn the lights back
 * on underneath it, which rgb_matrix_disable_noeeprom() allowed.
 *
 * Battery only (battery_on_battery): with the cable in, every mode is Always
 * on. The wake is the keypress itself (or the knob), which also types as
 * normal; the lights follow within one 10 Hz tick.
 *
 * The ladder's last stage is the deep sleep (power_sleep_wanted; sleep.c does
 * it, with its own wake path: the row ISR that scans keys stops asleep). */
#include <stdio.h>
#include "quantum.h"
#include "power.h"
#include "battery.h"
#include "kb_eeconfig.h"
#include "graphics/display.h"
#include "rgb/rowisr.h"

#define NEVER UINT32_MAX

/* Each mode's idle times, ms: the RGB to the dim cap, the RGB off with the
 * screen capped at SCREEN_DIM_LEVEL, the screen's backlight off, and the deep
 * sleep (sleep.c; plans/DEEP-SLEEP-BUILD-PLAN.md, section 1); then the
 * lighting's value ceiling while typing (ACTIVE).
 *
 * Round times and two steps at most (plans/POWER-MODES-REVISION-PLAN.md):
 * the RGB goes off with the screen, so stage_for() returns SCREEN_OFF before
 * LIGHTS_OFF and no mode reaches LIGHTS_OFF. It stays for the bench to force:
 * the stage numbers are on the wire. The screen goes off when the board
 * sleeps: its dim level needs the 20 kHz tick, which a sleep stops. */
typedef struct {
    uint32_t dim_ms, lights_off_ms, screen_off_ms, sleep_ms;
    uint8_t  active_val;
} ladder_t;

/* Power saver's ceiling while typing, as a value, which the flush caps on every
 * effect: 75% on the slider, 18.6% of full light, the light the original 128 gave
 * on QMK's CIE table, so about half as bright to the eye. Measured on white, it
 * leaves the LEDs a quarter of what they draw at full, 11.6 mA against 45.5. A
 * ceiling, not a halving, so a board already this dim keeps its setting. */
#define SAVER_VAL 191u

static const ladder_t ladders[POWER_MODE_COUNT] = {
    [POWER_MODE_FULL]   = {NEVER, NEVER, NEVER, NEVER, 255u},
    [POWER_MODE_NORMAL] = {600000u, 1200000u, 1200000u, 1200000u, 255u},   /* dim 10 min; dark and asleep at 20 */
    [POWER_MODE_SAVER]  = {60000u, 180000u, 180000u, 180000u, SAVER_VAL}, /* dim 1 min; dark and asleep at 3 */
    [POWER_MODE_MINIMAL] = {0u, 0u, 0u, 60000u, 255u},                    /* dark at once, even typing; asleep
                                                                           * after a 1 min pause */
};

/* Minimal mode's dark screen lights, at the user's level, for this long after
 * a message appears in the band, and while Fn+D's pages are open: otherwise a
 * key like Fn+B would seem to do nothing. */
#define MESSAGE_WAKE_MS 4000u

/* The dim: the lighting's value capped here, so 100% becomes 40%, 1.8% of full
 * light, and a colour keeps its hue. Chosen by eye, a little dim on purpose: lit in
 * a dark room, hard to see in bright office light. Measured on white, the LEDs draw
 * 4.5 mA there, against 45.5 at full. */
#define DIM_VAL            102u
#define SCREEN_DIM_LEVEL   37u   /* of the 0..100 backlight levels (P2b: 4.09 ticks, the old 4 of 23 never dimmer); a ceiling */
#define BACKLIGHT_NO_CAP 0xFFu
/* Below this level on battery, the lighting follows Power Saver's stages
 * whatever the mode (BATTERY-GAUGE-PLAN.md, "Low battery"). Lighting only:
 * the radio is never the gauge's to touch. Its notice is given once a
 * discharge and re-arms on a real charging session, as the battery warning
 * does (codex). */
#define LOW_CAP_PM        150u
/* A mode left unset (a flash erased the EEPROM) is announced this long after
 * boot, when the panel is up, or once the band is free (a boot alert holds it
 * 60 s, and behind it the announcement would expire unseen). */
#define ANNOUNCE_AFTER_MS 3000u
/* The reserve's last stage (plans/BACKLOG.md, "A day of typing after the LED
 * cut"). The RGB cut (3400 mV) leaves the board as it was but for the lights;
 * after RESERVE_AFTER_CUT_MS of use past it (awake time: asleep, the board
 * draws ~4.5 mA and the count stands still), or sooner by voltage (battery.c:
 * the estimate under RESERVE_MV, the bottom of `5C`'s accurate range, or the
 * zero rule; either cuts the lights too if they are not yet), the board is
 * dark at once whatever the mode, typing included, sleeps RESERVE_SLEEP_MS
 * after the last input --
 * Always on too, whose purpose is moot with the pack this low -- and says
 * RESERVE_MSG as an alert at entry and at every wake someone caused, the
 * screen lit for it MESSAGE_WAKE_MS as Lights out lights a message. Without
 * the message an owner sees a dark board and flips the slider. Keys type as
 * ever; the BT keep-alive runs as ever (~0.1 mA). Measured on the 11-05
 * drain (plans/current-status.md): the pack, by the logger, crossed ~3.16 V
 * 2 h 09 min of use after the cut (the module's estimate reached 7 counts at
 * about the same time), and 97 mAh were left past that, ~4 h 48 min at JD's
 * use in Power saver before the pack's protector opened at 2.32 V.
 *
 * Latched as the cut is: it lifts only after battery.c's EXT_RESTORE_TICKS
 * of external power. RAM only, so a reboot on battery (a slider flip) starts
 * without it and finds the floor again from the first three zero reports. */
#define RESERVE_SLEEP_MS 30000u        /* the bench's floor too (power_set_bench_sleep_ms): physical
                                        * holds and short release deadlines finish before a sleep */
#define RESERVE_AFTER_CUT_MS (1u * 3600u * 1000u)   /* awake time past the cut; RAM only, as the cut. On
                                                    * 11-23 1 h of use past it left 154 of the reserve's
                                                    * 199 mAh, 2 h 104 */
#define CUT_STEP_MAX_MS  1000u         /* one pass's share at most: a safeguard (the SN32's system
                                        * counter stops in deep sleep, so a sleep adds nothing) */
/* After the reserve's alert is posted, no sleep for this long: the post paints
 * a pass or more later, and the screen lights MESSAGE_WAKE_MS from the paint,
 * so a board already idle past RESERVE_SLEEP_MS (the hour expiring between
 * keys) would otherwise sleep before it lit (Astra, 11-23). */
#define RESERVE_SHOW_MS  (MESSAGE_WAKE_MS + 1500u)
#define RESERVE_MSG      "Charge now"  /* the band holds 12 characters (display.c, CONN_STATUS_MAX) */

static power_stage_t stage      = POWER_STAGE_ACTIVE;
static power_mode_t  mode       = POWER_MODE_DEFAULT;
static bool          lights_cut = false;
static bool          low_now    = false;   /* below LOW_CAP_PM on battery, this tick */
static bool          low_noted  = false;   /* the low cap's notice given (or owed) */
static bool          low_owed   = false;   /* ... and waiting for a lit screen */
static uint16_t      low_sessions = 0;     /* battery_session_count() when it was noted */
static bool          announce   = false;
static bool          wake_owed  = false;   /* a long sleep's "6h use left", for a free band */
static bool          reserve      = false; /* the reserve's last stage, latched */
static bool          reserve_owed = false; /* ... and its message owed (entry, or a wake) */
static bool          reserve_alert_up = false;   /* "Charge now" posted, not yet taken down */
static uint32_t      reserve_posted_at = 0;      /* ... when */
static uint32_t      cut_awake_ms = 0;     /* awake time on battery past the cut */
static uint32_t      cut_last     = 0;     /* ... its last pass's timer */
static bool          cut_counting = false;
static uint8_t       want_val   = 255;     /* the ceiling ACTIVE takes: the mode's, Saver's when low */
static uint8_t       val_cap    = 255;     /* the ceiling applied, the stage's */
#ifdef AK820_DEV_HOOKS
static uint8_t  forced      = 0xFF;   /* HC_DEVHOOK op 14: a stage held, 0xFF none */
static uint32_t bench_sleep = 0;      /* HC_DEVHOOK: a short sleep time for the bench, 0 none */
#endif

/* The overlay holds 12 characters (display.c, CONN_STATUS_MAX). The names
 * the user sees (plans/POWER-MODE-ICONS-PLAN.md); the enum keeps its own. */
static const char *const mode_names[POWER_MODE_COUNT] = {
    [POWER_MODE_FULL]   = "Always on",
    [POWER_MODE_NORMAL] = "Balanced",
    [POWER_MODE_SAVER]  = "Power saver",
    [POWER_MODE_MINIMAL] = "Lights out",
};

static uint8_t applied_scale = 255;
static bool    shown_lit     = false;   /* Minimal's backlight lifted for a message */

static void apply(void) {
    uint8_t scale = 255, cap = BACKLIGHT_NO_CAP, vcap = 255;
    switch (stage) {
        case POWER_STAGE_ACTIVE:
            vcap = want_val;
            break;
        case POWER_STAGE_DIM:
            vcap = DIM_VAL;
            break;
        case POWER_STAGE_LIGHTS_OFF:
            scale = 0;
            cap   = SCREEN_DIM_LEVEL;
            break;
        case POWER_STAGE_SCREEN_OFF:
            scale = 0;
            cap   = shown_lit ? BACKLIGHT_NO_CAP : 0;
            break;
    }
    if (lights_cut) scale = 0;
    /* A wide mode's cap is the flush's alone (rowisr.c), so a cap change repaints
     * nothing there: Rainfall, the Heatmap and Drift keep their state across a
     * dim, and the key that ends a dim keeps its heat. */
    bool repaint = (scale != applied_scale) || (vcap != val_cap && !power_wide_mode());
    val_cap       = vcap;
    applied_scale = scale;
    sn32f2xx_set_power_scale(scale);
    display_set_backlight_cap(cap);
    /* Every LED through the new caps at once: the driver's scale applies only
     * as an LED is set, and off the wide path the value cap only as a colour is
     * converted, and an effect that rewrites a few LEDs a frame (Jellybean) would
     * leave the rest as they were (codex). Re-running the effect's init pass
     * makes it paint them all (rgb_matrix_reinit_effect, a local core hook:
     * rgb_matrix_mode_noeeprom on the same mode does not set init). No
     * config change, so no EEPROM write and no parameter overlay; an effect's
     * own state restarts (Typing Heatmap's history), at each stage change. */
    /* Even while disabled: a quick disable, cap change and enable could
     * otherwise find the effect's trackers unchanged and skip the init (codex,
     * verify). Harmless while disabled: it renders nothing. */
    if (repaint) rgb_matrix_reinit_effect();
}

/* QMK's weak hook for the colour an effect converts
 * (quantum/rgb_matrix/rgb_matrix.c). Every effect this board enables goes
 * through it, directly or through effect_runner_i, but DRIFT, which builds a
 * palette with hsv_to_rgb and writes the bytes itself (rgb_matrix_kb.inc). */
/* D9 revised (11-04): the effect renders chroma, the colour at full global
 * value, and the driver applies the value once, at the flush, at 12 bits
 * (rowisr.c, the config's under the ladder's cap): the byte no longer loses
 * the dim end's hue (a purple theme turned blue under 8%), and one percentage
 * means one light on every effect. Every enabled effect takes this path; the
 * raw bytes of the dev pattern are the only thing left on the byte path. */
bool power_wide_mode(void) {
    uint8_t m = rgb_matrix_get_mode();
    (void)m;
    return false
#ifdef ENABLE_RGB_MATRIX_SOLID_COLOR
           || m == RGB_MATRIX_SOLID_COLOR
#endif
#ifdef ENABLE_RGB_MATRIX_ALPHAS_MODS
           || m == RGB_MATRIX_ALPHAS_MODS
#endif
#ifdef ENABLE_RGB_MATRIX_CYCLE_ALL
           || m == RGB_MATRIX_CYCLE_ALL
#endif
#ifdef ENABLE_RGB_MATRIX_CYCLE_LEFT_RIGHT
           || m == RGB_MATRIX_CYCLE_LEFT_RIGHT
#endif
#ifdef ENABLE_RGB_MATRIX_CYCLE_UP_DOWN
           || m == RGB_MATRIX_CYCLE_UP_DOWN
#endif
#ifdef ENABLE_RGB_MATRIX_JELLYBEAN_RAINDROPS
           || m == RGB_MATRIX_JELLYBEAN_RAINDROPS
#endif
#ifdef ENABLE_RGB_MATRIX_TYPING_HEATMAP
           || m == RGB_MATRIX_TYPING_HEATMAP
#endif
#ifdef RGB_MATRIX_CUSTOM_KB
           || m == RGB_MATRIX_CUSTOM_RAIN
           || m == RGB_MATRIX_CUSTOM_RAINFALL
           || m == RGB_MATRIX_CUSTOM_DRIFT
#endif
        ;
}
/* An effect whose brightness varies per LED hands the wrap that local value,
 * 255 at its brightest and with the global value left out (config.h's
 * RGB_MATRIX_TYPING_HEATMAP_VAL, RAIN and RAINFALL). A uniform effect hands it the
 * config's value, which the flush applies, so the chroma is at full value. */
static bool power_local_value_mode(void) {
    uint8_t m = rgb_matrix_get_mode();
    (void)m;
    return false
#ifdef ENABLE_RGB_MATRIX_TYPING_HEATMAP
           || m == RGB_MATRIX_TYPING_HEATMAP
#endif
#ifdef RGB_MATRIX_CUSTOM_KB
           || m == RGB_MATRIX_CUSTOM_RAIN
           || m == RGB_MATRIX_CUSTOM_RAINFALL
#endif
        ;
}
rgb_t rgb_matrix_hsv_to_rgb(hsv_t hsv) {
    if (power_wide_mode()) {
        if (!power_local_value_mode()) hsv.v = 255;   /* the chroma; the value and the cap are the flush's */
    } else if (hsv.v > val_cap) {
        hsv.v = val_cap;
    }
    return hsv_to_rgb(hsv);
}

uint8_t power_val_cap(void) {
    return val_cap;
}

void power_set_lights_cut(bool cut) {
    if (cut == lights_cut) return;
    lights_cut = cut;
    if (!cut) cut_awake_ms = 0;   /* external power lifted it: a new discharge counts afresh */
    apply();
}

bool power_rgb_dark(void) {
    return applied_scale == 0;
}

bool power_lights_cut(void) {
    return lights_cut;
}

/* battery.c's (the zero rule, RESERVE_MV) and power_task's (the time past
 * the cut); cleared where the cut lifts. The stage itself is power_task's, on
 * battery only. */
void power_set_reserve(bool on) {
    if (on == reserve) return;
    reserve      = on;
    reserve_owed = on;
}

bool power_reserve(void) {
    return reserve;
}

/* sleep.c's, at a wake someone caused (a key or the knob), or at the first
 * input after one nobody did (a keep-alive's, the backstop's). */
void power_woke(void) {
    if (reserve) reserve_owed = true;
}

void power_init(void) {
    uint8_t m;
    if (kb_eeconfig_get_power_mode(&m) && m < POWER_MODE_COUNT) {
        mode = (power_mode_t)m;
    } else {
        mode     = POWER_MODE_DEFAULT;
        announce = true;   /* "says so": a flash reset it */
    }
}

/* The stage the idle time asks for under ladder `l`. */
static power_stage_t stage_for(const ladder_t *l, uint32_t idle) {
    if (idle >= l->screen_off_ms) return POWER_STAGE_SCREEN_OFF;
    if (idle >= l->lights_off_ms) return POWER_STAGE_LIGHTS_OFF;
    if (idle >= l->dim_ms) return POWER_STAGE_DIM;
    return POWER_STAGE_ACTIVE;
}

void power_task(void) {
    if (announce && timer_read32() >= ANNOUNCE_AFTER_MS && !display_band_busy()) {
        announce = false;
        kb_eeconfig_set_power_mode((uint8_t)mode);
        display_set_param_status(mode_names[mode]);
    }
    /* The reserve's last stage by time: RESERVE_AFTER_CUT_MS of use past the
     * cut. Counted by the pass, each step at most CUT_STEP_MAX_MS (the
     * system counter stops in a deep sleep; the cap is the safeguard). */
    if (battery_on_battery() && lights_cut && !reserve) {
        uint32_t now = timer_read32();
        if (cut_counting) {
            uint32_t dt = now - cut_last;
            cut_awake_ms += dt > CUT_STEP_MAX_MS ? CUT_STEP_MAX_MS : dt;
        }
        cut_counting = true;
        cut_last     = now;
        if (cut_awake_ms >= RESERVE_AFTER_CUT_MS) power_set_reserve(true);
    } else {
        cut_counting = false;
    }
    power_stage_t want  = POWER_STAGE_ACTIVE;
    uint8_t       wval  = 255;
    bool          low   = false;
    bool          resv  = false;
    uint16_t      level = battery_level_permille();
    if (battery_on_battery()) {
        uint32_t idle = last_input_activity_elapsed();
        low           = level <= LOW_CAP_PM;   /* LEVEL_UNKNOWN (0xFFFF) is not low */
        want          = stage_for(&ladders[mode], idle);
        wval          = ladders[mode].active_val;
        if (low) {
            power_stage_t saver = stage_for(&ladders[POWER_MODE_SAVER], idle);
            if (saver > want) want = saver;
            if (wval > SAVER_VAL) wval = SAVER_VAL;
        }
        resv = reserve;
        if (resv) want = POWER_STAGE_SCREEN_OFF;   /* dark at once, typing too, as Lights out */
    }
    low_now = low;
    /* The reserve's message: at once, as an alert (it is the one that matters
     * now, and an alert does not wait for a free band), and only on battery:
     * one owed through the 5 s before external power lifts the latch is
     * dropped with it (power_set_reserve). */
    /* The menu and Fn+D's page hold the screen lit, and a lit screen blocks
     * the sleep (sleep.c, DSB_LIT); Fn+D's has no timeout, the menu's is 60 s
     * or more, and a return from Fn+D's page to the menu counts as input
     * there. In the reserve whichever it is closes at the sleep time, and
     * "Charge now" is said again, in this pass, on the dashboard it returns
     * to: its first post may have expired behind them, and the post's sleep
     * hold must start before the next pass's sleep (Astra, 11-23, 11-24). */
    if (resv && display_panel_lit_for_owner() && last_input_activity_elapsed() >= RESERVE_SLEEP_MS) {
        if (display_owner_close()) reserve_owed = true;
    }
    if (resv && reserve_owed) {
        reserve_owed      = false;
        reserve_alert_up  = true;
        reserve_posted_at = timer_read32();
        display_set_alert(RESERVE_MSG);
    }
    /* On the cable (or lifted) the alert comes down at once, not at its 60 s:
     * "Charge now" on a charging board, or posted by a key wake that met the
     * charger's edge, is wrong (Astra, 11-23). */
    if (reserve_alert_up && !resv) {
        reserve_alert_up = false;
        display_clear_alert(RESERVE_MSG);
    }
    /* The low cap's notice: once a discharge, and only where it can be read --
     * with the screen dark it waits for it to light, and it lapses if the cap
     * does (USB). A real charge re-arms it. Never in Minimal, which has
     * nothing left to cap; one owed from another mode waits there, and is
     * given after the next mode's own overlay. */
    if (low_noted && battery_session_count() != low_sessions) low_noted = false;
    if (low && !low_noted && mode != POWER_MODE_MINIMAL) {
        low_noted    = true;
        low_owed     = true;
        low_sessions = battery_session_count();
    }
    if (!low) low_owed = false;
#ifdef AK820_DEV_HOOKS
    if (forced != 0xFF) {
        want = (power_stage_t)forced;
        /* A held stage ignores the supply, and so does its ceiling, so the
         * bench can measure Saver's on USB. */
        if (!battery_on_battery()) wval = ladders[mode].active_val;
    }
#endif
    bool lit = (mode == POWER_MODE_MINIMAL || resv) &&
               (display_message_recent(MESSAGE_WAKE_MS) || display_panel_lit_for_owner());
    /* The ceiling moves without a stage change too (Fn+B into or out of Saver,
     * the cable, the low cap), and apply() repaints only when what it applies
     * changes: under the dim, a new want_val changes nothing. */
    if (want != stage || lit != shown_lit || wval != want_val) {
        stage     = want;
        shown_lit = lit;
        want_val  = wval;
        apply();
    }
    /* A wake after a long sleep: time left in hours of use, once it matters
     * (plans/DEEP-SLEEP-BUILD-PLAN.md, section 7): under 10 h, on battery,
     * the average mature, the level known and not cut. Through the owed
     * gate below: a free band, and a lit screen -- except in Minimal, whose
     * screen is dark until a message paints (codex, deep-sleep verify V7).
     * Rounded down. */
    if (wake_owed) {
        uint16_t left    = battery_time_left_min();
        bool     matters = battery_on_battery() && !lights_cut && left < 600u && battery_avg_minutes() >= 60u &&
                       level != 0xFFFFu;
        if (!matters) {
            wake_owed = false;
        } else if (!display_band_busy() && (mode == POWER_MODE_MINIMAL || display_backlight_effective() > 0)) {
            char t[16];
            if (left < 60u) snprintf(t, sizeof(t), "<1h use left");
            else            snprintf(t, sizeof(t), "%uh use left", (unsigned)(left / 60u));
            display_set_param_status(t);
            wake_owed = false;
        }
    }
    /* Only into a free band: over the mode Fn+B just picked it would replace
     * that before it could be read, and behind an alert it would expire
     * unseen and be lost. */
    if (low_owed && mode != POWER_MODE_MINIMAL && display_backlight_effective() > 0 &&
        !display_band_busy()) {
        low_owed = false;
        display_set_param_status("Saving power");
    }
}

power_stage_t power_stage(void) {
    return stage;
}

void power_wake_notice(void) {
    wake_owed = true;
}

/* The ladder's last stage: asleep once the idle time passes the mode's sleep
 * time. Battery only, never in Full (at low battery too: there the low cap
 * stays a lighting cap, plan section 1), never under a stage the bench holds.
 * Low battery shortens Normal's sleep to Saver's. The reserve's last stage
 * sleeps at RESERVE_SLEEP_MS in every mode, Full too. sleep.c sleeps at the
 * first pass where its preconditions hold, so this only says it is wanted. */
bool power_sleep_wanted(void) {
    if (!battery_on_battery()) return false;
    uint32_t t;
    if (reserve) {
        if (reserve_alert_up && timer_elapsed32(reserve_posted_at) < RESERVE_SHOW_MS) return false;
        t = RESERVE_SLEEP_MS;
    } else {
        if (mode == POWER_MODE_FULL) return false;
        t = ladders[mode].sleep_ms;
        if (low_now && ladders[POWER_MODE_SAVER].sleep_ms < t) t = ladders[POWER_MODE_SAVER].sleep_ms;
    }
#ifdef AK820_DEV_HOOKS
    if (forced != 0xFF) return false;
    if (bench_sleep) t = bench_sleep;
#endif
    return last_input_activity_elapsed() >= t;
}

power_mode_t power_mode(void) {
    return mode;
}

/* The battery row's bulb: Saver's while the low cap holds a lighter mode's
 * lights to Saver's stages (power_task), so the icon says what the board is
 * doing. Minimal is darker than those stages and keeps its own. low_now is
 * only ever set on battery. In the reserve's last stage, Minimal's: every
 * mode is dark there. */
power_mode_t power_lights_mode(void) {
    if (reserve && battery_on_battery()) return POWER_MODE_MINIMAL;
    return (low_now && mode < POWER_MODE_SAVER) ? POWER_MODE_SAVER : mode;
}

void power_cycle_mode(void) {
    mode     = (power_mode_t)((mode + 1u) % POWER_MODE_COUNT);
    announce = false;
    kb_eeconfig_set_power_mode((uint8_t)mode);
    display_set_param_status(mode_names[mode]);
}

/* A mode without the key or the overlay: the configuration menu's Power
 * (P1a; plans/CONFIG-MENU-BUILD-PLAN.md, "The settings": promoted from the
 * bench's dev hooks, declaration and body only) and HC_DEVHOOK op 14. */
const char *power_mode_name(uint8_t m) { return m < POWER_MODE_COUNT ? mode_names[m] : "Power"; }

void power_set_mode(power_mode_t m) {
    if (m >= POWER_MODE_COUNT) return;
    mode     = m;
    announce = false;
    kb_eeconfig_set_power_mode((uint8_t)mode);
}

#ifdef AK820_DEV_HOOKS
void power_force_stage(uint8_t s) {
    forced = (s <= POWER_STAGE_SCREEN_OFF) ? s : 0xFF;
}

uint8_t power_forced_stage(void) {
    return forced;
}

void power_set_bench_sleep_ms(uint32_t ms) {
    /* Never under 30 s: physical holds and short release deadlines must still
     * finish before a sleep, as at the real times (codex, deep-sleep review). */
    bench_sleep = ms == 0 ? 0 : (ms < 30000u ? 30000u : ms);
}
#endif
