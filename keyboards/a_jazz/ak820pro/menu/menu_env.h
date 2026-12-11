// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What menu_ops.c needs from the rest of the firmware, beyond the panel
// (menu_backend.h). menu_glue.c implements these on display.c and lcd_bus.c;
// the host tests implement them on their fake.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "panel_owner.h"

uint16_t env_po_event(po_event_t ev);   /* the event, with every action applied (display_po_event) */
void     env_lost_inject(void);         /* op 27 sub 8 */
bool     env_wake_notice_take(void);
bool     env_wake_held(void);
bool     env_batt_dirty(void);          /* op 27 sub 5's view of the dashboard */
bool     env_logo_stale(void);
uint8_t  env_queue_depths(void);
bool     env_probe_handoff(uint8_t *out4);   /* op 27 sub 9: false unless the dashboard is DONE */

/* P1a's settings and facts (plans/CONFIG-MENU-P1-DESIGN.md). */
uint8_t  env_power_mode(void);          /* 0 Always on, 1 Balanced, 2 Power saver, 3 Lights out */
void     env_power_set(uint8_t m);      /* power_set_mode() */
uint8_t  env_clock_mode(void);          /* enum display_clock_mode: 0 24H, 1 12H, 2 OFF, 3 DATE, 4 24H_HM, 5 12H_HM */
void     env_clock_set(uint8_t m);      /* display_set_clock_mode() + kb_eeconfig_set_clock_mode() */
uint8_t  env_music_mode(void);          /* 12-07, the Music setting: 0 Elapsed, 1 Remaining, 2 Music+clock, 3 Off (PLAYBACK_MUSIC_*) */
void     env_music_set(uint8_t m);      /* display_set_music_mode() + kb_eeconfig_set_music_mode(), as Fn+M */
void     env_health_reset(void);        /* health_reset() + display_debug_refresh() */
/* The Clock's examples (10-25): the RTC's time now (rtc_get_time()); false
 * while it isn't set. */
typedef struct { uint8_t hours, minutes, seconds, day, month; uint16_t year; } env_time_t;
bool     env_clock_now(env_time_t *t);
uint16_t env_rtc_tick(void);            /* rtc_get_seconds(), low 16 bits: it moves with the time's second */
uint8_t  env_batt_view(void);           /* P4: the dashboard's battery readout, BATT_VIEW_* (1-4) */
/* P4: what the readout is made of: the level (0xFF unknown), on battery, the
 * time left (minutes of use; 0xFFFF none), the average's minutes on battery
 * since boot (the hours wait for 60). */
typedef struct { uint8_t pct; bool on_battery; uint16_t left_min, avg_minutes; } env_batt_t;
void     env_batt_facts(env_batt_t *b);
void     env_batt_view_set(uint8_t v);  /* kb_eeconfig_set_batt_view(): draw_battery() reads it there */
/* 10-28, the Font setting (plans/MENU-8X16-PLAN.md B5): the menu's face, in
 * the readout's byte, each setter keeping the other's field; and the song
 * text told to draw again in the face now set (display_text_refont()). */
#define  ENV_FONT_LARGE   0u            /* Terminus Bold 8x16, the default */
#define  ENV_FONT_SMALL   1u            /* Cozette 6x14 */
#define  ENV_FONT_REGULAR 2u            /* Terminus regular 8x16 (10-28): Large's layout, its glyphs */
uint8_t  env_font(void);                /* kb_eeconfig_get_font() */
void     env_font_set(uint8_t f);       /* kb_eeconfig_set_font(): saved, nothing redrawn */
void     env_text_refont(void);         /* display_text_refont() */
/* 12-10, the screen's orientation (plans/SETTINGS-WINDOW-PLAN.md), in the
 * readout's byte beside the face: the stored setting (0 the build's default,
 * 1 Standard, 2 Flipped), whether the panel is flipped now, and the change,
 * saved and applied (the panel's owner repaints). */
#define  ENV_ORIENT_DEFAULT  0u
#define  ENV_ORIENT_STANDARD 1u
#define  ENV_ORIENT_FLIPPED  2u
uint8_t  env_orient(void);
bool     env_flipped(void);
void     env_orient_set(uint8_t o);
/* 12-10, a change of HC_PROFILES sub 9's (PSET_*) taken: named in the status
 * band as its Fn key names it (the clock, Music, the screen's level, the power
 * mode); the lighting's name themselves (the status poll). */
void     env_set_shown(uint8_t field, uint8_t v);
/* 12-10, a profile's write of sub 11's (PWR_*) done: named in the status band
 * (a save's or a rename's profile, "Deleted", "Defaults"). */
void     env_prof_done(uint8_t op, uint8_t slot, uint8_t st);

