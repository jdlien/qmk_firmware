// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* The playback readout's state, apart from its painting (display.c owns one
 * and draws it in place of the clock). Pure: every call takes `now`, so the
 * host test drives it (scripts/playback_test.c).
 *
 * Two things set what it shows, and neither overwrites the other:
 * - **the host's anchor** (base at base_ms, advancing while playing), set
 *   only by a host's word (raw HID or the lock-LED channel's type 3);
 * - **a media key's guess** (frozen, or resumed from where it froze), which
 *   lasts PLAYBACK_KEY_GUESS_MS from the last press and then gives the
 *   anchor back. A key never moves the anchor, so a guess the player ignored
 *   cannot leave the readout behind for good (codex, the play-times verify,
 *   P2 2). */

#include <stdbool.h>
#include <stdint.h>

/* A media key's guess, at most: raw HID's poll corrects it within seconds,
 * but the lock lights send nothing when the player ignored the key. */
#define PLAYBACK_KEY_GUESS_MS 15000u

enum { PLAYBACK_GUESS_NONE = 0, PLAYBACK_GUESS_FROZEN, PLAYBACK_GUESS_RESUMED };

typedef struct {
    bool     active;     /* the band is the readout's */
    bool     ticking;    /* the host's word: advancing */
    uint8_t  guess;      /* PLAYBACK_GUESS_* */
    uint16_t base;       /* the host's position at base_ms */
    uint16_t dur;        /* 0: unknown (a stream) */
    uint16_t guess_pos;  /* frozen there, or resumed from there at guess_ms */
    uint32_t base_ms;
    uint32_t stamp;      /* the last host word, for the expiry */
    uint32_t timeout;    /* the last setter's */
    uint32_t guess_ms;   /* the last press */
} playback_t;

/* A host's word; state 0 hands the band back. Ends any guess. True when the
 * band changes owner. */
bool playback_set(playback_t *p, uint8_t state, uint16_t pos, uint16_t dur, uint32_t timeout_ms, uint32_t now);
/* Off, as at a deep sleep's wake. True when it was on. */
bool playback_off(playback_t *p);
/* The media key: freeze what is shown, or resume from where it froze. A
 * guess past its deadline is dropped first, so this press acts on the
 * anchor. */
void playback_key(playback_t *p, uint32_t now);
/* The expiry and the guess's deadline. True when the readout expired. */
bool playback_service(playback_t *p, uint32_t now);
/* What the band shows at `now`: whole seconds, never past a known duration
 * or 0xFFFF. */
uint16_t playback_shown(const playback_t *p, uint32_t now);
/* Ticking as shown: the host's word, unless a key froze it. */
bool playback_ticking(const playback_t *p);

/* How the dashboard shows a song: the menu's Music setting and Fn+M
 * (plans/MUSIC-DISPLAY-PLAN.md). Persisted (kb_eeconfig's clock byte, bits
 * 3-4; a profile's PR_CLOCK, the same bits): the values are frozen, 0 the
 * default, so a zeroed or older byte reads Elapsed.
 *   Elapsed      the song's lines, and the readout "pos/dur" in the clock's band
 *   Remaining    the song's lines, and "-left" in the band
 *   Music+clock  the song's lines; the band keeps the clock ("Title only"
 *                until a rename the day it was built)
 *   Off          neither: the clock's band and an empty text slot */
enum { PLAYBACK_MUSIC_ELAPSED = 0, PLAYBACK_MUSIC_REMAINING, PLAYBACK_MUSIC_CLOCK, PLAYBACK_MUSIC_OFF, PLAYBACK_MUSIC_MODES };

/* The readout takes the clock's band: playing, in Elapsed or Remaining. */
static inline bool playback_owns_band(bool active, uint8_t music) {
    return active && (music == PLAYBACK_MUSIC_ELAPSED || music == PLAYBACK_MUSIC_REMAINING);
}

/* The band's text for a position and a duration (0 unknown): "2:34/18:45";
 * in Remaining "-16:11", the duration less the position; without a duration
 * the position alone in both. Hours only when there are any ("1:02:03").
 * out: PLAYBACK_TEXT_MAX + 1. Returns the length. */
#define PLAYBACK_TEXT_MAX 17   /* "18:12:15/18:12:15", 0xFFFF s twice */
uint8_t playback_format(char *out, uint16_t pos, uint16_t dur, bool remaining);
