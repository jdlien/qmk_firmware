// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdint.h>
#include <stdbool.h>

/* Persisted keyboard config (the EEPROM kb datablock). One module owns the
 * struct so its layout has exactly one home; everything else goes through
 * accessors. The block is 10 bytes (bt_profile, rtc_period u16,
 * lcd_brightness+1, clock_mode+1 -- appended 2026-09-01, growing the block
 * from 4; the battery level, the power mode, the two indicator levels and
 * the battery readout followed, the menu's face in the readout's byte;
 * kb_eeconfig.c has the layout) and its
 * layout is ASSIGN-ONLY: existing on-device bytes
 * must keep their meaning, and 0 means "unset" for every field added after
 * first ship (a fresh block is zeros).
 *
 * Writes are coalesced and deferred -- see kb_eeconfig.c. */

/* Read the block from EEPROM. Call once from post-init, before any consumer
 * (rtc_init reads the period, display_init the brightness). */
void kb_eeconfig_init(void);

/* 10 Hz housekeeping: programs the flash once dirty values settle. */
void kb_eeconfig_task(void);

/* Last BT slot selected (CH582_PROFILE_BT_1..3), validated; falls back to
 * slot 1 on a fresh/garbage block. */
uint8_t kb_eeconfig_get_bt_profile(void);
void    kb_eeconfig_set_bt_profile(uint8_t p);

/* Converged RTC divider period; 0 = never persisted. Sanity-range checking
 * is the consumer's job (rtc_init clamps to the plausible ILRC window). */
uint16_t kb_eeconfig_get_rtc_period(void);
void     kb_eeconfig_set_rtc_period(uint16_t period);

/* Stored LCD backlight level. Returns false when unset (fresh block, or a
 * poisoned test value) -- the caller keeps its compile-time default. */
bool kb_eeconfig_get_lcd_brightness(uint8_t *level);
void kb_eeconfig_set_lcd_brightness(uint8_t level);

/* Clock band format (enum display_clock_mode: 0 = 24h, 1 = 12h, 2 = off).
 * Returns false when unset (fresh block) or garbage -- the caller keeps its
 * compile-time default (24h). The setter keeps the Music bits. */
bool kb_eeconfig_get_clock_mode(uint8_t *mode);
void kb_eeconfig_set_clock_mode(uint8_t mode);

/* The clock byte (12-07, plans/MUSIC-DISPLAY-PLAN.md): the clock in bits 0-2
 * (the block's clock_mode_p1 as the mode + 1, 0 unset; a profile's PR_CLOCK
 * as the mode), the Music setting in bits 3-4 (PLAYBACK_MUSIC_*, 0 Elapsed),
 * bits 5-7 clear. A zeroed or older byte reads Elapsed; a firmware from before
 * reads a byte with Music's bits set as garbage, and rejects a profile record
 * holding one. Pure, for profiles.c and the host tests. */
#define KB_CLOCK_MODES      6u      /* DISPLAY_CLOCK_MODE_COUNT (kb_eeconfig.c asserts it) */
#define KB_MUSIC_MODES      4u      /* PLAYBACK_MUSIC_MODES (kb_eeconfig.c asserts it) */
#define KB_CLOCK_BYTE_CLOCK 0x07u
#define KB_CLOCK_BYTE_MUSIC 0x18u
#define KB_CLOCK_BYTE_SPARE 0xE0u
static inline uint8_t kb_clock_byte(uint8_t clock, uint8_t music) {
    return (uint8_t)((clock & KB_CLOCK_BYTE_CLOCK) | (uint8_t)((music << 3) & KB_CLOCK_BYTE_MUSIC));
}
static inline uint8_t kb_clock_byte_clock(uint8_t b) { return (uint8_t)(b & KB_CLOCK_BYTE_CLOCK); }
static inline uint8_t kb_clock_byte_music(uint8_t b) { return (uint8_t)((b & KB_CLOCK_BYTE_MUSIC) >> 3); }

/* The Music setting (PLAYBACK_MUSIC_*): Elapsed when unset or garbage. The
 * setter ignores anything past Off and keeps the clock's bits. */
uint8_t kb_eeconfig_get_music_mode(void);
void    kb_eeconfig_set_music_mode(uint8_t music);