/* P1b's primitives (menu_edit.c's): each one QMK or board call in
 * menu_glue.c; the host's fakes copy their semantics. QMK's mode and HSV
 * setters return early while the lights are off (rgb_matrix.c:606, 658);
 * speed's, flags' and enable's don't. `save`: the saving setter, which flags
 * the config dirty; otherwise the _noeeprom one, which leaves the flag as it
 * was. */
typedef struct { uint8_t mode, h, s, v, speed, enable, flags; } env_rgb_t;
void     env_rgb_get(env_rgb_t *c);
void     env_rgb_mode(uint8_t mode, bool save);
void     env_rgb_hsv(uint8_t h, uint8_t s, uint8_t v, bool save);
void     env_rgb_speed(uint8_t speed, bool save);
void     env_rgb_flags(uint8_t flags);              /* _noeeprom only: restores a snapshot */
void     env_rgb_enable(bool on, bool save);        /* rgb_matrix_enable/disable, never a toggle */
uint8_t  env_lcd_level(void);                       /* display_get_brightness(): the requested level */
void     env_lcd_set(uint8_t level, bool save);     /* display_set_brightness(), and kb_eeconfig_set_lcd_brightness() to save */
/* P2a's indicator groups (indicators.h's IND_LOCKS, IND_CHARGING): the level
 * 0-100, set live and, to save, kb_eeconfig_set_ind_level(); and the
 * preview's force, which lights the group whatever its state. */
enum { ENV_IND_LOCKS = 0, ENV_IND_CHARGING = 1 };
#define  ENV_IND_MAX 100u
uint8_t  env_ind_level(uint8_t which);
void     env_ind_set(uint8_t which, uint8_t level, bool save);
void     env_ind_force(uint8_t which, bool on);
uint8_t  env_ind_forced(void);                      /* the force bits, 1 << which (op 27 sub 14) */
uint8_t  env_effects(void);                         /* rgb_effects_n */
uint8_t  env_effect_mode(uint8_t i);
uint8_t  env_effect_id(uint8_t i);                  /* P5a: rgb_effects[i]'s stable id, append-only (check_effect_ids.py) */
const char *env_effect_name(uint8_t i);
bool     env_effect_two_tone(uint8_t mode);         /* the mode uses speed as its second colour's hue offset (Alphas/Mods) */
/* The bootloader item: Fn+Esc's path (the splash, 1.5 s, reset_keyboard());
 * and whether the battery is in its reserve, when it refuses (flash.sh's
 * rule: power_lights_cut()). */
bool     env_bootloader(void);   /* false: a key's release couldn't be sent over the radio: not entered */
bool     env_reserve(void);
/* P5a's settings profiles (profiles.c): the block's bytes from the EEPROM's
 * RAM cache, and a write through wear_leveling_write() itself, for its
 * status (QMK's EEPROM wrapper discards it). Never while env_recovering():
 * sleep_recovering(), the passes after a deep sleep's wake. The flush:
 * kb_eeconfig's and the RGB config's deferred writes, now. */
enum { ENV_WR_FAILED = 0, ENV_WR_OK = 1, ENV_WR_CONSOLIDATED = 2 };
void     env_prof_read(uint16_t addr, void *dst, uint8_t n);
uint8_t  env_prof_write(uint16_t addr, const void *src, uint8_t n);
bool     env_recovering(void);
bool     env_settings_flush(void);   /* false when one of its writes failed (the 10-31 audit's review) */
bool     env_store_failed(void);     /* a write to the store has failed since the boot (wear_leveling_failures()) */
/* P5b: the profiles' active slot is written once kb_eeconfig's settle has
 * passed and its write is done: touch restarts the settle, pending is its
 * write still to come (a deep sleep's DSB_FLASH). */
void     env_settings_touch(void);
bool     env_settings_pending(void);
/* 10-27: a flip of the Win/Mac switch brought slot's profile back (its
 * settings as left, or the profile loaded), the status st: named as the Next
 * and Previous keys name theirs. */
void     env_prof_switched(uint8_t slot, uint8_t st);
/* 10-27, Reset settings: the firmware's defaults, what a flash leaves (the
 * lighting keyboard.json's, the rest config.h's and the modules'). */
typedef struct {
    env_rgb_t rgb;
    uint8_t   lcd, locks, charging, clock, bview, power;
} env_defaults_t;
void     env_defaults(env_defaults_t *d);
#if defined(AK820_DEV_HOOKS) || defined(MENU_HOST_TEST)
/* 11-04, dev builds: the menu's Floor probe (stage 6's floor per colour,
 * plans/ROW-ISR-PLAN.md): every LED at r, g, b, the bytes raw to the driver
 * (dev op 28 sub 3's pattern, index 254: past the CIE table and the value;
 * on the devprobe flavour a byte is its pulse width in ticks), until
 * released: env_probe_off() releases the menu's own pattern and leaves one
 * the host set after it (the host's own off is unconditional). It rides
 * the render: an effect must be rendering. */
