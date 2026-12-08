// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdint.h>
#include <stdbool.h>

/* RTC_SET_TIME_MS's 12-byte body, validated BEFORE anything is written:
 *   yy mm dd wd hh mi ss ms_lo ms_hi flags bias_lo bias_hi
 * calendar incl. day-of-month and leap year, year 2026..2098 (the PCF stores
 * year%100 and the +1 s branch must stay representable), ms <= 999, reserved
 * flag bits zero, sof_bias in +-600 ppm or the 0x7FFF "unknown" sentinel.
 * Shared by raw HID (hid_protocol.c) and the lock-LED clock frame
 * (lockchan_media.c, type 4), so both take the same rules (codex, the
 * wireless clock's review). Pure, for the host tests. */

static inline uint8_t rtc_days_in_month(uint16_t year, uint8_t mo) {
    static const uint8_t dim[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (mo == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) return 29;
    return dim[mo - 1];
}

/* The age, in seconds, of a stamp taken at rtc_get_seconds() == at_s with
 * rtc_seconds_credit() == credit_at, now. A deep sleep's wake credits the
 * seconds count with what the slow ILRC missed (wake_coarse), and can do so
 * AFTER a stamp made during the wake's recovery: that credit belongs to the
 * sleep before the stamp, so it is taken back out (codex, the wireless
 * clock's implementation review, 1). A credit for a sleep after the stamp
 * comes out too, which only lengthens the age's window by the ILRC's ~13%
 * of that sleep: conservative. Unsigned throughout: both counts wrap. */
static inline uint32_t rtc_stamp_age_s(uint32_t at_s, uint32_t credit_at, uint32_t now_s, uint32_t credit_now) {
    int32_t age = (int32_t)((now_s - at_s) - (credit_now - credit_at));
    return age < 0 ? 0u : (uint32_t)age;
}

/* The lock-LED clock's rate trim (type 4). Off USB nothing else trims the
 * divider in practice: the legacy PCF check looks once an hour, and every
 * accepted host set restarts its window, so 10-minute frames starve it
 * (the Mac's cut test, 10-21: ~2.5 ms/s, a 1.6 s sawtooth). A frame's offset
 * over the time since the last accepted host set, with nothing between that
 * moved the clock or its period, is the rate, to a few ms in 600 s.
 *
 * `p` is the period register (a second is p + 1 cycles), `off_ms` the frame's
 * target minus board (negative: the board ahead, its seconds too short),
 * `interval_s` the board's seconds since the set. Returns the new period, or
 * `p` when there is nothing to do: an interval outside RTC_FT_MIN_S ..
 * RTC_FT_MAX_S, a rate under RTC_FT_MIN_PPM (the host's latency jitter) or
 * over RTC_FT_MAX_PPM (a host's step, not drift). Half the step, unless the
 * last trim's sign agrees: noise alternates and is halved, drift persists and
 * is followed (the SOF loop's rule). `*last_sign` carries that; a rate under
 * the floor clears it. Clamped to the sane window, 28000..40000. `off_ms`
 * full width: a reply's s16 saturates at 32.767 s, which over an hour is
 * under the cap (codex, the trim's review, must-fix 1). Pure, for the host
 * tests. */
#define RTC_FT_MIN_S    300u
#define RTC_FT_MAX_S    3600u
#define RTC_FT_MIN_PPM  50
#define RTC_FT_MAX_PPM  10000
static inline uint32_t rtc_frame_trim(uint32_t p, int64_t off_ms, uint32_t interval_s, int8_t *last_sign) {
    if (interval_s < RTC_FT_MIN_S || interval_s > RTC_FT_MAX_S) return p;
    if (off_ms > 36000000 || off_ms < -36000000) return p;           /* past any cap; keeps the product in range */
    int64_t ppm = -off_ms * 1000 / (int64_t)interval_s;              /* off / (interval * 1000) * 1e6 */
    if (ppm > RTC_FT_MAX_PPM || ppm < -RTC_FT_MAX_PPM) return p;
    if (ppm < RTC_FT_MIN_PPM && ppm > -RTC_FT_MIN_PPM) { *last_sign = 0; return p; }
    int64_t delta = ((int64_t)p + 1) * ppm / 1000000;
    if (delta == 0) return p;
    int8_t sign = delta > 0 ? 1 : -1;
    if (sign != *last_sign && (delta / 2) != 0) delta /= 2;
    *last_sign = sign;
    int64_t np = (int64_t)p + delta;
    if (np < 28000) np = 28000;
    if (np > 40000) np = 40000;
    return (uint32_t)np;
}

/* A fine window's measure, kept for the window its set opens
 * (RADIO-CLOCK-PLAN revision 3, R3-2): `ok` when it cleared the floor, `ppm`
 * its rate less any trim its set made (positive: the board's seconds too
 * short). */
typedef struct {
    bool    ok;
    int32_t ppm;
} rtc_ft_rec_t;

/* The fine rule (RADIO-CLOCK-PLAN revision 3, R3-3), for a fine frame closing
 * a window a fine frame opened: the dongle's frames, every 60 s, so the trim
 * tracks an ILRC whose rate moves hundreds of ppm in minutes.
 * - The window is RTC_FT_FINE_MIN_S .. RTC_FT_MAX_S. The floor is an offset,
 *   |off_ms| >= RTC_FT_FINE_FLOOR_MS, since a ppm floor shrinks with the
 *   window (two frames' latency error, G1: well under 8 ms).
 * - It trims only when this window and `prev`, the one before it, both
 *   cleared the floor and agree in sign, and by the smaller rate. A frame
 *   late in a way its host can't see reads high in its own window and, its
 *   set off by the delay, low in the next: they disagree and nothing trims. A
 *   run of similar delays cancels. No half step: the agreement replaces it.
 * - `prev` is what the last trim left, not what it corrected, and past
 *   RTC_FT_MAX_PPM agreeing windows are followed at the cap (both codex,
 *   revision 3's review).
 * Returns the new period, or `p`, clamped to 28000..40000; *rec is this
 * window's measure less what this trim took. Pure, for the host tests. */
#define RTC_FT_FINE_MIN_S      45u
#define RTC_FT_FINE_FLOOR_MS   8
/* Past this no window here is a rate (the cap is 10,000 ppm: 36 s in the
 * longest window); it keeps the fine rule in 32 bits but for one product,
 * which the dev image's last few hundred bytes need: -off * 1000 < 2^31. */
#define RTC_FT_FINE_MAX_OFF_MS 2000000
static inline uint32_t rtc_frame_trim_fine(uint32_t p, int64_t off_ms, uint32_t interval_s, rtc_ft_rec_t prev,
                                           rtc_ft_rec_t *rec) {
    *rec = (rtc_ft_rec_t){0};
    /* Outside the clamp (the legacy PCF trim's bounds are wider): explicit
     * recovery to the clamp, the evidence discarded, since that move is past
     * the cap (codex, revision 3's verify). */
    if (p < 28000u) return 28000u;
    if (p > 40000u) return 40000u;
    if (interval_s < RTC_FT_FINE_MIN_S || interval_s > RTC_FT_MAX_S) return p;
    if (off_ms > RTC_FT_FINE_MAX_OFF_MS || off_ms < -RTC_FT_FINE_MAX_OFF_MS) return p;
    int32_t off = (int32_t)off_ms;
    if (off < RTC_FT_FINE_FLOOR_MS && off > -RTC_FT_FINE_FLOOR_MS) return p;
    int32_t ppm = -off * 1000 / (int32_t)interval_s;
    *rec = (rtc_ft_rec_t){.ok = true, .ppm = ppm};
    if (!prev.ok || prev.ppm == 0 || (prev.ppm > 0) != (ppm > 0)) return p;
    /* The smaller rate, its sign shared: the lesser of two positives, the
     * greater of two negatives. No negation, so any record is safe (codex,
     * revision 3's fourth verify: INT32_MIN). */
    int32_t use = ppm > 0 ? (ppm < prev.ppm ? ppm : prev.ppm) : (ppm > prev.ppm ? ppm : prev.ppm);
    /* Past the cap, two agreeing windows are a rate, not a host's step (one
     * window alone never trims): followed at RTC_FT_MAX_PPM a trim, so a
     * seed far off (a fresh flash's, never on USB) still comes into range
     * (codex, revision 3's review, must-fix 4). */
    if (use > RTC_FT_MAX_PPM) use = RTC_FT_MAX_PPM;
    if (use < -RTC_FT_MAX_PPM) use = -RTC_FT_MAX_PPM;
    int32_t delta = (int32_t)(p + 1u) * use / 1000000;   /* |use| <= 10,000: under 2^31 */
    if (delta == 0) return p;
    int32_t np = (int32_t)p + delta;
    if (np < 28000) np = 28000;
    if (np > 40000) np = 40000;
    /* The next window agrees with what this trim left, not with what it
     * corrected: a settled clock's record is near zero, so one late frame
     * after a large correction finds nothing to agree with (codex,
     * revision 3's review). The period's own change, so the clamp counts;
     * |np - p| <= 401 keeps the product in 32 bits. What's left must also
     * clear the floor, over the window that measured it, or a remainder too
     * small to see authorizes the next trim (its verify: -144, -150, then a
     * 65 ms late frame trimmed 3 counts on 6 ms), checked exactly before any
     * rounding to ppm (its second verify: 7.99 ms rounded past the floor):
     * the offset less what the period's change would have made of it, in ms
     * times (p + 1). */
    int32_t done   = (np - (int32_t)p) * 1000000 / (int32_t)(p + 1u);
    int64_t left_x = -(int64_t)off * (int64_t)(p + 1u) - (int64_t)((np - (int32_t)p) * 1000) * (int64_t)interval_s;
    int64_t floor_x = (int64_t)RTC_FT_FINE_FLOOR_MS * (int64_t)(p + 1u);
    bool    clears  = left_x >= floor_x || left_x <= -floor_x;
    *rec = (rtc_ft_rec_t){.ok = clears && (left_x > 0) == (ppm > 0), .ppm = ppm - done};
    return (uint32_t)np;
}

/* The trim's window, pure so the host tests run its lifecycle (codex, the
 * trim's review, should-fix 5). rtc.c snapshots the board: its seconds, the
 * wake credits, the period, clock_gen (every phase change but a host's
 * accepted set) and its deep sleeps. A window opens only at a phase-correct
 * host set, accepted (rtc_set_time_ms: raw HID's or a frame's); anything
 * else that could leave the board's error unknown drops it: the legacy
 * whole-second set, which keeps the fraction (must-fix 3), and SOF's exit,
 * since SOF holds the rate, not the phase (must-fix 2). */
typedef struct {
    uint32_t secs, credit, p;
    uint16_t gen, sleeps;
} rtc_ft_snap_t;

typedef struct {
    bool          valid;
    rtc_ft_snap_t at;
    int8_t        sign;
    uint16_t      trims, period;   /* since boot; the last trim's period, 0: none */
    /* Revision 3: a fine frame's accepted set opened this window, and the
     * window that closed at that set measured `prev`. Anything else that opens
     * or drops a window clears both. */
    bool          fine_open;
    rtc_ft_rec_t  prev;
} rtc_ft_t;

/* `fine`: a fine frame's accepted set opens it (RTC_SETF_FRAME_FINE, no
 * STEPPED); `prev` the window it closed, or {0} for anything else. */
static inline void rtc_ft_open(rtc_ft_t *w, const rtc_ft_snap_t *now, bool fine, rtc_ft_rec_t prev) {
    w->valid     = true;
    w->at        = *now;
    w->fine_open = fine;
    w->prev      = fine ? prev : (rtc_ft_rec_t){0};
}

static inline void rtc_ft_drop(rtc_ft_t *w) {
    w->valid     = false;
    w->fine_open = false;
    w->prev      = (rtc_ft_rec_t){0};
}

/* A frame's set at `now`, before it is applied: the period it should use,
 * `now->p` for none, and the sign to keep, in *sign. Changes nothing: the
 * caller publishes only once the set is accepted (should-fix 6). Not while
 * SOF is the reference or a slew still runs; not when the clock, a sleep,
 * a wake credit or the period moved since the window opened. */
static inline uint32_t rtc_ft_propose(const rtc_ft_t *w, const rtc_ft_snap_t *now, bool sof, bool slewing,
                                      int64_t off_ms, bool fine, int8_t *sign, rtc_ft_rec_t *rec) {
    *sign = w->sign;
    *rec  = (rtc_ft_rec_t){0};
    if (!w->valid || sof || slewing) return now->p;
    if (now->gen != w->at.gen || now->sleeps != w->at.sleeps || now->credit != w->at.credit || now->p != w->at.p)
        return now->p;
    /* Both ends fine, or today's rules: a BT frame never trims a short window
     * with BT's jitter, nor a fine frame one a BT set opened (R3-2). */
    if (fine && w->fine_open) {
        uint32_t np = rtc_frame_trim_fine(now->p, off_ms, now->secs - w->at.secs, w->prev, rec);
        /* The coarse rule's half step reads the last trim's sign: a fine trim
         * is the last trim (codex, revision 3's verify). */
        if (np != now->p) *sign = np > now->p ? 1 : -1;
        return np;
    }
    return rtc_frame_trim(now->p, off_ms, now->secs - w->at.secs, sign);
}

/* The set was accepted with period `np`, proposed from `p` with `sign`. */
static inline void rtc_ft_publish(rtc_ft_t *w, uint32_t p, uint32_t np, int8_t sign) {
    w->sign = sign;
    if (np == p) return;
    w->trims++;
    w->period = (uint16_t)np;
}

static inline bool rtc_ms_payload_valid(const uint8_t *p) {
    uint8_t yy = p[0], mo = p[1], dd = p[2];
    if (yy < 26 || yy > 98) return false;
    if (mo < 1 || mo > 12) return false;
    if (dd < 1 || dd > rtc_days_in_month((uint16_t)(2000 + yy), mo)) return false;
    if (p[3] > 6 || p[4] > 23 || p[5] > 59 || p[6] > 59) return false;
    uint16_t ms = (uint16_t)(p[7] | (p[8] << 8));
    if (ms > 999) return false;
    if (p[9] & 0xFC) return false;
    int16_t bias = (int16_t)(p[10] | (p[11] << 8));
    if (bias != 0x7FFF && (bias < -600 || bias > 600)) return false;
    return true;
}