/* The battery level (battery.c), in per mille, kept to 0.5 %. It
 * exists for one case: a reboot at the top clamp, where `5C` reads 100 and the
 * voltage cannot say how far into the clamp the pack is -- and every cable <->
 * BT slider flip is a reboot. Returns false when unset. */
bool kb_eeconfig_get_batt_level(uint16_t *permille);
void kb_eeconfig_set_batt_level(uint16_t permille);

/* The power mode (power_mode_t). Returns false when unset (fresh block, so
 * after every flash) or garbage -- power.c then takes Normal and says so. */
bool kb_eeconfig_get_power_mode(uint8_t *mode);
void kb_eeconfig_set_power_mode(uint8_t mode);

/* An indicator group's level (IND_LOCKS, IND_CHARGING: 0-100; the menu's
 * Indicators). Returns false when unset or garbage -- indicators.c keeps its
 * compile-time default. A saved 0 (Off) is distinct from unset. */
bool kb_eeconfig_get_ind_level(uint8_t which, uint8_t *level);
void kb_eeconfig_set_ind_level(uint8_t which, uint8_t level);

/* The battery readout (the menu's P4): percent, hours of use, both, or
 * the icon alone. The encoding is frozen: 0 unset, 1 percent, 2 hours, 3 both
 * (JD, 10-26; a firmware from before reads it as garbage), in bits 0-1 of its
 * byte since 10-28; Icon only (10-30) is bit 4 with bits 0-1 clear, garbage
 * to a firmware from before. Unset or garbage reads percent. The setter
 * keeps the face. */
#define KB_BATT_VIEW_PERCENT 1u
#define KB_BATT_VIEW_HOURS   2u
#define KB_BATT_VIEW_BOTH    3u
#define KB_BATT_VIEW_ICON    4u   /* JD, 10-27: the icon, the bolt and the bulb, no number */
uint8_t kb_eeconfig_get_batt_view(void);   /* KB_BATT_VIEW_* */
void    kb_eeconfig_set_batt_view(uint8_t view);   /* ignores anything else */

/* The menu's face (10-28, plans/MENU-8X16-PLAN.md B5): Large, Terminus Bold
 * 8x16, or Small, Cozette 6x14, or (10-28) Regular, Terminus regular 8x16.
 * Bit 2 of the readout's byte, set Small; bit 3, set Regular; so a zeroed
 * block reads Large, the default. A byte with bit 7 set, bits 5 and 6 both
 * set (the orientation's, below), both bits 2 and 3, or bit 4 (Icon only)
 * beside a readout in bits 0-1, is garbage as a whole and reads Large and
 * percent. The setter keeps the readout and the orientation. */
#define KB_FONT_LARGE   0u
#define KB_FONT_SMALL   1u
#define KB_FONT_REGULAR 2u
uint8_t kb_eeconfig_get_font(void);          /* KB_FONT_* */
void    kb_eeconfig_set_font(uint8_t font);  /* ignores anything else */

/* The screen's orientation (12-10, plans/SETTINGS-WINDOW-PLAN.md): bits 5-6
 * of the readout's byte. 0 the build's default (every byte from before, so an
 * fpb build keeps its panel's), 1 Standard (MADCTL 0x68 with INVON, JD's
 * panel), 2 Flipped (0xA8, no INVON, fpb's); both bits set is garbage and the
 * byte reads as before. The readout's and the font's setters keep it; this
 * one keeps them. A firmware from before reads a byte with either bit set as
 * garbage (Large, percent). */
#define KB_ORIENT_DEFAULT  0u
#define KB_ORIENT_STANDARD 1u
#define KB_ORIENT_FLIPPED  2u
uint8_t kb_eeconfig_get_orientation(void);         /* KB_ORIENT_* */
void    kb_eeconfig_set_orientation(uint8_t o);    /* ignores anything else */

/* A change is waiting for its deferred flash write (a sleep's precondition). */
bool kb_eeconfig_write_pending(void);
void kb_eeconfig_flush(void);   /* a pending write now (HC_PROFILES' sub 6), not inside a recovery */
void kb_eeconfig_touch(void);   /* the settle restarted, nothing changed: the profiles' active slot waits on it (P5b) */
#ifdef WDT_TEST_HOOKS
/* Force a real, immediate flash program (for the reset-during-write test). */
void kb_eeconfig_test_write(void);
#endif