void     env_probe(uint8_t r, uint8_t g, uint8_t b);
void     env_probe_split(uint8_t r, uint8_t g, uint8_t b, uint8_t r2, uint8_t g2, uint8_t b2);   /* the left half at r, g, b, the right at r2, g2, b2 (sub 3's 253): the per-colour gain by eye */
void     env_probe_off(void);
#endif
/* P5c, Rename's capture: the debounced matrix idle (the knob masked) and
 * QMK's tapping holding nothing; the one-shots cleared; the default layer's
 * keycode at a position; a Shift held, by the default layer's keycodes. */
bool     env_keys_idle(void);
void     env_clear_oneshots(void);
uint16_t env_default_keycode(uint8_t row, uint8_t col);
bool     env_shift_held(void);
#define  ENV_UNKNOWN 0xFFFFu
typedef struct {
    uint32_t uptime_s;
    uint16_t batt_pm;     /* permille, ENV_UNKNOWN */
    uint16_t pack_mv;     /* ENV_UNKNOWN (battery_pack_mv()'s 0 normalized) */
    uint16_t left_min;    /* minutes of use left, ENV_UNKNOWN */
    uint8_t  mode;        /* env_power_mode() */
    uint8_t  link;        /* ENV_LINK_* packed: transport bits 1-0, slot bits 3-2 (BT 0-2), state bits 6-4 */
} env_about_t;
_Static_assert(sizeof(env_about_t) == 12, "About's snapshot: 12 B");
enum { ENV_LINK_USB = 0, ENV_LINK_BT = 1, ENV_LINK_24G = 2 };
enum { ENV_LINK_IDLE = 0, ENV_LINK_LINKING, ENV_LINK_PAIRING, ENV_LINK_CONNECTED, ENV_LINK_REJECTED };
void     env_about(env_about_t *a);
/* P3's Bluetooth: the link, packed as About's (live; on a dev build op 27
 * sub 16's stand-in while set); the slot keys' calls in bt_ui.c, which do
 * nothing off BT (slots 0-2), nor while the stand-in is set; and the Pairing
 * page's facts. */
uint8_t  env_link(void);
void     env_bt_select(uint8_t slot);   /* bt_ui_select_slot(): the tap's select */
void     env_bt_pair(uint8_t slot);     /* bt_ui_pair_slot() */
void     env_bt_pair_stop(void);        /* bt_ui_pair_stop() */
void     env_bt_pair_cancel(void);      /* bt_ui_pair_cancel(): a click that sends nothing still supersedes */
/* bt_ui's pending pair; the driver's pair retry; a 5B 31 since the request;
 * the last select's retries ran out unanswered (ch582_select_state()). */
enum { ENV_PF_WAITING = 1, ENV_PF_RETRYING = 2, ENV_PF_CONFIRMED = 4, ENV_PF_SEL_LOST = 8 };
uint8_t  env_bt_pair_facts(void);
void     env_bt_standin(uint8_t link, uint8_t facts);   /* op 27 sub 16 (dev): link 0xFF is the live one */
uint8_t  env_knob_state(void);   /* op 27 sub 14 (dev): the knob decoder's state, its pins at rest (A bit 0, B bit 1) */
uint32_t env_build_hash(void);          /* AK820_BUILD_HASH: 8 hex digits */
bool     env_build_dirty(void);
uint32_t env_build_token(void);
const char *env_build_flavour(void);    /* dev, daily, fpb, instr, fault: at most 5 characters */

/* C10's measures that live outside the menu's scheduler (menu_meas.c and
 * display.c on the board). */
typedef struct {
    uint32_t pass_max_ticks;    /* the longest main-loop pass in the interval, any owner */
    uint16_t pass_over15;       /* passes over 15,000 us in the interval (saturating) */
    uint16_t passes;            /* passes in the interval (wrapping) */
    uint32_t band_max_ticks;    /* the restore's and the debug page's clear bands */
    uint16_t token;             /* the session token: 0 at boot */
    bool     aliased;           /* a pass of 340 ms or more in the interval: its ticks are ambiguous */
    uint8_t  health_gen;        /* moves at every health_reset() */
    uint8_t  page;              /* the debug page showing: 0 none, 1 Health, 2 Camera */
    uint8_t  dbg_gen, dbg_done_gen, dbg_sec;
    uint8_t  rtc_sec;           /* the RTC's current second, 0xFF unknown */
} env_meas_t;
void     env_meas(env_meas_t *m);
uint16_t env_meas_arm(void);         /* a new interval: the maxima and counts zeroed, a new token */
bool     env_debug_done(void);       /* sub 5 byte 31 bit 0 (C10) */
