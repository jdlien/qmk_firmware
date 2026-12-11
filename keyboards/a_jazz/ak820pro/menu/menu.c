// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
/* The configuration menu's tree, P1a: plans/CONFIG-MENU-P1-DESIGN.md (the
 * tree, the transitions, the signatures, one lit row at most), on C3/C4's
 * slots, C8's list geometry, lit text and half rows. The words are the
 * mockup's (plans/config-menu-mockup.html). */
#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "menu_backend.h"
#include "menu_edit.h"
#include "menu_env.h"
#include "menu_slots.h"
#include "menu_text.h"
#include "profiles.h"   /* P5b: the settings profiles' pages */
#include "../kb_eeconfig.h"   /* 12-07: the clock byte's packing (a profile's PR_CLOCK holds Music too) */
#include "../graphics/playback.h"   /* 12-07: the Music setting's values, PLAYBACK_MUSIC_* */
#include "../graphics/res/menu_text_pages.h"
#include "../graphics/batt_text.h"   /* P4: the Battery choice previews the dashboard's text */
#include "../graphics/power_bulb.h"  /* 10-27: the Power choice's bulbs, the battery row's */

/* --- The tree ---------------------------------------------------------------
 * Every row a node of its own (options included: the top level's "Clock 24h"
 * and the choice's "24 hour" never share a signature). At most 64: 0-63. */
enum {
    N_NONE = 0,
    N_TOP, N_POWER, N_CLOCK, N_DIAG, N_HELP, N_ABOUT, N_EXIT,   /* 1-7 */
    N_HEALTH, N_MORE, N_RESET,                                  /* 8-10; N_MORE, Help's More info (P1d), the
                                                                 * Camera page's number (retired 10-28) */
    N_MUSIC, N_MOPT,                                            /* 11-12: 12-07, Music, its page; an option, its value in
                                                                 * val (plans/MUSIC-DISPLAY-PLAN.md): Help's Using the menu
                                                                 * and Customizing until then, dropped */
    N_TOPIC0,                                                   /* 13: Help's one topic, Shortcuts, its number kept (screen
                                                                 * 29); menu_help_*[0] */
    N_ORIENT,                                                   /* 14: 12-10, Diagnostics' Orientation, a click flips it
                                                                 * (plans/SETTINGS-WINDOW-PLAN.md); Pro tips' until 11-10 */
    N_BACK,                                                     /* 15: "‹ Back" */
    N_POW0, N_POW1, N_POW2, N_POW3,                             /* 16-19 */
    N_CLK0, N_CLK1, N_CLK2, N_CLK3,                             /* 20-23 */
    N_LIGHT, N_SCREEN,                                          /* 24-25: P1b */
    N_EFFECT, N_BRIGHT, N_HUE, N_SAT, N_SPEED, N_LIGHTS,        /* 26-31: Lighting's rows */
    N_EFFOPT, N_LTSOPT,                                         /* 32-33: an Effect or Lights option, its index in val */
    N_BOOT,                                                     /* 34: the bootloader item (JD, 10-24) */
    N_IND, N_CONN,                                              /* 35-36: P2a (JD, 10-25) */
    N_LOCKS, N_CHGL,                                            /* 37-38: Indicators' rows */
    N_CONNINFO,                                                 /* 39: P3, Connection off BT */
    N_BT0, N_BT1, N_BT2,                                        /* 40-42: Connection's slots */
    N_PAIRNOW,                                                  /* 43: "Pair device to BT n", the current slot (JD, 10-25) */
    N_PAIRING,                                                  /* 44: the Pairing page, its slot in the frame's cursor */
    N_BATT, N_BV0, N_BV1,                                       /* 45-47: P4, Battery and its two readouts */
    N_CLK4, N_CLK5,                                             /* 48-49: the Clock's rows 5-6 (rows: clock_enum[]) */
    N_PROFILES,                                                 /* 50: P5b, the settings profiles (plans/SETTINGS-PROFILES-PLAN.md) */
    N_PSLOT,                                                    /* 51: a saved slot's row, its slot in val; as a frame
                                                                 * its page, its slot in pslot (P5d: one node, eight slots) */
    N_PNEW,                                                     /* 52: P5d, Profiles' last row: Save new */
    N_PLOAD, N_PSAVE, N_PDELETE,                                /* 53-55: its actions; as frames, Save's and Delete's
                                                                 * confirms, the slot in the cursor */
    N_PRENAME,                                                  /* 56: P5c, Rename; as a frame its page, the slot in the cursor */
    N_BV2,                                                      /* 57: Battery's third readout, Both (JD, 10-26) */
    N_DEFAULTS,                                                 /* 58: Reset settings (JD, 10-27), its confirm as a frame */
    N_PROBE, N_PROW,                                            /* 59-60: dev builds' Floor probe (11-04; the Write test's, 10-27 to 11-04); a row's index in val */
    N_FONT, N_FOPT,                                             /* 61-62: Font (10-28), its page; an option, its face in val */
    N_BV3,                                                      /* 63: Battery's fourth readout, Icon only (JD, 10-27) */
    N_COUNT
};
/* RK_ITEM's signature holds the node in bits 8-13, under its kind's bit 14:
 * 63 is the last that fits (0x7F00-0x7FFF, below RK_TEXT's 0x8000). */
_Static_assert(N_COUNT <= 64, "a row's node is 6 bits");   /* 64 since Icon only: the next node widens row_sig */
_Static_assert(MENU_HELP_TOPICS == 1, "Help's one topic, N_TOPIC0 (Pro tips dropped 11-10; Using the menu and Customizing 12-07)");
static bool is_pslot(uint8_t node) { return node == N_PSLOT; }

/* The top level's order (P4, JD 10-25): Battery under Clock, and
 * Diagnostics under Bootloader on page two. P5b (JD, 10-25): Profiles is
 * page one's last row, and Bootloader moves to the top of page two, with the
 * system items. 10-27: Reset settings under Bootloader (JD: "we still
 * haven't filled out a second page yet, so this could go on there").
 * 10-28: Font under Bootloader; and About into Diagnostics as System info
 * (JD: "possibly the lowest value item ... more like a 'System Status'
 * page"), so fourteen rows: Large's two pages of seven, Small's eight and
 * six. 12-07: Music in Bootloader's place, Bootloader into Diagnostics
 * (plans/MUSIC-DISPLAY-PLAN.md). */
static const uint8_t top_rows[]   = {N_LIGHT, N_SCREEN, N_CONN,     N_POWER, N_IND,  N_CLOCK, N_BATT,
                                     N_PROFILES, N_MUSIC, N_FONT, N_DEFAULTS, N_DIAG, N_HELP, N_EXIT};
static const uint8_t light_rows[] = {N_BACK, N_EFFECT, N_BRIGHT, N_HUE, N_SAT, N_SPEED, N_LIGHTS};
static const uint8_t ind_rows[]   = {N_BACK, N_LOCKS, N_CHGL};
static const uint8_t conn_rows[]  = {N_BACK, N_BT0, N_BT1, N_BT2, N_PAIRNOW};   /* P3: on BT */
/* 11-04 (JD: "can I manually drive that somehow? Can we stick something in
 * the menus"): dev builds' Floor probe, stage 6's floor per colour by hand
 * (plans/ROW-ISR-PLAN.md). The Write test (10-27, the LED blink at an
 * internal-flash write compared by eye) had the slots until 11-04: its
 * question was settled (docs/leds.md, "The blink is the consolidation"). */
#if defined(AK820_DEV_HOOKS) || defined(MENU_HOST_TEST)
#    define MENU_PROBE 1
static const uint8_t diag_rows[]  = {N_BACK, N_ABOUT, N_BOOT, N_HEALTH, N_RESET, N_ORIENT, N_PROBE};
#else
static const uint8_t diag_rows[]  = {N_BACK, N_ABOUT, N_BOOT, N_HEALTH, N_RESET, N_ORIENT};   /* 10-28: About, as System info; no Camera
                                                                                              * page; 12-07: Bootloader, from the top
                                                                                              * level; 12-10: Orientation */
#endif
#define DIAG_ROW_HEALTH 3u   /* menu_return_from_diag()'s row: the debug page's */
_Static_assert(DIAG_ROW_HEALTH < sizeof diag_rows, "the Health page's row");
static const uint8_t help_rows[]  = {N_BACK, N_TOPIC0, N_MORE};   /* P1d: More info last; 12-07: Shortcuts the one topic */
static const uint8_t power_rows[] = {N_BACK, N_POW0, N_POW1, N_POW2, N_POW3};
static const uint8_t clock_rows[] = {N_BACK, N_CLK0, N_CLK1, N_CLK2, N_CLK3, N_CLK4, N_CLK5};
static const uint8_t batt_rows[]  = {N_BACK, N_BV0, N_BV1, N_BV2, N_BV3};   /* P4; Both, 10-26; Icon only, 10-30 */
/* P5d: Profiles' rows are Back, the saved slots in slot order, then Save
 * new (row_count(), row_node()), no empty slot shown (JD, 10-26: "just a
 * 'Save New' makes more sense than finite grayed out unused slots"). */
static const uint8_t pslot_rows[] = {N_BACK, N_PLOAD, N_PSAVE, N_PRENAME, N_PDELETE};   /* P5c: Rename before Delete */

/* --- The faces (plans/MENU-8X16-PLAN.md, 10-28) -------------------------------
 * Small, Cozette 6x14: the menu as it was, 20 columns and 8 rows. Large,
 * Terminus Bold 8x16: 15 columns and 7 rows, the mock-up's (core.js's
 * geometry()), with the shorter words and the behaviours it brought. Read
 * where it's used, not latched: menu_refont() re-lays out an open menu when
 * it changes. Both faces' text spans x 4-123 (20 x 6 = 15 x 8). */
/* The face the menu draws: the Font page's preview while it's open, else the
 * saved one (me_font()). Regular (10-28) is Large's layout in its own glyphs:
 * face() is the layout, gface() the glyphs; its titles stay Bold's
 * (text_piece()). */
static uint8_t face(void) { return me_font() == ENV_FONT_SMALL ? MT_SMALL : MT_LARGE; }
static uint8_t gface(void) { return me_font() == ENV_FONT_REGULAR ? MT_LARGE_R : face(); }
static bool    large(void) { return face() == MT_LARGE; }
/* The Font page's options, in its order, and their names (the capitals'
 * height, and the weight where two share it): ENV_FONT_* by option. Large's
 * top level shows Bold's short, its row's room 8. */
static const uint8_t     font_opt[3]   = {ENV_FONT_SMALL, ENV_FONT_REGULAR, ENV_FONT_LARGE};
static const char *const font_name[3]  = {[ENV_FONT_LARGE] = "10px bold", [ENV_FONT_SMALL] = "8px", [ENV_FONT_REGULAR] = "10px"};
static const char *const font_short[3] = {[ENV_FONT_LARGE] = "Bold", [ENV_FONT_SMALL] = "8px", [ENV_FONT_REGULAR] = "10px"};
/* The Font page's note, under its options (JD: "a description on the Font
 * selection page explaining what it does"): Small's two lines, Large's.
 * "Now playing", the dashboard's song text, whatever the media. */
static const char *const font_note[2][2] = {{"For the menus and", "now playing"}, {"For the menus", "and now playing"}};
#define COLS_S 20
#define ROWS_S 8
#define ROWH_S 14
#define COLS_L 15
#define ROWS_L 7
#define ROWH_L 16
_Static_assert(COLS_S * MT_CELL_W == COLS_L * MT_CELL_W_L && ROWH_S == MT_CELL_H && ROWH_L == MT_CELL_H_L,
               "both faces' text spans x 4-123, a row a cell high");
_Static_assert(ROWS_L <= ROWS_S && ROWS_S <= MENU_ROWS, "menu.h's MENU_ROWS: the most rows a face shows");
/* The editors' bands keep their heights in both faces: the envelope's 21
 * rows, the bar's 10 (a band is one piece, asserted with the editors). */
#define ENV_H 21u
#define BAR_HT 10u
typedef struct {
    uint8_t cols, rows, row_y0, row_h;
    uint8_t sep_y, title_r0;                 /* the title's separator; the title's first glyph row */
    uint8_t c_y[4], info_y[4];               /* the confirms' lines; Connection off BT's */
    uint8_t bar_yt, env_y0, strip_yt;        /* the range editor's bar; the hue editor's envelope, its strip */
    uint8_t val_y[2];                        /* the editors' value: the range's, the hue's */
    uint8_t hint_y0;                         /* the editors' hints, a row's pitch apart */
    uint8_t bulb_dy;                         /* a bulb's first pixel row in its row */
    uint8_t psum_lines, note_row0;           /* a slot's summary's lines (from PSUM_ROW0); the Font page's note's first row */
} geom_t;
static const geom_t geoms[2] = {
    [MT_SMALL] = {COLS_S, ROWS_S, 15, ROWH_S, 14, 0, {22, 36, 72, 86}, {22, 36, 50, 86}, 51, 20, 22, {22, 44}, 72, 0, 3, 5},
    [MT_LARGE] = {COLS_L, ROWS_L, 16, ROWH_L, 15, 1, {24, 40, 80, 96}, {24, 40, 56, 96}, 56, 22, 24, {24, 48}, 80, 1, 2, 4},
};
static const geom_t *geo(void) { return &geoms[face()]; }
#define COLS ((uint8_t)geo()->cols)
#define ROWS ((uint8_t)geo()->rows)

/* A slot page's summary: three lines under its actions (Decided 10), as the
 * Battery page places its notes; Large's two. */
#define PSUM_ROW0  5u
#define PSUM_LINES (geo()->psum_lines)
_Static_assert(sizeof pslot_rows <= PSUM_ROW0 && PSUM_ROW0 + 3u <= ROWS_S && PSUM_ROW0 + 2u <= ROWS_L,
               "the summary under the actions (Large's at the limit: 7 of 7)");

static const char *const power_full[4]  = {"Always on", "Balanced", "Power saver", "Lights out"};
static const char *const power_short[4] = {"Always on", "Balanced", "Saver", "Lights out"};
/* The choice's rows in MENU-TEXT's order (10-25: the modes without seconds),
 * and the clock enum each maps to: 24h:ss = 24H (0), 24h = 24H_HM (4),
 * 12h:ss = 12H (1), 12h = 12H_HM (5), Date = DATE (3), Off = OFF (2). Each
 * row but Off shows a live example of its format (clock_example()). */
#define CLOCK_ROWS 6
static const char *const clock_full[CLOCK_ROWS] = {"24h:ss", "24h", "12h:ss", "12h", "Date", "Off"};   /* JD: as Fn+C names them */
static const uint8_t     clock_enum[CLOCK_ROWS] = {0, 4, 1, 5, 3, 2};
static const char *const clock_short_by_enum[CLOCK_ROWS] = {"24h:ss", "12h:ss", "Off", "Date", "24h", "12h"};
/* A Clock row's index (0-5), or -1. */
static int8_t clk_row(uint8_t node) {
    if (node >= N_CLK0 && node <= N_CLK3) return (int8_t)(node - N_CLK0);
    if (node == N_CLK4 || node == N_CLK5) return (int8_t)(4 + node - N_CLK4);
    return -1;
}
static const char *clock_example(uint8_t row, char *buf, bool zero);   /* by row_sig(), below */
static const char *music_sample(uint8_t music, char *buf);  /* 12-07: the Music page's right column, below */
typedef struct row_s row_t;
static void music_note(const row_t *x, char *out);          /* 12-07: the Music page's preview, below */
/* P4: the battery readout, by its row (0 percent, 1 hours, 2 both: JD,
 * 10-26; 3 the icon alone: JD, 10-27), and the top level's value (Large's:
 * "%" and "Icon"). A row is its view less one (BATT_VIEW_*). */
#define BATT_VIEWS 4u
static const char *const batt_full[BATT_VIEWS]  = {"Percent", "Hours of use", "Both", "Icon only"};
static const char *const batt_short[BATT_VIEWS] = {"Percent", "Hours", "Both", "Icon only"};
/* A Battery row's index (0-3), or -1. */
static int8_t bv_row(uint8_t node) {
    if (node == N_BV0 || node == N_BV1) return (int8_t)(node - N_BV0);
    return node == N_BV2 ? 2 : node == N_BV3 ? 3 : -1;
}
/* 12-07, the Music setting (plans/MUSIC-DISPLAY-PLAN.md): its options by
 * value (PLAYBACK_MUSIC_*), the page's names in both faces, and the top
 * level's value (Large's room for it 7 cells: the short ones). In Small each
 * option ends in what the clock's band shows in it (music_sample()): fixed for
 * the readouts, the clock for Music+clock. Large has no room for that beside
 * the names, and the preview under the options shows it in both. */
#define MUSIC_ROWS PLAYBACK_MUSIC_MODES
static const char *const music_full[MUSIC_ROWS]  = {"Elapsed", "Remaining", "Music+clock", "Off"};
static const char *const music_short[MUSIC_ROWS] = {"Elapsed", "Remain", "Clock", "Off"};
/* The preview: under the options, a grey rule and the dashboard's song and
 * band as the value under the cursor would show them (on Back, the saved
 * one's), from row 5 to the last: Small's three lines (the play icon and the
 * artist, the title, the band), Large's two (the play icon and the title, the
 * band). Off leaves the song's lines empty. The band is in the bold face, set
 * apart from the song as the dashboard's clock is: the readouts' fixed times,
 * or the clock as its format shows it, live, so Music+clock and Off read as
 * the clock and not as a play time (music_note()). Not selectable. */
#define MUSIC_NOTE_ROW0 5u
_Static_assert(1u + MUSIC_ROWS == MUSIC_NOTE_ROW0 && MUSIC_NOTE_ROW0 + 3u == ROWS_S && MUSIC_NOTE_ROW0 + 2u == ROWS_L,
               "the preview under Back and the four options, to the last row");
#define MENU_PLAY 0x07E0u   /* the play icon's green, the dashboard's (display.c's COL_ICON_PLAY) */
static bool music_band_line(uint8_t line) { return line == (large() ? 1u : 2u); }
/* Battery's note under the choice: from row 5 in both faces, under Icon
 * only's row 4, a grey rule over its first line in place of the gap (JD,
 * 10-27); Small's three lines, Large's two. */
#define BATT_NOTE_ROW0 5u
_Static_assert(sizeof batt_rows == BATT_NOTE_ROW0 && BATT_NOTE_ROW0 + 3u == ROWS_S && BATT_NOTE_ROW0 + 2u == ROWS_L,
               "the note under the choice, to the last row");
/* P4 (JD, 10-25): the choice previews each readout as the dashboard shows it
 * on battery, and a note under it says why the hours don't show yet. Read
 * live: the rows' signatures follow the text (row_sig), so a change repaints
 * them without anything stored. */
static bool batt_hours_ready(const env_batt_t *b);
/* The readout's class: the hours ready, the level unknown ("--"), the level
 * 0 on battery ("Low"). The Battery page repaints its rows whole when it
 * changes: "3%" and "--" hash to one signature (the 10-31 audit, F-038), and
 * the hours' readiness alone missed that. */
static uint8_t batt_class(const env_batt_t *b) {
    return (uint8_t)((batt_hours_ready(b) ? 1u : 0u) | (b->pct > 100u ? 2u : 0u) | (b->pct == 0u && b->on_battery ? 4u : 0u));
}
static bool batt_hours_ready(const env_batt_t *b) {
    return b->on_battery && b->avg_minutes >= 60u && b->left_min != 0xFFFFu;
}
static const char *batt_preview(uint8_t view, char *buf) {   /* buf: BATT_TEXT_MAX + 1 at least */
    env_batt_t b;
    if (view == BATT_VIEW_ICON) return "";   /* the dashboard's text slot left clear: nothing to preview */
    env_batt_facts(&b);
    if (b.pct > 100u) return "--";
    if (b.pct == 0u && b.on_battery) return "Low";
    if (view == BATT_VIEW_HOURS && !batt_hours_ready(&b)) return "--";
    if (view == BATT_VIEW_BOTH && !batt_hours_ready(&b)) {   /* the level, and the hours to come: "85% --" */
        snprintf(buf, BATT_TEXT_MAX + 1u, "%u%% --", (unsigned)b.pct);
        return buf;
    }
    batt_level_text(buf, b.pct, b.on_battery, b.left_min, b.avg_minutes >= 60u, view);
    return buf;
}
static void batt_note(uint8_t line, char *buf, size_t n) {
    env_batt_t b;
    env_batt_facts(&b);
    buf[0] = '\0';
    if (batt_hours_ready(&b) || line > 2u) return;
    /* On battery at the cut (Low) or with no level, the previews say so, and
     * no wait will bring the hours (codex). */
    if (b.on_battery && (b.pct == 0u || b.pct > 100u)) return;
    if (b.avg_minutes < 60u) {
        static const char *const warm[2] = {"Hours show after an", "hour on battery:"};
        unsigned                 left    = 60u - b.avg_minutes;
        if (large()) {   /* two lines (10-30): "Hours in 60 min" is Large's 15 */
            if (line == 0u) snprintf(buf, n, "Hours in %u min", left);
            else if (line == 1u) snprintf(buf, n, "on battery.");
        } else if (line < 2u) snprintf(buf, n, "%s", warm[line]);
        else snprintf(buf, n, "%u min to go.", left);
    } else if (!b.on_battery && line < 2u) {
        static const char *const off[2] = {"Hours show only", "on battery."};
        snprintf(buf, n, "%s", off[line]);
    }
}
/* P3: the top level's Connection value by link code (0 USB, 1 2.4G, 2-4 BT
 * 1-3), and the current slot's link in six cells by ENV_LINK_* state. */
static const char *const link_names[5] = {"USB", "2.4G", "BT 1", "BT 2", "BT 3"};
static const char *const link_words[5] = {"", "Trying", "Pair", "Linked", "Failed"};
/* The current slot's icon in its check box's cells, by the same state (JD,
 * 10-25: "a green checkmark beside Linked ... red x in a circle for
 * Failed"; the box stays, green): idle, linking, advertising, linked,
 * failed. Its colour, fixed; RGB565. The box is green, as on every page. */
static const char *const link_icons[5]   = {MT_CHECK_BOX, MT_I_WAIT, MT_I_CONN, MT_CHECK_BOX, MT_I_FAIL};
static const uint16_t    link_colour[5]  = {MENU_SAVED, 0x9492u /* #909090 */, 0x3CFFu /* #3C9CFF */, MENU_SAVED,
                                            0xFACBu /* #FF5A5A */};
static const char *const slot_names[3] = {"Bluetooth 1", "Bluetooth 2", "Bluetooth 3"};
/* Pair a device's row, by the slot it pairs (JD, 10-25: "Pair (a )device to
 * BT N"; with the "a" it's 21 cells). */
static const char *const pair_labels[3] = {"Pair device to BT 1", "Pair device to BT 2", "Pair device to BT 3"};
/* Large's (the mock-up's W_LABEL). */
static const char *const slot_names_l[3]  = {"BT 1", "BT 2", "BT 3"};
static const char *const pair_labels_l[3] = {"Pair to BT 1", "Pair to BT 2", "Pair to BT 3"};
/* Help's topics in the face's wrap (gen_menu_text.py). */
static const char *help_title(uint8_t t) { return (large() ? menu_help_titles_l : menu_help_titles)[t]; }
static const char *help_line(uint8_t t, uint8_t i) {
    return large() ? menu_help_lines_l[menu_help_start_l[t] + i] : menu_help_lines[menu_help_start[t] + i];
}

/* The live effect uses speed as its second colour (Alphas/Mods): Lighting's
 * row and editor are Second color then, not Speed (P1b). */
static bool two_tone(void) {
    env_rgb_t c;
    env_rgb_get(&c);
    return env_effect_two_tone(c.mode);
}

static const char *label_of(uint8_t node) {
    if (large()) {   /* Large's shorter words (the mock-up's W_LABEL; Connection's always needed with its value) */
        switch (node) {
            case N_RESET:    return "Reset counts";
            case N_EFFECT:   return "FX";
            case N_DEFAULTS: return "Defaults";
            case N_CONN:     return "Link";
            case N_LOCKS:    return "Lock LEDs";
            case N_PSAVE:    return "Save here";
            case N_BV0:      return "%";       /* as the top level's value: "Percent" and "18% <1h" don't fit 13 */
            case N_BV1:      return "Hours";
            case N_SPEED:
                if (two_tone()) return "2nd color";
                break;
            default: break;
        }
        if (node >= N_BT0 && node <= N_BT2) return slot_names_l[node - N_BT0];
    }
    switch (node) {
        case N_POWER:  return "Power";
        case N_CLOCK:  return "Clock";
        case N_BATT:   return "Battery";   /* P4 */
        case N_DIAG:   return "Diagnostics";
        case N_HELP:   return "Help";
        case N_ABOUT:  return "System info";   /* 10-28: in Diagnostics (11 of Large's 15) */
        case N_EXIT:   return "Exit";
        case N_HEALTH: return "Health page";
        case N_RESET:  return "Reset counters";
        case N_BACK:   return MT_TRI_L " Back";   /* JD, 10-24: ◀ for ‹ */
        case N_LIGHT:  return "Lighting";
        case N_SCREEN: return "Screen";
        case N_EFFECT: return "Effect";
        case N_BRIGHT: return "Brightness";
        case N_HUE:    return "Hue";
        case N_SAT:    return "Saturation";
        case N_SPEED:  return two_tone() ? "Second color" : "Speed";   /* Alphas/Mods' speed is its second colour */
        case N_LIGHTS: return "Lights";
        case N_BOOT:   return "Bootloader";
        case N_DEFAULTS: return "Reset settings";   /* 10-27 */
#ifdef MENU_PROBE
        case N_PROBE:  return "Floor probe";        /* 11-04, dev */
#endif
        case N_IND:    return "Indicators";
        case N_CONN:   return "Connection";
        case N_LOCKS:  return "Lock lights";
        case N_CHGL:   return "Charging";   /* the mockup's row; its editor's title is "Charging light" */
        case N_PROFILES: return "Profiles";   /* P5b; a slot's row is its name (row_text) */
        case N_PLOAD:  return "Load";
        case N_PSAVE:  return "Save current here";
        case N_PDELETE: return "Delete";
        case N_PRENAME: return "Rename";   /* P5c */
        case N_PNEW:   return "+ Save new";   /* P5d: the `+` in the check box's cells, the names' column */
        case N_FONT:   return "Font";         /* 10-28 */
        case N_MUSIC:  return "Music";        /* 12-07 */
        case N_ORIENT: return "Orientation";  /* 12-10; Large's is "Screen" (row_text()): its 15 columns */
        case N_MORE:   return "More info";    /* P1d */
        default: break;
    }
    if (node >= N_BT0 && node <= N_BT2) return slot_names[node - N_BT0];
    if (node == N_TOPIC0) return help_title(0);
    if (node >= N_POW0 && node <= N_POW3) return power_full[node - N_POW0];
    if (clk_row(node) >= 0) return clock_full[clk_row(node)];
    if (bv_row(node) >= 0) return batt_full[bv_row(node)];
    return "";
}

/* The top level's icons (JD, 10-24, the icon picker): one cell and a space,
 * or two cells whose last five columns are blank, so every label starts at
 * cell 2. */
static const char *icon_of(uint8_t node) {
    switch (node) {
        case N_POWER: return MT_I_POWER " ";
        case N_CLOCK: return MT_I_CLOCK;
        case N_DIAG:  return MT_I_DIAG " ";
        case N_HELP:  return MT_I_HELP;

        case N_EXIT:  return MT_I_EXIT " ";
        case N_LIGHT: return MT_I_LIGHT " ";   /* P1b */
        case N_SCREEN: return MT_I_SCREEN;
        case N_DEFAULTS: return MT_I_RESET " ";   /* 10-27: the circle arrow (JD: "arrow-rotate-left") */
        case N_IND:   return MT_I_IND;    /* P2a: the sun (JD's pick) */
        case N_CONN:  return MT_I_CONN;   /* Bluetooth */
        case N_BATT:  return MT_I_BATT " ";   /* P4: a vertical battery */
        case N_PROFILES: return MT_I_PROF " ";   /* P5b: the folder */
        case N_PLOAD:  return MT_I_LOAD;         /* a profile's actions (JD, 10-26) */
        case N_PSAVE:  return MT_I_SAVE;
        case N_PRENAME: return MT_I_RENAME " ";
        case N_PDELETE: return MT_I_DELETE;
        case N_FONT:   return MT_I_FONT;   /* 10-28: a large A and a small one */
        case N_MUSIC:  return MT_I_MUSIC;  /* 12-07: a pair of notes */
        /* 12-07: N_BOOT has none, in Diagnostics with the other rows (its
         * page's title takes Diagnostics' chip, as System info's) */
        default:      return NULL;
    }
}

/* --- The palette ------------------------------------------------------------- */
/* Const on every build since the settings profiles (10-25): dev's live copy
 * (op 27 sub 13, menu_tune.py) gave its 14 B of RAM to them. JD: "I probably
 * don't need live colour tuning anymore." */
static const uint16_t pal[MP_N] = {MENU_LIT, MENU_DIM, MENU_LEAVE, MENU_WHITE, MENU_GREY, MENU_TRACK, MENU_CURSOR};
uint16_t menu_color(uint8_t i) { return i < MP_N ? pal[i] : 0; }

/* --- State ------------------------------------------------------------------ */

typedef struct { uint8_t node, cursor, top; } frame_t;
static frame_t  stack[4];   /* P5b: the top level, Profiles, a slot's page, its confirm */
static uint8_t  depth;
static uint8_t  model_power, model_clock;   /* the latched model (external changes: Fn+B, Fn+C) */
static uint8_t  model_music;                /* 12-07: the Music setting's, latched as the clock's (Fn+M) */
static uint8_t  title_id;                   /* the latched title: a screen's, a flash's or the hint */
static uint8_t  flash_id;                   /* 0 none */
static uint16_t flash_t0;                   /* 16-bit ms */
static uint8_t  confirm_page;               /* Reset counters: 0 the question, 1 done */
/* Page-scoped: About's snapshot, frozen while it shows, or the Clock list's
 * time, read once an RTC second (clock_now()), or whether the Battery page's
 * hours were ready at its last look. They never show together, and each is
 * taken as its page opens. */
static union {
    env_about_t snap;
    struct {
        env_time_t t;
        uint16_t   tick;   /* env_rtc_tick() at the read */
        uint8_t    have;   /* not bools: About's bytes would be no bool's */
        uint8_t    st;     /* CK_* */
    } clk;
    char name[PROF_NAME];   /* P5c: Rename's name, NUL-padded, its length strnlen()'s */
    uint8_t batt_class;     /* batt_class() last seen, for menu_tick() */
    struct {                /* 11-04, dev: the Floor probe's */
        uint8_t colour;     /* 0 red, 1 green, 2 blue */
        uint8_t ticks;      /* the byte every LED gets on that colour (devprobe: its pulse width in ticks) */
        uint8_t colour2;    /* the right half's, under Split */
        uint8_t ticks2;
        uint8_t split;      /* 1: the left half at colour/ticks, the right at colour2/ticks2 (the per-colour gain by eye) */
        uint8_t editing;    /* the row that has the knob, PR_COLOUR..PR_TICKS2; 0 none */
    } pr;
} pg;
enum { CK_OK = 1, CK_JUMP = 2 };   /* set; a read that wasn't the last's time on, for menu_tick() */
#define CLOCK_EXAMPLES 5u          /* the Clock page's rows 1-5 (Off has none) */
_Static_assert(1 + CLOCK_ROWS <= ROWS_L, "the Clock page is one screen in both faces (Large's at the limit, 7 of 7): its examples are slots S_ROW0 + 1-5");
_Static_assert(sizeof pg == sizeof(env_about_t), "the Clock's time and Rename's name share About's 12 B");
static uint32_t ft_last;                    /* P1b: the editor's last turn, ms (32-bit: the backstop is 180 s) */
/* P5b: the profiles as the rows show them. Each row read the store itself
 * at every scan, a crc or two a time: 1.8 ms a pass more on the top level
 * with a profile active (the board, 10-26). Read once a pass, it still cost
 * 0.55 ms a pass with every slot empty: this core's main loop has a few MHz
 * under the row ISR. So it's read at most every 128 ms, and at once after a
 * click or a host's write; a key's load or a live change shows within the
 * 128 ms. pfs (P5d's eight slots): bits 0-7 the valid slots, 8-11 the
 * active one (15 none), 12 its `*`. pfs_flags: PFS_STALE, PFS_FAILED
 * (prof_write_failed() at the last tick, so its rise says so) and, bits
 * 2-7, the 128 ms tick of the last read. A row's first need after it's
 * stale reads it afresh, so nothing is read on pages without these rows. */
enum { PFS_STALE = 1, PFS_FAILED = 2, PFS_TICKS = 0xFC };
static uint16_t pfs;
static uint8_t  pfs_flags = PFS_STALE;
static uint8_t  pslot;                      /* P5d: the open slot page's slot (the stack holds one at most) */
/* P5e: what the preview shows: a slot (its preview's edit open, or the
 * live settings already that slot's after a Load), PV_LIVE the live
 * settings, PV_HELD the live settings since an external write rolled the
 * preview back, until the knob moves (the write would hide under it). */
enum { PV_HELD = 0xFE, PV_LIVE = 0xFF };
static uint8_t  pv = PV_LIVE;
static bool     ft_have;                    /* a turn in this editor yet */
static uint8_t  model_link, model_pf;       /* P3: env_link() and env_bt_pair_facts(), latched as the model */

static frame_t *cur(void) { return &stack[depth - 1]; }

/* P3's link, from the latch. */
static uint8_t link_slot(void) { return (uint8_t)((model_link >> 2) & 3u); }
static uint8_t link_state(void) { return (uint8_t)((model_link >> 4) & 7u); }
static bool    on_bt(void) { return (model_link & 3u) == ENV_LINK_BT; }
static uint8_t link_code(void) {   /* the top level's value: link_names[] */
    uint8_t tr = model_link & 3u;
    return tr == ENV_LINK_BT ? (uint8_t)(2u + (link_slot() > 2u ? 2u : link_slot())) : tr == ENV_LINK_24G ? 1u : 0u;
}
/* The Pairing page's phase (the design's order): the latch and its slot.
 * Unsure: advertising as far as the driver knows (its optimistic PAIRING),
 * but the module never confirmed and nothing is being resent: a lost 5B 31
 * looks the same as a module that never started (codex), so it can still be
 * stopped. */
enum { PP_START = 0, PP_OPEN, PP_DONE, PP_ENDED, PP_FAILED, PP_UNSURE };
static uint8_t pair_phase(uint8_t slot) {
    if (!on_bt() || link_slot() != slot) return PP_ENDED;
    if (model_pf & ENV_PF_WAITING) return PP_START;
    uint8_t st = link_state();
    if (model_pf & ENV_PF_CONFIRMED) return st == ENV_LINK_PAIRING ? PP_OPEN : st == ENV_LINK_CONNECTED ? PP_DONE : PP_ENDED;
    if (model_pf & ENV_PF_RETRYING) return PP_START;
    return st == ENV_LINK_PAIRING ? PP_UNSURE : PP_FAILED;
}
static bool pair_stoppable(uint8_t phase) { return phase == PP_START || phase == PP_OPEN || phase == PP_UNSURE; }

static const uint8_t *rows_of(uint8_t node, uint8_t *n) {
    switch (node) {
        case N_TOP:   *n = sizeof top_rows;   return top_rows;
        case N_DIAG:  *n = sizeof diag_rows;  return diag_rows;
        case N_HELP:  *n = sizeof help_rows;  return help_rows;
        case N_POWER: *n = sizeof power_rows; return power_rows;
        case N_CLOCK: *n = sizeof clock_rows; return clock_rows;
        case N_BATT:  *n = sizeof batt_rows;  return batt_rows;
        case N_LIGHT: *n = sizeof light_rows; return light_rows;
        case N_IND:   *n = sizeof ind_rows;   return ind_rows;
        case N_CONN:  *n = sizeof conn_rows;  return conn_rows;
        case N_PSLOT: *n = sizeof pslot_rows; return pslot_rows;   /* P5b; Profiles' own: row_count(), row_node() */
        default:      *n = 0;                 return 0;
    }
}
/* P1b's choices list their options from the effect table: a list's or a
 * choice's row count, and row i's node (an option's index in *val). An
 * option's index is 4 bits of its signature: at most 15 effects. */
static uint8_t effects(void) {
    uint8_t n = env_effects();
    return n > 15 ? 15 : n;
}
static uint8_t pfs_saved(void);
static uint8_t pfs_nth(uint8_t k);
#ifdef MENU_PROBE
enum { PR_COLOUR = 1, PR_TICKS, PR_COLOUR2, PR_TICKS2, PR_SPLIT, PR_ROWS };
static const char *const pr_labels[PR_ROWS] = {"", "Color", "Ticks", "Color R", "Ticks R", "Split"};   /* the screen's American, as the other labels */
static const char *const pr_colours[3]      = {"Red", "Green", "Blue"};
static void pr_leave(void);   /* with the page's other functions, before activate() */
#endif
static uint8_t row_count(uint8_t node) {
#ifdef MENU_PROBE
    if (node == N_PROBE) return PR_ROWS;
#endif
    if (node == N_EFFECT) return (uint8_t)(1u + effects());
    if (node == N_LIGHTS) return 3;
    if (node == N_PROFILES) return (uint8_t)(2u + pfs_saved());   /* P5d: Back, the saved slots, Save new */
    if (node == N_FONT) return 4;   /* Back, 8px, 10px, 10px bold */
    if (node == N_MUSIC) return (uint8_t)(1u + MUSIC_ROWS);   /* 12-07: Back and the four */
    uint8_t n;
    (void)rows_of(node, &n);
    return n;
}
static uint8_t row_node(uint8_t node, uint8_t i, uint8_t *val) {
    *val = 0;
    if (node == N_EFFECT || node == N_LIGHTS) {
        if (!i) return N_BACK;
        *val = (uint8_t)(i - 1u);
        return node == N_EFFECT ? N_EFFOPT : N_LTSOPT;
    }
    if (node == N_MUSIC) {   /* 12-07: an option's value in val, PLAYBACK_MUSIC_* (the page's order) */
        if (!i) return N_BACK;
        *val = (uint8_t)(i - 1u);
        return i <= MUSIC_ROWS ? N_MOPT : N_NONE;
    }
    if (node == N_FONT) {   /* 10-28: an option's face in val, ENV_FONT_* (font_opt[]'s order) */
        if (!i) return N_BACK;
        if (i > 3u) return N_NONE;
        *val = font_opt[i - 1u];
        return N_FOPT;
    }
#ifdef MENU_PROBE
    if (node == N_PROBE) {
        if (!i) return N_BACK;
        *val = i;
        return i < PR_ROWS ? N_PROW : N_NONE;
    }
#endif
    if (node == N_PROFILES) {   /* P5d: row i the (i - 1)th saved slot, its slot in val; then Save new */
        if (!i) return N_BACK;
        uint8_t s = pfs_nth((uint8_t)(i - 1u));
        if (s < PROF_SLOTS) {
            *val = s;
            return N_PSLOT;
        }
        return i == 1u + pfs_saved() ? N_PNEW : N_NONE;
    }
    uint8_t        n;
    const uint8_t *r = rows_of(node, &n);
    return r && i < n ? r[i] : N_NONE;
}
static uint8_t row_index(uint8_t list, uint8_t node) {
    for (uint8_t i = 0, v; i < row_count(list); i++)
        if (row_node(list, i, &v) == node) return i;
    return 0;
}
static bool is_topic(uint8_t node) { return node == N_TOPIC0; }
static bool is_list(uint8_t node) {
    return node == N_TOP || node == N_DIAG || node == N_HELP || node == N_LIGHT || node == N_IND || node == N_CONN ||
           node == N_PROFILES || is_pslot(node) || node == N_PROBE;
}
static bool is_bt_screen(uint8_t node) { return node == N_CONN || node == N_PAIRING; }   /* P3: on BT only */
/* P1b's previewing choices; and (10-28) Font, whose preview waits for the
 * knob's rest (menu_tick()), each one a re-layout of the whole menu. */
static bool is_preview(uint8_t node) { return node == N_EFFECT || node == N_LIGHTS || node == N_FONT; }
static bool is_choice(uint8_t node) {
    return node == N_POWER || node == N_CLOCK || node == N_BATT || node == N_FONT || node == N_MUSIC || is_preview(node);
}
static bool is_option(uint8_t node) {   /* a row a check box marks: a choice's option, or a slot (P3; P5b's) */
    return (node >= N_POW0 && node <= N_CLK3) || node == N_EFFOPT || node == N_LTSOPT || (node >= N_BT0 && node <= N_BT2) ||
           bv_row(node) >= 0 || node == N_CLK4 || node == N_CLK5 || is_pslot(node) || node == N_FOPT || node == N_MOPT;
}
static bool is_ind_editor(uint8_t node) { return node == N_LOCKS || node == N_CHGL; }   /* P2a */
static bool is_editor(uint8_t node) { return node == N_SCREEN || (node >= N_BRIGHT && node <= N_SPEED) || is_ind_editor(node); }
static bool is_confirm(uint8_t node) {   /* the confirm geometry's pages */
    return node == N_RESET || node == N_BOOT || node == N_CONNINFO || node == N_PAIRING || node == N_PSAVE ||
           node == N_PDELETE || node == N_PRENAME || node == N_DEFAULTS;
}
static bool is_prof_screen(uint8_t node) {   /* P5b: a host restore pops these */
    return node == N_PROFILES || is_pslot(node) || node == N_PSAVE || node == N_PDELETE || node == N_PRENAME;
}
static bool is_hue_editor(uint8_t node) { return node == N_HUE || (node == N_SPEED && two_tone()); }
static uint8_t field_of(uint8_t node) {
    switch (node) {
        case N_EFFECT: return ME_MODE;
        case N_BRIGHT: return ME_VAL;
        case N_HUE:    return ME_HUE;
        case N_SAT:    return ME_SAT;
        case N_SPEED:  return ME_SPEED;
        case N_LIGHTS: return ME_ENABLE;
        case N_SCREEN: return ME_LCD;
        case N_LOCKS:  return ME_LOCKS;
        case N_CHGL:   return ME_CHG;
        case N_FONT:   return ME_FONT;   /* 10-28 */
        default:       return ME_NONE;
    }
}
static int8_t effect_index(uint8_t mode) {
    for (uint8_t i = 0; i < effects(); i++)
        if (env_effect_mode(i) == mode) return (int8_t)i;
    return -1;
}
/* An option's value: the effect's mode, or Lights' enable. */
static uint8_t option_value(uint8_t node, uint8_t val) { return node == N_EFFOPT ? env_effect_mode(val) : val; }
static uint8_t topic_lines(uint8_t node) {
    uint8_t        t  = (uint8_t)(node - N_TOPIC0);
    const uint8_t *st = large() ? menu_help_start_l : menu_help_start;
    return (uint8_t)(st[t + 1] - st[t]);
}
#define ABOUT_LINES 8u   /* Small's eight rows; Large's seven scroll */
#define MORE_LINES  (2u * ROWS)   /* P1d: More info's two screens, the credits' and the QR code's */
/* The pages that scroll by a screen: Help's topics, About and More info; and
 * their lines. */
static bool is_page(uint8_t node) { return is_topic(node) || node == N_ABOUT || node == N_MORE; }
static uint8_t page_lines(uint8_t node) {
    return node == N_ABOUT ? ABOUT_LINES : node == N_MORE ? MORE_LINES : topic_lines(node);
}
/* A choice's saved option, by its row (1-4; a previewing choice's from the
 * edit's snapshot, not the live preview; 0, Back, for an effect the table
 * doesn't list). */
static uint8_t saved_row(uint8_t node) {
    if (node == N_POWER) return (uint8_t)(1u + (model_power & 3u));
    if (node == N_EFFECT) return (uint8_t)(effect_index(me_saved()) + 1);
    if (node == N_LIGHTS) return me_saved() ? 2u : 1u;
    if (node == N_BATT) return env_batt_view();   /* P4: a view's row is its value, 1-3 */
    if (node == N_MUSIC) return (uint8_t)(1u + model_music % MUSIC_ROWS);   /* 12-07: the latch's */
    if (node == N_FONT)   /* 10-28: the saved face's row (me_saved(): never the preview's) */
        for (uint8_t i = 0; i < 3u; i++)
            if (font_opt[i] == me_saved()) return (uint8_t)(1u + i);
    for (uint8_t i = 0; i < CLOCK_ROWS; i++)
        if (clock_enum[i] == model_clock) return (uint8_t)(1u + i);
    return 1;
}

/* --- Titles ------------------------------------------------------------------ */
enum { T_TOP = 1, T_POWER, T_CLOCK, T_DIAG, T_HELP, T_ABOUT, T_TOPIC0, T_RESET = T_TOPIC0 + 4,
       T_SAVED = 16, T_CANCELLED, T_RESET_DONE, T_HINT, T_HINT_BACK,
       T_LIGHT, T_SCREEN, T_EFFECT, T_BRIGHT, T_HUE, T_SAT, T_SPEED, T_SECOND, T_LIGHTS,   /* 21-29: P1b */
       T_BOOT, T_BOOT_BUSY,                                                                 /* 30-31 */
       T_IND, T_CONN, T_LOCKS, T_CHGL,                                                      /* 32-35: P2a */
       T_PAIRING, T_NOW_BT1, T_NOW_BT2, T_NOW_BT3,                                          /* 36-39: P3 */
       T_ALREADY_BT1, T_ALREADY_BT2, T_ALREADY_BT3, T_PAIR_STOPPED,                         /* 40-43 */
       T_BATT,                                                                              /* 44: P4 */
       T_PROFILES, T_PSLOT0, T_PSAVE = T_PSLOT0 + PROF_SLOTS, T_PDELETE,                    /* 45-55: P5b; a slot's page's title is its name */
       T_LOADED, T_LOADED_NOFX, T_DELETED, T_PBUSY, T_SAVE_FAILED,                          /* 56-60 */
       T_PFULL,                                                                             /* 61: P5d */
       T_PRENAME, T_RENAMED,                                                                /* 62-63: P5c */
       T_DEFAULTS, T_DEFAULTS_DONE,                                                         /* 64-65: Reset settings (10-27) */
       T_PROBE,                                                                             /* 66: dev's Floor probe (11-04; the Write test's five, 66-70, until then) */
       T_FONT,                                                                              /* 67: 10-28 (71 until 11-04) */
       T_MORE,                                                                              /* 68: P1d, More info (72 until 11-04) */
       T_MUSIC };                                                                           /* 69: 12-07 */
_Static_assert(T_RESET == 11, "the title ids: the design's table");

static uint8_t screen_title(void) {
    uint8_t n = cur()->node;
    switch (n) {
        case N_TOP:   return T_TOP;
        case N_POWER: return T_POWER;
        case N_CLOCK: return T_CLOCK;
        case N_DIAG:  return T_DIAG;
        case N_HELP:  return T_HELP;
        case N_ABOUT: return T_ABOUT;
        case N_RESET: return T_RESET;
        case N_LIGHT:  return T_LIGHT;
        case N_SCREEN: return T_SCREEN;
        case N_EFFECT: return T_EFFECT;
        case N_BRIGHT: return T_BRIGHT;
        case N_HUE:    return T_HUE;
        case N_SAT:    return T_SAT;
        case N_SPEED:  return two_tone() ? T_SECOND : T_SPEED;
        case N_LIGHTS: return T_LIGHTS;
        case N_BOOT:   return T_BOOT;
        case N_DEFAULTS: return T_DEFAULTS;
#ifdef MENU_PROBE
        case N_PROBE:  return T_PROBE;
#endif
        case N_IND:    return T_IND;
        case N_CONN:
        case N_CONNINFO: return T_CONN;
        case N_LOCKS:  return T_LOCKS;
        case N_CHGL:   return T_CHGL;
        case N_PAIRING:  return T_PAIRING;
        case N_BATT:   return T_BATT;
        case N_PROFILES: return T_PROFILES;   /* P5b */
        case N_PSAVE:  return T_PSAVE;
        case N_PDELETE: return T_PDELETE;
        case N_PRENAME: return T_PRENAME;
        case N_FONT:   return T_FONT;
        case N_MUSIC:  return T_MUSIC;
        case N_MORE:   return T_MORE;
        default:      return is_topic(n)   ? (uint8_t)(T_TOPIC0 + (n - N_TOPIC0))
                             : is_pslot(n) ? (uint8_t)(T_PSLOT0 + pslot)
                                           : T_TOP;
    }
}
static const char *title_text(uint8_t id) {
    if (large()) {   /* Large's shorter words (the mock-up's W_TITLE) */
        switch (id) {
            case T_RESET:       return "Reset counts";
            case T_HINT:        return "Turn + Click";
            case T_CHGL:        return "Charging";
            case T_PDELETE:     return "Delete";
            case T_LOADED_NOFX: return "Loaded, no FX";
            case T_PFULL:       return "Full: delete 1";
            case T_PRENAME:     return "Rename";
            case T_DEFAULTS:    return "Defaults";
            default: break;
        }
    }
    switch (id) {
        case T_TOP:        return "Configuration";
        case T_POWER:      return "Power";
        case T_CLOCK:      return "Clock";
        case T_DIAG:       return "Diagnostics";
        case T_HELP:       return "Help";
        case T_ABOUT:      return "System info";
        case T_RESET:      return "Reset counters";
        case T_SAVED:      return "Saved";
        case T_CANCELLED:  return "Cancelled";
        case T_RESET_DONE: return "Counters reset";
        case T_HINT:       return "Turn + Click Knob";
        case T_HINT_BACK:  return "Hold to Go Back";   /* JD, 10-24: the hold isn't obvious */
        case T_LIGHT:      return "Lighting";
        case T_SCREEN:     return "Screen";
        case T_EFFECT:     return "Effect";
        case T_BRIGHT:     return "Brightness";
        case T_HUE:        return "Hue";
        case T_SAT:        return "Saturation";
        case T_SPEED:      return "Speed";
        case T_SECOND:     return "Second color";
        case T_LIGHTS:     return "Lights";
        case T_BOOT:       return "Bootloader";
        case T_BOOT_BUSY:  return "Try again";   /* a key's release didn't go over the radio */
        case T_IND:        return "Indicators";
        case T_CONN:       return "Connection";
        case T_LOCKS:      return "Lock lights";
        case T_CHGL:       return "Charging light";
        case T_PAIRING:    return "Pairing";
        case T_NOW_BT1:    return "Now on BT 1";
        case T_NOW_BT2:    return "Now on BT 2";
        case T_NOW_BT3:    return "Now on BT 3";
        case T_ALREADY_BT1: return "Already on BT 1";
        case T_ALREADY_BT2: return "Already on BT 2";
        case T_ALREADY_BT3: return "Already on BT 3";
        case T_PAIR_STOPPED: return "Pairing stopped";
        case T_BATT:       return "Battery";
        /* P5b's; the words wait for JD's text pass (MENU-TEXT.md) */
        case T_PROFILES:   return "Profiles";
        case T_PSAVE:      return "Save profile";
        case T_PDELETE:    return "Delete profile";
        case T_LOADED:     return "Loaded";
        case T_LOADED_NOFX: return "Loaded w/o effect";   /* its effect isn't in this build */
        case T_DELETED:    return "Deleted";
        case T_PBUSY:      return "Busy, try again";      /* a recovery, or a host restore open */
        case T_SAVE_FAILED: return "Save failed";         /* a write failed: none more until a reboot */
        case T_PFULL:      return "Full: delete one";     /* P5d: Save new, every slot saved */
        case T_PRENAME:    return "Rename profile";       /* P5c */
        case T_RENAMED:    return "Renamed";
        case T_DEFAULTS:   return "Reset settings";       /* 10-27 */
        case T_DEFAULTS_DONE: return "Settings reset";
        case T_FONT:       return "Font";                 /* 10-28 */
        case T_MORE:       return "More info";            /* P1d */
        case T_MUSIC:      return "Music";                /* 12-07 */
#ifdef MENU_PROBE
        case T_PROBE:      return "Floor probe";          /* 11-04, dev */
#endif
        default: break;
    }
    if (id >= T_TOPIC0 && id < T_TOPIC0 + MENU_HELP_TOPICS) return help_title((uint8_t)(id - T_TOPIC0));
    return "";   /* a slot's page: its name, in l_paint() */
}
/* A heading's icon, before its text (JD, 10-24): the wrench on the top level,
 * and a section's own on every screen inside it ("keep the consistency").
 * The flashes and the hints are messages, not headings: none. */
static const char *title_icon(uint8_t id) {
    if (id == T_TOP) return MT_WRENCH " ";   /* it inks all 12 columns: a space */
    if ((id >= T_TOPIC0 && id < T_TOPIC0 + MENU_HELP_TOPICS) || id == T_MORE) return icon_of(N_HELP);
    switch (id) {
        case T_POWER: return icon_of(N_POWER);
        case T_CLOCK: return icon_of(N_CLOCK);
        case T_DIAG:
        case T_RESET: return icon_of(N_DIAG);
        case T_HELP:  return icon_of(N_HELP);
        case T_ABOUT: return icon_of(N_DIAG);   /* 10-28: System info, a Diagnostics page */
        case T_SCREEN: return icon_of(N_SCREEN);
        case T_BOOT:   return icon_of(N_DIAG);   /* 12-07: a Diagnostics page, as System info */
        case T_DEFAULTS: return icon_of(N_DEFAULTS);
#ifdef MENU_PROBE
        case T_PROBE:  return icon_of(N_DIAG);
#endif
        case T_IND:
        case T_LOCKS:
        case T_CHGL:   return icon_of(N_IND);
        case T_CONN:
        case T_PAIRING: return icon_of(N_CONN);
        case T_BATT:   return icon_of(N_BATT);
        case T_FONT:   return icon_of(N_FONT);
        case T_MUSIC:  return icon_of(N_MUSIC);
        default:       return id >= T_LIGHT && id <= T_LIGHTS        ? icon_of(N_LIGHT)
                            : (id >= T_PROFILES && id <= T_PDELETE) || id == T_PRENAME ? icon_of(N_PROFILES)   /* P5b */
                                                                   : "";
    }
}

/* --- About ------------------------------------------------------------------ */

static void about_line(uint8_t line, char *out, size_t sz) {
    static const char *const link_state[5] = {"idle", "linking", "pairing", "connected", "rejected"};
    const bool w = large();   /* Large's words (the mock-up's aboutLine()) */
    switch (line) {
        case 0:
            snprintf(out, sz, w ? "FW %08lx%s" : "Firmware %08lx%s", (unsigned long)env_build_hash(), env_build_dirty() ? "+" : "");
            break;
        case 1:   /* Large: "dev, 0x..." fits 15; a longer flavour drops the comma and the 0x */
            snprintf(out, sz, w && strlen(env_build_flavour()) > 3u ? "%s %08lx" : "%s, 0x%08lx", env_build_flavour(),
                     (unsigned long)env_build_token());
            break;
        case 2: {
            uint32_t m = pg.snap.uptime_s / 60u, d = m / 1440u, h = (m / 60u) % 24u;
            if (d) snprintf(out, sz, "Up %lud %luh %lum", (unsigned long)d, (unsigned long)h, (unsigned long)(m % 60u));
            else   snprintf(out, sz, "Up %luh %lum", (unsigned long)h, (unsigned long)(m % 60u));
            break;
        }
        case 3:
            if (pg.snap.batt_pm == ENV_UNKNOWN) snprintf(out, sz, "Battery -");
            else snprintf(out, sz, "Battery %u.%u%%", pg.snap.batt_pm / 10u, pg.snap.batt_pm % 10u);
            break;
        case 4:
            if (pg.snap.pack_mv == ENV_UNKNOWN) snprintf(out, sz, "Pack -");
            else snprintf(out, sz, "Pack %u mV", pg.snap.pack_mv);
            break;
        case 5:
            if (pg.snap.left_min == ENV_UNKNOWN) snprintf(out, sz, "Left -");
            else snprintf(out, sz, w ? "Left: %uh" : "Left %uh of use", pg.snap.left_min / 60u);
            break;
        case 6:
            snprintf(out, sz, "Mode %s", (w ? power_short : power_full)[pg.snap.mode & 3u]);
            break;
        default: {
            uint8_t tr = pg.snap.link & 3u, slot = (pg.snap.link >> 2) & 3u, st = (pg.snap.link >> 4) & 7u;
            const char *s = st < 5 ? link_state[st] : "?", *lk = w ? "" : "Link ";
            if (tr == ENV_LINK_USB) snprintf(out, sz, "Link USB");
            else if (tr == ENV_LINK_24G) snprintf(out, sz, "%s2.4G %s", lk, s);
            else snprintf(out, sz, "%sBT %u %s", lk, (unsigned)(slot + 1u), s);
            break;
        }
    }
}

/* --- P5c: Rename's capture --------------------------------------------------- */

/* rn: the capture's state in bits 0-1 (plans/SETTINGS-PROFILES-PLAN.md,
 * "Rename"); the keys menu_key() took, for menu_tick(): Enter, Esc, an
 * edit of the name. 1 B. */
enum { RN_OFF = 0, RN_WAIT = 1, RN_CAPTURE = 2, RN_DRAIN = 3, RN_STATE = 3, RN_ENTER = 4, RN_ESC = 8, RN_EDITED = 16 };
static uint8_t rn;
static void          rename_open(uint8_t slot, uint32_t now);   /* below, with the confirms */
static uint16_t      rename_sig(uint8_t i);
static void          rename_line(uint8_t i, char *out, size_t sz);
static menu_result_t rename_commit(uint32_t now);

/* A key's character: US QWERTY's, the board seeing keycodes, not the host's
 * layout. 0: not a character. */
static char key_char(uint16_t kc, bool shift) {
    static const char digits[2][11] = {"1234567890", "!@#$%^&*()"};
    static const char punct[2][13]  = {"-=[]\\\0;'`,./", "_+{}|\0:\"~<>?"};   /* 0x2D-0x38; 0x32 non-US # */
    if (kc >= MENU_KC_A && kc < MENU_KC_A + 26u) return (char)((shift ? 'A' : 'a') + (kc - MENU_KC_A));
    if (kc >= MENU_KC_1 && kc < MENU_KC_1 + 10u) return digits[shift][kc - MENU_KC_1];
    if (kc == MENU_KC_SPACE) return ' ';
    if (kc >= MENU_KC_MINUS && kc < MENU_KC_MINUS + 12u) return punct[shift][kc - MENU_KC_MINUS];
    return 0;
}

bool menu_renaming(void) {
    uint8_t st = rn & RN_STATE;
    return st == RN_WAIT || st == RN_CAPTURE;
}

/* Every key event but the knob's (menu_glue.c's menu_pre_process()). In
 * WAIT nothing is taken: a key held at the open goes on to QMK, up and all.
 * In CAPTURE all of them are: a press is a character, Backspace, Enter or
 * Esc, by the default layer's keycode at its position and Shift read from
 * the matrix; a release is nothing. In DRAIN all of them too, so no release
 * of a key pressed in CAPTURE reaches QMK alone. */
bool menu_key(uint8_t row, uint8_t col, bool pressed, uint32_t now) {
    uint8_t st = rn & RN_STATE;
    if (st == RN_DRAIN) return true;
    if (st != RN_CAPTURE) return false;
    if (!pressed) return true;
    mi_note_input(now);   /* typing is the menu's input here: the idle close waits on it */
    uint16_t kc  = env_default_keycode(row, col);
    size_t   len = strnlen(pg.name, PROF_NAME);
    if (kc == MENU_KC_ENTER || kc == MENU_KC_KP_ENTER) {
        rn |= RN_ENTER;
    } else if (kc == MENU_KC_ESCAPE) {
        rn |= RN_ESC;
    } else if (kc == MENU_KC_BSPC) {
        if (len) {
            pg.name[len - 1u] = '\0';
            rn |= RN_EDITED;
        }
    } else {
        char c = key_char(kc, env_shift_held());
        if (c && len < PROF_NAME) {
            pg.name[len] = c;
            rn |= RN_EDITED;
        }
    }
    return true;
}

/* Each pass, any owner, after the scan's events. The capture ends whenever
 * Rename's page isn't the menu's showing one: a commit, a cancel, the idle
 * close, a loss, a restore's pop. WAIT moves on once the keys are all up and
 * QMK's tapping holds nothing, clearing the one-shots then, so none lands on
 * the first key typed. */
void menu_rename_task(bool showing, uint32_t now) {
    (void)now;
    uint8_t st      = rn & RN_STATE;
    bool    on_page = showing && depth && cur()->node == N_PRENAME;
    if (!on_page && (st == RN_WAIT || st == RN_CAPTURE)) {
        st = st == RN_CAPTURE ? RN_DRAIN : RN_OFF;   /* WAIT took nothing, so nothing to drain */
        rn &= (uint8_t)~(RN_ENTER | RN_ESC | RN_EDITED);
    }
    if ((st == RN_WAIT || (st == RN_DRAIN && on_page)) && env_keys_idle()) {   /* a DRAIN under a reopened page */
        env_clear_oneshots();
        st = RN_CAPTURE;
    } else if (st == RN_DRAIN && env_keys_idle()) {
        st = RN_OFF;
    }
    rn = (uint8_t)((rn & ~RN_STATE) | st);
}

/* --- P5b: the profiles' snapshot ------------------------------------------ */

static uint16_t pfs_get(void) {
    if (pfs_flags & PFS_STALE) {
        uint8_t rec[PROF_REC], a = prof_active_rec(rec), v = prof_valid_mask();
        bool    star = a < PROF_SLOTS && prof_differs(rec);
        pfs        = (uint16_t)(v | ((uint16_t)(a < PROF_SLOTS ? a : 15u) << 8) | (star ? 0x1000u : 0u));
        pfs_flags &= (uint8_t)~PFS_STALE;
    }
    return pfs;
}
_Static_assert(PROF_SLOTS == 8u, "pfs: a byte of valid slots");
static bool    pfs_valid(uint8_t s) { return (pfs_get() >> s) & 1u; }
static uint8_t pfs_active(void) {   /* 0-7, or 0xFF none */
    uint8_t a = (uint8_t)((pfs_get() >> 8) & 15u);
    return a < PROF_SLOTS ? a : 0xFFu;
}
static bool pfs_star(void) { return (pfs_get() & 0x1000u) != 0u; }
/* P5d's list: how many are saved; the kth saved slot (0xFF none); a slot's
 * place among the saved ones before it, so a saved slot's row is 1 + that. */
static uint8_t pfs_saved(void) {
    uint8_t n = 0;
    for (uint8_t v = (uint8_t)pfs_get(); v; v &= (uint8_t)(v - 1u)) n++;
    return n;
}
static uint8_t pfs_nth(uint8_t k) {
    uint8_t v = (uint8_t)pfs_get();
    for (uint8_t s = 0; s < PROF_SLOTS; s++)
        if (((v >> s) & 1u) && !k--) return s;
    return 0xFFu;
}
static uint8_t pfs_rank(uint8_t slot) {
    uint8_t v = (uint8_t)(pfs_get() & ((1u << slot) - 1u)), n = 0;
    for (; v; v &= (uint8_t)(v - 1u)) n++;
    return n;
}
/* P5d: a Profiles frame's cursor on a row and its page the cursor's. The
 * list shrinks when the host deletes (the dev hooks), under the list or
 * under a slot's page or confirm above it (codex, P5d's review: past the
 * end, nothing was selected and a click did nothing; with top left at 8, a
 * blank page). Not Profiles: nothing. */
static void prof_list_fit(frame_t *f) {
    if (f->node != N_PROFILES) return;
    uint8_t n = row_count(N_PROFILES);
    if (f->cursor >= n) f->cursor = (uint8_t)(n - 1u);
    f->top = (uint8_t)(f->cursor / ROWS * ROWS);
}
/* P5e: the preview (JD, 10-26: "preload the profile as the user scrolls
 * over it"): a saved slot's lighting and LCD level, unsaved, in an
 * ME_PROFILE edit (menu_edit.c snapshots and restores the live settings,
 * and holds the RGB flush); PV_LIVE closes it, the live settings back. The
 * `*` reads the live settings, so the snapshot is read afresh. */
static void pv_show(uint8_t slot) {
    if (slot == pv) return;
    if (slot >= PROF_SLOTS) {
        me_cancel();
    } else {
        env_rgb_t base;
        uint8_t   lcd;
        if (me_field() != ME_PROFILE) me_open(ME_PROFILE);
        me_base(&base, &lcd);
        prof_preview(slot, &base, lcd);
    }
    pv = slot;
    pfs_flags |= PFS_STALE;
}

/* --- The list geometry (C8): 0 the title, 1 the separator, 2 the scrollbar,
 * 3-10 the rows. The scrollbar's slot comes before the rows so a page step
 * shows the new position first, then the text flows in (JD, 10-24: it moved
 * only after all the text, a second or two). A row is one slot in half rows
 * (JD: by efficiency). Every text slot's 20 cells are x 4-123 and its 1 px
 * trail x 124; its lead is x 3 for the title and the confirm's lines, and x
 * 0-3 for a list row: the cursor's three columns and its 1 px gap (JD, 10-24:
 * x 0-2 were black, so nothing moved). The title's chunks: the lead and cells
 * 0-9, then cells 10-19 and the trail. A row's: its lead first, alone (the
 * cursor has its own colour: JD, 10-24, it "kinda blends into" a lit icon;
 * one piece, 112 B), then cells 0-9, then cells 10-19 and the trail. */
#define S_TITLE 0
#define S_SEP   1
#define S_BAR   2
#define S_ROW0  3
#define ROW_Y0  (geo()->row_y0)     /* 15; Large's 16 */
#define ROW_H   (geo()->row_h)      /* 14; Large's 16 */
#define TEXT_X  4
#define ROW_LEAD 4
#define HALF_W  60u                 /* ten of Small's cells, seven and a half of Large's: x 64 in both */
#define CHUNK_MAX (HALF_W + 1u)     /* 61: a lead or a trail pixel with them */
#define BAR_X   125
#define BAR_Y0  ROW_Y0
#define BAR_H   ((uint16_t)(ROWS * ROW_H))   /* 112 in both */
#define BITS_MAX 64

/* A row's content: what the slot shows, for its signature and its painter. */
struct row_s { uint8_t kind; uint8_t node; uint8_t val; bool bullet, lit; uint8_t line; };
enum { RK_BLANK = 0, RK_ITEM, RK_TEXT, RK_ABOUT, RK_VALUE, RK_NOTE,   /* RK_NOTE: P4's note under Battery */
       RK_PNOTE,                                                      /* P5b: a slot's summary, node the slot's */
       RK_MORE };                                                     /* P1d: More info's, its line in line */

/* P1b's value rows (Lighting's, and the top level's Screen): which one, for
 * the signature, and the live value, read as it composes (not latched: a
 * value changing between pieces changes the signature, which restarts the
 * slot). */
static int8_t value_which(uint8_t node) {
    switch (node) {
        case N_EFFECT: return 0;
        case N_BRIGHT: return 1;
        case N_HUE:    return 2;
        case N_SAT:    return 3;
        case N_SPEED:  return 4;
        case N_LIGHTS: return 5;
        case N_SCREEN: return 6;
        case N_LOCKS:
        case N_CHGL:   return 7;   /* P2a: the two told apart by the variant bit (row_sig) */
        default:       return -1;
    }
}
static uint8_t live_value(uint8_t node) {
    if (node == N_SCREEN) return env_lcd_level();
    if (node == N_LOCKS) return env_ind_level(ENV_IND_LOCKS);
    if (node == N_CHGL) return env_ind_level(ENV_IND_CHARGING);
    env_rgb_t c;
    env_rgb_get(&c);
    switch (node) {
        case N_EFFECT: return c.mode;
        case N_BRIGHT: return c.v;
        case N_HUE:    return c.h;
        case N_SAT:    return c.s;
        case N_SPEED:  return c.speed;
        default:       return c.enable;
    }
}
/* As the Fn readout writes them (param_overlay.c): percentages with its
 * rounding, the hue in degrees, the second colour as its offset. */
static void fmt_value(uint8_t node, uint8_t v, char *b, size_t n) {
    switch (node) {
        case N_EFFECT: {
            int8_t i = effect_index(v);
            if (i >= 0) snprintf(b, n, "%s", env_effect_name((uint8_t)i));
            else snprintf(b, n, "Mode %u", (unsigned)v);
            break;
        }
        case N_HUE:    snprintf(b, n, "%u", (unsigned)((v * 360u) / 256u)); break;
        case N_LIGHTS: snprintf(b, n, "%s", v ? "On" : "Off"); break;
        case N_SCREEN:
            if (v) snprintf(b, n, "%u%%", (unsigned)((v * 100u + MENU_LCD_MAX / 2u) / MENU_LCD_MAX));
            else snprintf(b, n, "Off");
            break;
        case N_LOCKS:   /* P2a: the level is the percentage */
        case N_CHGL:
            if (v) snprintf(b, n, "%u%%", (unsigned)v);
            else snprintf(b, n, "Off");
            break;
        case N_SPEED:   /* Alphas/Mods' second colour: its offset; otherwise a percentage */
            if (two_tone()) snprintf(b, n, "+%u", (unsigned)((v * 360u) / 256u));
            else snprintf(b, n, "%u%%", (unsigned)((v * 100u + 127u) / 255u));
            break;
        default: snprintf(b, n, "%u%%", (unsigned)((v * 100u + 127u) / 255u)); break;
    }
}

static row_t row_at(uint8_t r) {
    row_t    x = {RK_BLANK, 0, 15, false, false, 0};
    frame_t *f = cur();
    if (is_topic(f->node)) {
        uint8_t i = (uint8_t)(f->top + r);
        if (i < topic_lines(f->node)) { x.kind = RK_TEXT; x.line = i; x.node = f->node; }
        return x;
    }
    if (f->node == N_MORE) {   /* P1d: its two screens, a line a row */
        uint8_t i = (uint8_t)(f->top + r);
        if (i < MORE_LINES) { x.kind = RK_MORE; x.line = i; }
        return x;
    }
    if (f->node == N_ABOUT) {   /* Large's seven rows scroll its eight lines (10-28) */
        uint8_t i = (uint8_t)(f->top + r);
        if (i < ABOUT_LINES) { x.kind = RK_ABOUT; x.line = i; }
        return x;
    }
    uint8_t i = (uint8_t)(f->top + r), val, nr = geo()->note_row0;
    if (f->node == N_BATT && r >= BATT_NOTE_ROW0 && r < ROWS) {   /* P4: the hours' note, under the choice; not selectable */
        x.kind = RK_NOTE;
        x.node = N_BATT;
        x.line = (uint8_t)(r - BATT_NOTE_ROW0);
        return x;
    }
    if (f->node == N_MUSIC && r >= MUSIC_NOTE_ROW0 && r < ROWS) {   /* 12-07: the preview; not selectable */
        x.kind = RK_NOTE;
        x.node = N_MUSIC;
        x.line = (uint8_t)(r - MUSIC_NOTE_ROW0);
        x.val  = (uint8_t)((f->cursor ? f->cursor - 1u : model_music) % MUSIC_ROWS);   /* the cursor's value; Back's, the saved */
        return x;
    }
    if (f->node == N_FONT && r >= nr && r < nr + 2u) {   /* 10-28: what the setting changes, as Battery's note */
        x.kind = RK_NOTE;
        x.node = N_FONT;
        x.line = (uint8_t)(r - nr);
        return x;
    }
    if (is_pslot(f->node) && r >= PSUM_ROW0 && r < PSUM_ROW0 + PSUM_LINES) {   /* P5b: the summary; not selectable */
        x.kind = RK_PNOTE;
        x.node = f->node;
        x.val  = pslot;
        x.line = (uint8_t)(r - PSUM_ROW0);
        return x;
    }
    if (i >= row_count(f->node)) return x;
    x.kind = RK_ITEM;
    x.node = row_node(f->node, i, &val);
    x.lit  = i == f->cursor;
    if (x.node == N_POWER) x.val = model_power & 3u;
    else if (x.node == N_CLOCK) x.val = model_clock < CLOCK_ROWS ? model_clock : 0u;
    else if (x.node == N_BATT) x.val = (uint8_t)((env_batt_view() - 1u) % BATT_VIEWS);   /* P4: only the menu changes it, so no latch */
    else if (x.node == N_MUSIC) x.val = model_music % MUSIC_ROWS;   /* 12-07: the latch's (Fn+M) */
    else if (x.node == N_ORIENT) x.val = env_flipped() ? 1u : 0u;   /* 12-10: the panel's now */
    else if (x.node == N_CONN) x.val = link_code();   /* P3: the link, link_names[] */
    else if (x.node == N_PAIRNOW) x.val = (uint8_t)(link_slot() > 2u ? 2u : link_slot());   /* the slot it pairs */
    else if (x.node >= N_BT0 && x.node <= N_BT2) {   /* the current slot: its check, and its link's word */
        x.bullet = on_bt() && x.node - N_BT0 == link_slot();
        x.val    = x.bullet ? (uint8_t)(link_state() < 5u ? link_state() : 0u) : 0u;
    }
    else if (x.node == N_PROFILES) {   /* P5b: the active slot (15 none) in val, its `*` in line (row_sig's bit 2) */
        uint8_t a = pfs_active();
        x.val  = a < PROF_SLOTS ? a : 15u;
        x.line = a < PROF_SLOTS && pfs_star() ? 1u : 0u;
    } else if (x.node == N_PSLOT) {   /* P5d: a saved slot, its slot in val (row_node()); the active one's check */
        x.val    = val;
        x.bullet = pfs_active() == val;
    } else if (x.node == N_PNEW) x.val = pfs_saved() >= PROF_USER ? 1u : 0u;   /* P5d: 1 every slot saved, greyed */
#ifdef MENU_PROBE
    else if (x.node == N_PROW) {   /* 11-04: its index in val, the colour or the ticks in line, the row's capture in bullet (row_sig) */
        x.val    = val;
        x.line   = val == PR_COLOUR ? pg.pr.colour : val == PR_TICKS ? pg.pr.ticks : val == PR_COLOUR2 ? pg.pr.colour2
                 : val == PR_TICKS2 ? pg.pr.ticks2 : pg.pr.split;
        x.bullet = pg.pr.editing == val;
    }
#endif
    else if (x.node == N_EFFOPT || x.node == N_LTSOPT || x.node == N_FOPT || x.node == N_MOPT) x.val = val;
    else if (x.node == N_FONT) x.val = env_font();   /* 10-28: the saved value; only the menu and a restore change it */
    else if (value_which(x.node) >= 0) {
        x.kind = RK_VALUE;
        x.val  = live_value(x.node);
    }
    if (is_choice(f->node) && i && i == saved_row(f->node)) x.bullet = true;
    return x;
}

/* --- P5b's text: a slot's name, the top level's value, a slot's summary ------ */

/* A slot's name, or "Profile n" for an empty slot (a deleted one's bytes
 * stay) or a nameless one. out: PROF_NAME + 1. */
static const char *pslot_label(uint8_t s, char *out) {
    uint8_t rec[PROF_REC];
    if (!prof_slot(s, rec)) rec[PR_FIELDS] = 0;
    prof_name(s, rec, out);
    return out;
}
/* The top level's value: the active slot's name in 9 cells, or 8 and its
 * `*`; a nameless slot's "Profile n" starred is "Prof. n*", its digit kept.
 * None with no active slot. buf: 24. */
static const char *prof_value(const row_t *x, char *buf) {
    if (x->val >= PROF_SLOTS) return "None";
    uint8_t rec[PROF_REC];
    (void)prof_slot(x->val, rec);
    if (x->line && !((rec[PR_FIELDS] & PF_NAME) && rec[PR_NAME])) {
        snprintf(buf, 24, "Prof. %u*", (unsigned)(x->val + 1u));
        return buf;
    }
    prof_name(x->val, rec, buf);
    size_t room = x->line ? 8u : 9u;
    if (strlen(buf) > room) buf[room] = '\0';
    if (x->line) strcat(buf, "*");
    return buf;
}
/* A slot's summary (Decided 6 and 10; the content is to be worked out on the
 * panel): the effect and its speed (an Alphas/Mods' second colour as its
 * offset); the bulb, then the hue, saturation and brightness as the editors
 * show them; the screen and the clock. The bulb by the LEDs' line, not the
 * effect's, leaving the first line's icon cells empty under the actions'
 * (JD, 10-26); the text in one column from cell 2 (every effect's name
 * fits: the dashboard's band holds 12). out: COLS cells of spaces. Large's
 * (the mock-up's): two lines from cell 0, the effect and its speed, then
 * "H180 S100 B80", no bulb. */
static void prof_summary(uint8_t slot, uint8_t line, char *out) {
    uint8_t rec[PROF_REC];
    char    b[24];
    size_t  n;
    if (!prof_slot(slot, rec)) return;
    if (large() && line < 2u) {
        if (!(rec[PR_FIELDS] & PF_LIGHTING)) return;
        if (line == 1u) {
            snprintf(b, sizeof b, "H%u S%u B%u", (unsigned)((rec[PR_HUE] * 360u) / 256u),
                     (unsigned)((rec[PR_SAT] * 100u + 127u) / 255u), (unsigned)((rec[PR_VAL] * 100u + 127u) / 255u));
            n = strlen(b);
            memcpy(out, b, n > COLS_L ? COLS_L : n);
            return;
        }
        if (!rec[PR_RGB_ON]) {
            memcpy(out, "Lights off", 10);
            return;
        }
    }
    if (line == 0u) {
        if (!(rec[PR_FIELDS] & PF_LIGHTING)) return;
        if (!rec[PR_RGB_ON]) {
            memcpy(out + 2, "Lights off", 10);
            return;
        }
        int8_t fx = -1;
        for (uint8_t k = 0; k < effects(); k++)
            if (env_effect_id(k) == rec[PR_EFFECT]) fx = (int8_t)k;
        if (fx >= 0 && env_effect_two_tone(env_effect_mode((uint8_t)fx)))
            snprintf(b, sizeof b, "+%u", (unsigned)((rec[PR_SPEED] * 360u) / 256u));
        else
            snprintf(b, sizeof b, "%u%%", (unsigned)((rec[PR_SPEED] * 100u + 127u) / 255u));
        size_t vn = strlen(b), at = large() ? 0u : 2u;   /* Large: in one column with the line under it */
        memcpy(out + COLS - vn, b, vn);
        const char *name = fx >= 0 ? env_effect_name((uint8_t)fx) : "Unknown";   /* an effect this build lacks */
        n = strlen(name);
        if (n > COLS - at - vn - 1u) n = COLS - at - vn - 1u;
        memcpy(out + at, name, n);
    } else if (line == 1u) {
        memcpy(out, icon_of(N_LIGHT), 2);
        if (!(rec[PR_FIELDS] & PF_LIGHTING)) return;
        snprintf(b, sizeof b, "H:%u S:%u%% B:%u%%", (unsigned)((rec[PR_HUE] * 360u) / 256u),
                 (unsigned)((rec[PR_SAT] * 100u + 127u) / 255u), (unsigned)((rec[PR_VAL] * 100u + 127u) / 255u));
        n = strlen(b);
        memcpy(out + (n <= 18u ? 2u : 20u - n), b, n);   /* under the effect's name; all three at 100% need 19 */
    } else {
        memcpy(out, icon_of(N_SCREEN), 2);
        if (rec[PR_FIELDS] & PF_LCD) fmt_value(N_SCREEN, rec[PR_LCD], b, sizeof b);
        else snprintf(b, sizeof b, "--");
        memcpy(out + 2, b, strlen(b));
        memcpy(out + 8, icon_of(N_CLOCK), 2);
        /* The clock's bits alone: Music shares the byte (12-07) */
        const char *c = rec[PR_FIELDS] & PF_CLOCK ? clock_short_by_enum[kb_clock_byte_clock(rec[PR_CLOCK]) % CLOCK_ROWS] : "--";
        memcpy(out + 10, c, strlen(c));
    }
}

/* --- More info (P1d, 10-28) ---------------------------------------------------
 * Help's last topic, with the credits that were to be About's second page
 * (the words are plans/MENU-TEXT.md's), two screens a turn apart: the credits
 * beside the bunny, then the QR code to the repository. Each screen is a page
 * of the list's rows (RK_MORE, its line top + r), and each row paints its
 * whole band, x 0-124, so a page step leaves nothing of the other.
 * - The art is graphics/res/menu_art.h (scripts/gen_menu_art.py). The bunny,
 *   the splash's, 27 x 42, its ink a level of white (mb_rows), at x 4: under
 *   the separator by a pixel in Small (rows 0-2, and row 3's first pixel
 *   row), centred in rows 0-2 in Large. A row it reaches has its column, [0,
 *   MORE_TX), as its first chunk, and its text from cell MORE_TCELL.
 * - The QR code: 3 px a module, the light modules and a 2-module quiet zone
 *   white, 99 x 99, centred: x 14, Small's y 21, Large's 22. 1-bit, so its
 *   rows' halves blit as a text row's do, with no lead.
 * - The link in Connection's advertising blue: in Large it takes three lines,
 *   with no room for a blank line between the groups. */
#include "../graphics/res/menu_art.h"
#define MORE_TCELL (large() ? 4u : 5u)                                    /* the text beside the bunny */
#define MORE_TX    ((uint16_t)(TEXT_X + MORE_TCELL * mt_cell_w(face())))  /* 34; Large's 36 */
#define MORE_MID   ((uint16_t)(TEXT_X + HALF_W))                          /* 64: the halves' split */
#define MORE_END   ((uint16_t)(TEXT_X + COLS_S * MT_CELL_W + 1u))         /* 125: the trail ends the band */
#define MORE_LINK  (link_colour[2])                                       /* #3C9CFF, a slot advertising's */
#define BUNNY_X    TEXT_X
#define BUNNY_Y    ((uint16_t)(ROW_Y0 + (large() ? 3u : 1u)))
#define QR_PX      3u
#define QR_QZ      2u                                                     /* the quiet zone, in modules */
#define QR_SIDE    ((MENU_QR_N + 2u * QR_QZ) * QR_PX)                     /* 99 */
#define QR_X       ((MB_W - QR_SIDE) / 2u)                                /* 14 */
#define QR_Y       ((uint16_t)(ROW_Y0 + (BAR_H - QR_SIDE) / 2u))          /* 21; Large's 22 */
_Static_assert(BUNNY_X + MENU_BUNNY_W + 2u <= TEXT_X + 5u * MT_CELL_W && BUNNY_X + MENU_BUNNY_W + 2u <= TEXT_X + 4u * MT_CELL_W_L,
               "the bunny clear of the text beside it, in both faces");
_Static_assert(1u + MENU_BUNNY_H <= 3u * ROWH_S + 1u && 3u + MENU_BUNNY_H <= 3u * ROWH_L,
               "the bunny in rows 0-2: Small's last pixel row in row 3's first, which has no text; Large's inside");
_Static_assert(QR_SIDE <= ROWS_S * ROWH_S - 12u && QR_SIDE <= ROWS_L * ROWH_L - 12u && QR_X + QR_SIDE <= BAR_X - 12u,
               "the QR code, centred under the title with black around it, clear of the scrollbar");
/* The credits, by face, a line a row: the bunny's three first. */
static const char *const more_text[2][ROWS_S] = {
    {"AJAZZ", "Jackrabbit", "by JD Lien", "", "github.com/jdlien", "  /ak820-pro", "", "QMK Port by fpb"},
    {"AJAZZ", "Jackrabbit", "by JD Lien", "github.com", "  /jdlien", "  /ak820-pro", "QMK Port by fpb", ""},
};
static bool more_link(uint8_t line) { return large() ? line >= 3u && line <= 5u : line == 4u || line == 5u; }
static bool more_qr(uint8_t line) { return line >= ROWS; }
/* A credits line's row, at the page's top, meets the bunny. */
static bool more_bunny(uint8_t line) {
    uint16_t y = (uint16_t)(ROW_Y0 + line * ROW_H);
    return !more_qr(line) && y < BUNNY_Y + MENU_BUNNY_H && y + ROW_H > BUNNY_Y;
}
static void more_cells(uint8_t line, char *out) {   /* out: COLS cells, spaces already */
    if (more_qr(line)) return;
    const char *t  = more_text[large()][line];
    size_t      at = more_bunny(line) ? MORE_TCELL : 0u, n = strlen(t);
    memcpy(out + at, t, n > COLS - at ? COLS - at : n);
}
/* A row's chunks: the QR's halves, [0, 64) and [64, 125); a credits row's
 * [0, tx), [tx, 64) and [64, 125), tx the bunny's column's end where it
 * reaches, else the list's lead's. Chunk c's columns, from *x0. */
static uint8_t more_chunks(uint8_t line) { return more_qr(line) ? 2u : 3u; }
static uint16_t more_span(uint8_t line, uint8_t c, uint16_t *x0) {
    const uint16_t tx = more_qr(line) ? 0u : more_bunny(line) ? MORE_TX : (uint16_t)ROW_LEAD;
    if (more_qr(line)) c++;
    *x0 = c == 0 ? 0u : c == 1 ? tx : MORE_MID;
    return (uint16_t)((c == 0 ? tx : c == 1 ? MORE_MID : MORE_END) - *x0);
}
static bool more_img(uint8_t line, uint8_t c) { return c == 0 && more_bunny(line); }   /* the bunny's column, in levels */
/* Pixel rows a piece: its bytes; and a 1-bit one's bits in the buffer. */
static uint8_t more_rpp(uint8_t line, uint8_t c) {
    uint16_t x0, w = more_span(line, c, &x0);
    uint16_t r     = (uint16_t)(MB_PASS_BYTES / (2u * w));
    if (!more_img(line, c) && r > BITS_MAX / ((w + 7u) / 8u)) r = (uint16_t)(BITS_MAX / ((w + 7u) / 8u));
    return (uint8_t)(r > ROW_H ? ROW_H : r);
}
static uint8_t more_pieces(uint8_t line, uint8_t c) {
    uint8_t r = more_rpp(line, c);
    return (uint8_t)((ROW_H + r - 1u) / r);
}
_Static_assert(MB_PASS_BYTES / (2u * 64u) >= 1u && MB_PASS_BYTES / (2u * 64u) * 8u <= BITS_MAX,
               "More info's widest chunk, the QR's 64 px: whole pixel rows a piece, their bits in the buffer");
typedef struct { uint16_t y; } bunny_ctx_t;   /* the piece's first panel row */
static void bunny_row(const void *v, uint16_t row, uint16_t *px, uint16_t w) {
    const bunny_ctx_t *k  = v;
    const uint16_t     by = (uint16_t)(k->y + row - BUNNY_Y);   /* wraps above it: blank */
    for (uint16_t i = 0; i < w; i++) {
        uint16_t bx = (uint16_t)(i - BUNNY_X);                  /* the chunk from x 0; wraps left of it */
        uint16_t g  = by < MENU_BUNNY_H && bx < MENU_BUNNY_W ? menu_bunny[by][bx] : 0u;
        uint16_t r  = (uint16_t)((g * 31u + 127u) / 255u), gr = (uint16_t)((g * 63u + 127u) / 255u);
        px[i]       = MB_PANEL((uint16_t)((r << 11) | (gr << 5) | r));
    }
}
/* The QR's pixels, 1 white: the quiet zone and the light modules. */
static void qr_bits(uint16_t x0, uint16_t y0, uint16_t w, uint8_t rows, uint8_t *bits, uint8_t st) {
    memset(bits, 0, (size_t)rows * st);
    for (uint8_t r = 0; r < rows; r++) {
        uint16_t y = (uint16_t)(y0 + r - QR_Y);
        if (y >= QR_SIDE) continue;
        uint16_t my = (uint16_t)(y / QR_PX - QR_QZ);   /* wraps in the quiet zone above: light */
        for (uint16_t i = 0; i < w; i++) {
            uint16_t x = (uint16_t)(x0 + i - QR_X);
            if (x >= QR_SIDE) continue;
            uint16_t mx   = (uint16_t)(x / QR_PX - QR_QZ);
            bool     dark = my < MENU_QR_N && mx < MENU_QR_N && ((menu_qr[my][mx >> 3] >> (7u - (mx & 7u))) & 1u);
            if (!dark) bits[r * st + (i >> 3)] |= (uint8_t)(0x80u >> (i & 7u));
        }
    }
}
static ms_paint_t more_paint(uint8_t line, uint16_t y, uint8_t c, uint8_t p) {
    uint16_t      x0;
    const uint16_t w    = more_span(line, c, &x0);
    const uint8_t rpp  = more_rpp(line, c), r0 = (uint8_t)(p * rpp);
    const uint8_t rows = (uint8_t)(r0 + rpp > ROW_H ? ROW_H - r0 : rpp);
    if (more_img(line, c)) {
        bunny_ctx_t k = {(uint16_t)(y + r0)};
        return mb_rows(x0, (uint16_t)(y + r0), w, rows, bunny_row, &k) ? MS_PAINT_DONE : MS_PAINT_FAILED;
    }
    const uint8_t st = (uint8_t)((w + 7u) / 8u);
    uint8_t       bits[BITS_MAX];
    uint16_t      fg = 0xFFFFu;   /* the QR's light, full white */
    if (more_qr(line)) qr_bits(x0, (uint16_t)(y + r0), w, rows, bits, st);
    else {
        char cells[COLS_S + 1];
        memset(cells, ' ', COLS);
        cells[COLS] = '\0';
        more_cells(line, cells);
        mt_line_t l = {cells, COLS, ROW_LEAD, 1, false, false, 0, gface()};   /* a row's: its columns the panel's */
        mt_bits(&l, x0, w, r0, rows, bits, st);
        fg = more_link(line) ? MORE_LINK : pal[MP_WHITE];
    }
    return mb_mono(bits, st, x0, (uint16_t)(y + r0), w, rows, fg, 0) ? MS_PAINT_DONE : MS_PAINT_FAILED;
}

/* The row's COLS cells (out: COLS_S + 1 at least). */
static void row_text(const row_t *x, char *out) {
    const uint8_t N = COLS;
    memset(out, ' ', N);
    out[N] = '\0';
    char buf[24];
    if (x->kind == RK_TEXT) {
        const char *s = help_line((uint8_t)(x->node - N_TOPIC0), x->line);
        size_t      n = strlen(s);
        memcpy(out, s, n > N ? N : n);
        return;
    }
    if (x->kind == RK_MORE) {
        more_cells(x->line, out);
        return;
    }
    if (x->kind == RK_ABOUT) {
        about_line(x->line, buf, sizeof buf);
        size_t n = strlen(buf);
        memcpy(out, buf, n > N ? N : n);
        return;
    }
    if (x->kind == RK_NOTE && x->node == N_MUSIC) {   /* 12-07 */
        music_note(x, out);
        return;
    }
    if (x->kind == RK_NOTE) {
        if (x->node == N_FONT) snprintf(buf, sizeof buf, "%s", font_note[large() ? 1 : 0][x->line & 1u]);
        else batt_note(x->line, buf, sizeof buf);
        size_t n = strlen(buf);
        memcpy(out, buf, n > N ? N : n);
        return;
    }
    if (x->kind == RK_PNOTE) {
        prof_summary(x->val, x->line, out);
        return;
    }
    if (x->kind == RK_VALUE) {
        size_t      at   = 0;
        const char *icon = icon_of(x->node);   /* the top level's Screen */
        if (icon) {
            memcpy(out, icon, 2);
            at = 2;
        }
        const char *label = label_of(x->node);
        size_t      ln    = strlen(label);
        memcpy(out + at, label, ln > N - at ? N - at : ln);
        fmt_value(x->node, x->val, buf, sizeof buf);
        if (ln > N - at) ln = N - at;
        size_t vn = strlen(buf), room = at + ln + 1u < N ? N - at - ln - 1u : 0u;
        if (vn > room) vn = room;
        memcpy(out + N - vn, buf, vn);
        return;
    }
    if (x->kind != RK_ITEM) return;
    char        nm[PROF_NAME + 1];
    const bool  w     = large();
    const char *label = x->node == N_EFFOPT   ? env_effect_name(x->val)
                      : x->node == N_LTSOPT   ? (x->val ? "On" : "Off")
                      : x->node == N_FOPT     ? font_name[x->val % 3u]   /* the capitals' height; 10-28 */
                      : x->node == N_MOPT     ? music_full[x->val % MUSIC_ROWS]   /* 12-07: both faces */
                      : x->node == N_PAIRNOW  ? (w ? pair_labels_l : pair_labels)[x->val % 3u]
                      : x->node == N_PSLOT    ? pslot_label(x->val, nm)   /* P5b */
#ifdef MENU_PROBE
                      : x->node == N_PROW     ? pr_labels[x->val % PR_ROWS]   /* 11-04 */
#endif
                                              : label_of(x->node);
    const char *value = "";
    if (x->node == N_POWER) value = w ? "" : power_short[x->val & 3u];   /* Large: its bulb (row_bulb()) */
    else if (x->node == N_CLOCK) value = clock_short_by_enum[x->val % CLOCK_ROWS];
    else if (clk_row(x->node) >= 0 && w) label = clk_row(x->node) < 5 ? clock_example((uint8_t)clk_row(x->node), buf, false) : "Off";
    else if (clk_row(x->node) >= 0 && clk_row(x->node) < 5) value = clock_example((uint8_t)clk_row(x->node), buf, false);
    else if (x->node == N_BATT) {   /* Large's room for it: 5 */
        uint8_t v = (uint8_t)(x->val % BATT_VIEWS);
        value     = w && v == 0u ? "%" : w && v == 3u ? "Icon" : batt_short[v];
    }
    else if (x->node == N_FONT) value = (w ? font_short : font_name)[x->val % 3u];   /* 10-28 */
    else if (x->node == N_MUSIC) value = (w ? music_short : music_full)[x->val % MUSIC_ROWS];   /* 12-07 */
    else if (x->node == N_ORIENT) {   /* 12-10: "Orientation  Standard" in 20 columns, "Screen Standard" in Large's 15 */
        if (w) label = "Screen";
        value = x->val ? "Flipped" : "Standard";
    }
    else if (x->node == N_MOPT) value = w ? "" : music_sample(x->val, buf);   /* Large: the preview's alone */
    else if (x->node == N_CONN) value = link_names[x->val % 5u];          /* P3 */
    else if (x->node >= N_BT0 && x->node <= N_BT2) value = link_words[x->val % 5u];
    else if (bv_row(x->node) >= 0) value = batt_preview((uint8_t)(bv_row(x->node) + 1), buf);   /* P4 */
    else if (x->node == N_PROFILES && w) {   /* Large: the active slot's name for the label (the mock-up's "iv") */
        if (x->val < PROF_SLOTS) {
            uint8_t rec[PROF_REC];
            (void)prof_slot(x->val, rec);
            prof_name(x->val, rec, nm);
            size_t room = x->line ? COLS_L - 5u : COLS_L - 4u;
            if (strlen(nm) > room) nm[room] = '\0';
            if (x->line) strcat(nm, "*");
            label = nm;
        }
        value = MT_TRI_R;
    } else if (x->node == N_PROFILES) value = prof_value(x, buf);         /* P5b */
    else if (x->node == N_PSLOT) value = MT_TRI_R;                        /* a saved slot opens its page */
    else if (x->node == N_PNEW) value = x->val ? "Full" : "";            /* P5d */
#ifdef MENU_PROBE
    else if (x->node == N_PROW) {   /* 11-04: the colour's name, or the ticks, in angle brackets while the knob is that row's; Split's On/Off */
        bool colour = x->val == PR_COLOUR || x->val == PR_COLOUR2;
        if (x->val == PR_SPLIT) value = x->line ? "On" : "Off";
        else if (colour && !x->bullet) value = pr_colours[x->line % 3u];
        else {
            if (colour) snprintf(buf, sizeof buf, "<%s>", pr_colours[x->line % 3u]);
            else snprintf(buf, sizeof buf, x->bullet ? "<%u>" : "%u", (unsigned)x->line);
            value = buf;
        }
    }
#endif
    else if (x->node == N_DIAG || x->node == N_HELP || x->node == N_ABOUT || x->node == N_HEALTH ||
             x->node == N_RESET || is_topic(x->node) || x->node == N_LIGHT || x->node == N_BOOT ||
             x->node == N_IND || x->node == N_DEFAULTS || x->node == N_PROBE || x->node == N_MORE)
        value = MT_TRI_R;                            /* JD, 10-24: ▶ for > */
    size_t      at   = 0;
    const char *icon = icon_of(x->node);
    if (icon) {
        memcpy(out, icon, 2);
        at = 2;
    } else if (is_option(x->node)) {                       /* an option: the saved one's check in cells 0-1 */
        if (x->bullet)   /* JD, 10-24: the square; the circle "doesn't look good". P3: a slot's, by its link */
            memcpy(out, x->node >= N_BT0 && x->node <= N_BT2 ? link_icons[x->val % 5u] : MT_CHECK_BOX, 2);
        at = 2;                                            /* in line with "◀ Back" */
    }
    if (w && x->node == N_PSLOT && strlen(label) > N - 4u) nm[N - 4u] = '\0';   /* Large: the name cut to 11, its ▶ clear */
    size_t ln = strlen(label), vn = strlen(value);
    if (at + ln > N) ln = N - at;
    if (w && vn && at + ln + 1u + vn > N) ln = at + vn + 1u < N ? N - at - vn - 1u : 0u;   /* Large: a space before the value (the mock-up's fitPair) */
    memcpy(out + at, label, ln);
    if (vn) memcpy(out + N - vn, value, vn);
}

/* What a Battery row's text is made of, as batt_preview() and batt_note()
 * decide it, without composing it: equal keys, equal text (the host test
 * checks every change repaints). */
static uint32_t batt_key(const row_t *x) {
    env_batt_t b;
    env_batt_facts(&b);
    bool ready = batt_hours_ready(&b);
    if (x->kind == RK_NOTE) {   /* 0 exactly when the line is empty: row_ruled() reads it so */
        if (ready || x->line > 2u || (b.on_battery && (b.pct == 0u || b.pct > 100u))) return 0;
        bool timed = large() ? x->line == 0u : x->line == 2u;   /* the line with the minutes in it */
        if (b.avg_minutes < 60u) return timed ? 2u | (uint32_t)(60u - b.avg_minutes) << 2 : 1u;
        return !b.on_battery && x->line < 2u ? 3u : 0u;
    }
    if (x->node == N_BV3) return 5;                /* Icon only: blank, always */
    if (b.pct > 100u) return 1;                    /* "--" */
    if (b.pct == 0u && b.on_battery) return 2;     /* "Low" */
    if (x->node == N_BV1) {                        /* "--", "<1h", "160h" (999 at most) */
        if (!ready) return 3;
        uint32_t h = b.left_min < 60u ? 0u : b.left_min / 60u;
        return 4u | (h > 999u ? 999u : h) << 3;
    }
    if (x->node == N_BV2) {                        /* "85% --", "85% 160h", "18% <1h", "100%" past 8 cells */
        uint32_t h = !ready ? 1023u : b.left_min < 60u ? 1000u : b.left_min / 60u > 999u ? 999u : b.left_min / 60u;
        return 0x20000u | (uint32_t)b.pct << 10 | h;
    }
    /* "85%", or under 10 h "18% 6h", "18% <1h" (batt_level_text()) */
    uint32_t h = ready && b.left_min < 600u ? (b.left_min < 60u ? 10u : b.left_min / 60u) : 15u;
    return 0x10000u | (uint32_t)b.pct << 4 | h;
}
/* b is a's time dt seconds on: a's date, or the next day's if that passed
 * midnight. */
static bool clock_follows(const env_time_t *a, const env_time_t *b, uint16_t dt) {
    static const uint8_t mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    uint32_t sa = (uint32_t)a->hours * 3600u + a->minutes * 60u + a->seconds;
    uint32_t sb = (uint32_t)b->hours * 3600u + b->minutes * 60u + b->seconds;
    if (sb != (sa + dt) % 86400u) return false;
    if (sa + dt < 86400u) return a->day == b->day && a->month == b->month && a->year == b->year;
    bool    leap = (a->year % 4u == 0u && a->year % 100u != 0u) || a->year % 400u == 0u;
    uint8_t last = (uint8_t)(mdays[(a->month + 11u) % 12u] + (a->month == 2u && leap ? 1u : 0u));
    if (a->day < last) return b->day == a->day + 1u && b->month == a->month && b->year == a->year;
    if (a->month < 12u) return b->day == 1u && b->month == a->month + 1u && b->year == a->year;
    return b->day == 1u && b->month == 1u && b->year == a->year + 1u;
}
/* The Clock list's time: one RTC read an RTC second. rtc_get_time() decodes
 * through newlib's localtime_r, costly on this core, and each scan called it
 * for every example row: passes of 23 ms on the board (22ec0d3d). A host's
 * set between seconds shows at the next. A read that doesn't follow the last
 * by the seconds counted (a set) is a jump: its 7-bit ticks could equal what
 * the rows show (codex: 02:07:59, a set, then 04:15:00 kept 02:07), so
 * menu_tick() repaints the examples whole (CK_JUMP holds until it does). */
static bool clock_now(env_time_t *t) {
    uint16_t k = env_rtc_tick();
    if (!pg.clk.have || k != pg.clk.tick) {
        env_time_t was = pg.clk.t;
        bool       had = pg.clk.have && (pg.clk.st & CK_OK);
        uint8_t    st  = (uint8_t)((env_clock_now(&pg.clk.t) ? CK_OK : 0u) | (pg.clk.have ? pg.clk.st & CK_JUMP : 0u));
        if (had && (st & CK_OK) && !clock_follows(&was, &pg.clk.t, (uint16_t)(k - pg.clk.tick))) st |= CK_JUMP;
        pg.clk.st   = st;
        pg.clk.tick = k;
        pg.clk.have = true;
    }
    *t = pg.clk.t;
    return pg.clk.st & CK_OK;
}
/* The Clock's examples (10-25): the format each row's mode shows, at the
 * RTC's time now. */
__attribute__((noinline)) static const char *clock_example(uint8_t row, char *buf, bool zero) {   /* buf: 24 */
    static const char *const months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                           "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    env_time_t t;
    uint8_t    mode   = clock_enum[row];
    bool       twelve = mode == 1u || mode == 5u, secs = mode == 0u || mode == 1u;
    if (!clock_now(&t)) {   /* unset: dashes; `zero` (12-07, the Music preview): a time as the dashboard draws it, midnight */
        if (!zero || row == 4u) return row == 4u ? "--- --, ----" : secs ? "--:--:--" : "--:--";
        memset(&t, 0, sizeof t);   /* draw_clock()'s: an invalid read zeroed; its date keeps the dashes */
    }
    unsigned hh = t.hours;
    if (twelve) {
        hh %= 12u;
        if (hh == 0u) hh = 12u;
    }
    const char *ap = t.hours >= 12u ? "PM" : "AM";
    if (row == 4u) snprintf(buf, 24, "%s %u, %u", months[(t.month + 11u) % 12u], (unsigned)t.day, (unsigned)t.year);
    else if (secs && twelve) snprintf(buf, 24, "%u:%02u:%02u %s", hh, (unsigned)t.minutes, (unsigned)t.seconds, ap);
    else if (secs) snprintf(buf, 24, "%02u:%02u:%02u", hh, (unsigned)t.minutes, (unsigned)t.seconds);
    else if (twelve) snprintf(buf, 24, "%u:%02u %s", hh, (unsigned)t.minutes, ap);
    else snprintf(buf, 24, "%02u:%02u", hh, (unsigned)t.minutes);
    return buf;
}
/* 12-07, the Music page's samples in Small (plans/MUSIC-DISPLAY-PLAN.md):
 * what the clock's band shows in each value while a track plays. The
 * readouts' are fixed; Music+clock's is the clock in its format, its hours
 * and minutes only, no seconds or AM/PM, which don't fit beside the label
 * ("Music+clock" and "10:45 PM" are 22 of the 20 cells): "13:45", "1:45" in
 * 12 h, "Dec 7" for the date, nothing when the clock is Off. buf: 24. */
static const char *music_sample(uint8_t music, char *buf) {
    static const char *const months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                           "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (music == PLAYBACK_MUSIC_ELAPSED) return "2:34/3:45";
    if (music == PLAYBACK_MUSIC_REMAINING) return "-1:11";
    if (music != PLAYBACK_MUSIC_CLOCK || model_clock == 2u) return "";   /* Off; or the clock Off (DISPLAY_CLOCK_OFF) */
    env_time_t t;
    bool       date = model_clock == 3u, twelve = model_clock == 1u || model_clock == 5u;
    if (!clock_now(&t)) return date ? "--- --" : "--:--";
    if (date) snprintf(buf, 24, "%s %u", months[(t.month + 11u) % 12u], (unsigned)t.day);
    else if (twelve) snprintf(buf, 24, "%u:%02u", t.hours % 12u ? t.hours % 12u : 12u, (unsigned)t.minutes);
    else snprintf(buf, 24, "%02u:%02u", (unsigned)t.hours, (unsigned)t.minutes);
    return buf;
}
/* Music+clock's row's signature in Small, in clock_sig()'s space, the row field values
 * the Clock's examples (0-4) don't use: 5 a time (bit 9 set for 12 h, the
 * minute of the day in the tick), 6 the date (the day in the tick) or, with
 * bit 9 set, the clock Off (no tick); unset, the row field 7 as the Clock's,
 * with 5 (a time) or 6 (the date) in its row bits, apart from their 0-4. The
 * minutes' 7 bits differ from one to the next; a set's jump repaints the row
 * whole (menu_tick(), as the Clock page's). A tick moves bits 2-8 alone, the
 * sample in the right half, so l_first() repaints Small's right half. */
static uint16_t music_clock_sig(const row_t *x) {
    env_time_t t;
    uint16_t   bits = (uint16_t)((x->bullet ? 2u : 0u) | (x->lit ? 1u : 0u));
    bool       date = model_clock == 3u, twelve = model_clock == 1u || model_clock == 5u;
    if (model_clock == 2u) return (uint16_t)(0x2000u | (6u << 10) | 0x200u | bits);
    if (!clock_now(&t)) return (uint16_t)(0x2000u | (7u << 10) | ((date ? 6u : 5u) << 2) | bits);
    if (date) return (uint16_t)(0x2000u | (6u << 10) | ((((uint32_t)t.month * 32u + t.day) & 0x7Fu) << 2) | bits);
    uint32_t tick = (uint32_t)t.hours * 60u + t.minutes;
    return (uint16_t)(0x2000u | (5u << 10) | (twelve ? 0x200u : 0u) | ((tick & 0x7Fu) << 2) | bits);
}
/* An example row's signature: 0x2000 | row << 10 | wide << 9 | tick << 2 |
 * bullet << 1 | lit. The tick (7 bits) is the second of the day for the rows
 * with seconds, the minute for the others, the day for Date; consecutive
 * ticks differ, so each repaints. `wide`: a 12h:ss time of 11 characters
 * (10-12 o'clock) reaches cell 9, the left half. */
static uint16_t clock_sig(const row_t *x, uint8_t row) {
    env_time_t t;
    uint8_t    mode = clock_enum[row];
    uint16_t   bits = (uint16_t)((x->bullet ? 2u : 0u) | (x->lit ? 1u : 0u));
    /* Unset: the row field 7, which no valid example's has, so the clock's
     * first valid time always repaints (codex: a fixed tick aliased one). */
    if (!clock_now(&t)) return (uint16_t)(0x2000u | (7u << 10) | ((uint16_t)row << 2) | bits);
    uint32_t tick;
    if (row == 4u) tick = (uint32_t)t.month * 32u + t.day;
    else if (mode == 0u || mode == 1u) tick = (uint32_t)t.hours * 3600u + t.minutes * 60u + t.seconds;
    else tick = (uint32_t)t.hours * 60u + t.minutes;
    bool wide = mode == 1u && (t.hours % 12u == 0u || t.hours % 12u >= 10u);
    return (uint16_t)(0x2000u | ((uint16_t)row << 10) | (wide ? 0x200u : 0u) | ((tick & 0x7Fu) << 2) | bits);
}

/* The row of the Clock page for a clock format (clock_enum[]'s inverse), or
 * -1 for none. */
static int8_t clock_row_of(uint8_t mode) {
    for (uint8_t r = 0; r < CLOCK_ROWS; r++)
        if (clock_enum[r] == mode) return (int8_t)r;
    return -1;
}
/* The preview's band: the readouts' fixed times; the clock as its format
 * shows it on the dashboard (clock_example(): seconds, AM/PM, the date with
 * its year; unset, the dashboard's midnight, or the date's dashes); nothing
 * when the clock is Off. buf: 24. */
static const char *music_band(uint8_t music, char *buf) {
    if (music == PLAYBACK_MUSIC_ELAPSED) return "2:34/3:45";
    if (music == PLAYBACK_MUSIC_REMAINING) return "-1:11";
    int8_t row = clock_row_of(model_clock);
    return row >= 0 && row < 5 ? clock_example((uint8_t)row, buf, true) : "";
}
/* A preview line's cells (out: COLS cells of spaces). The band's are the
 * bold face's 15, centred (l_paint() draws them in it); the play icon's
 * cells 0-1 stay spaces, painted by l_paint() as the dashboard's triangle.
 * noinline, as music_note_sig() and clock_example(): one copy each, not
 * one inlined into each painter and signature (80 B of the dev image's
 * margin to the settings store, build.sh's check). */
__attribute__((noinline)) static void music_note(const row_t *x, char *out) {
    char        buf[24];
    const char *t  = "";
    size_t      at = 0;
    if (music_band_line(x->line)) {
        t  = music_band(x->val, buf);
        at = strlen(t) < COLS_L ? (COLS_L - strlen(t)) / 2u : 0u;
    } else if (x->val == PLAYBACK_MUSIC_OFF) return;   /* Off: no song */
    else if (x->line == 0u) {
        t  = large() ? "Song title" : "Artist name";
        at = 2;
    } else t = "Song title";
    size_t n = strlen(t);
    if (n > COLS_L - at) n = COLS_L - at;
    memcpy(out + at, t, n);
}
/* A preview line's signature, in 0xD000-0xDFFF (no other kind's), bit 0
 * clear (no line is lit): a song's line 0xD000 | line << 10 | its song shown
 * << 1; the band 0xD800 | its 10 bits << 1, the format's row << 7 and its
 * 7-bit tick (clock_sig()'s: consecutive ticks differ), or 6 << 7 and a
 * fixed kind (Elapsed 0, Remaining 1, the clock Off 2, unset 8 + the row).
 * A set whose tick aliases is menu_tick()'s jump, as the Clock page's. */
__attribute__((noinline)) static uint16_t music_note_sig(const row_t *x) {
    if (!music_band_line(x->line))
        return (uint16_t)(0xD000u | ((uint16_t)(x->line & 1u) << 10) | (x->val != PLAYBACK_MUSIC_OFF ? 2u : 0u));
    env_time_t t;
    int8_t     row = clock_row_of(model_clock);
    uint16_t   c;
    if (x->val == PLAYBACK_MUSIC_ELAPSED) c = 6u << 7;
    else if (x->val == PLAYBACK_MUSIC_REMAINING) c = (6u << 7) | 1u;
    else if (row < 0 || row >= 5) c = (6u << 7) | 2u;
    else if (!clock_now(&t)) c = (uint16_t)((6u << 7) | (8u + (uint16_t)row));
    else {
        uint8_t  mode = clock_enum[row];
        uint32_t tick = row == 4 ? (uint32_t)t.month * 32u + t.day
                      : mode == 0u || mode == 1u ? (uint32_t)t.hours * 3600u + t.minutes * 60u + t.seconds
                                                 : (uint32_t)t.hours * 60u + t.minutes;
        c = (uint16_t)(((uint16_t)row << 7) | (tick & 0x7Fu));
    }
    return (uint16_t)(0xD800u | (c << 1));
}

static uint16_t row_sig(const row_t *x) {
    /* P4: live text (the Battery choice's previews and note): a hash of
     * what the row shows, keyed by its inputs (batt_key(), no formatting:
     * the text cost 19 ms passes on the board), in 0x1000-0x1FFF (no other
     * kind's), with the bullet and the lit bit as RK_ITEM's. A collision only
     * delays a repaint to the text's next change. */
    if (x->kind == RK_NOTE && x->node == N_MUSIC) return music_note_sig(x);   /* 12-07: the Music page's preview */
    if (x->kind == RK_NOTE && x->node == N_FONT)   /* 10-28: fixed text; the face's change re-lays out the page */
        return (uint16_t)((2u << 14) | (7u << 11) | ((uint16_t)(x->line & 1u) << 5));
    if (x->kind == RK_NOTE || (x->kind == RK_ITEM && bv_row(x->node) >= 0)) {
        uint32_t k = batt_key(x) ^ ((uint32_t)x->node << 24) ^ ((uint32_t)x->line << 30);
        uint16_t h = 0x811Cu;
        for (uint8_t i = 0; i < 4u; i++, k >>= 8) h = (uint16_t)((h ^ (uint8_t)k) * 0x0193u);
        return (uint16_t)(0x1000u | (h & 0x0FFCu) | (x->bullet ? 2u : 0u) | (x->lit ? 1u : 0u));
    }
    if (x->kind == RK_ITEM && clk_row(x->node) >= 0 && clk_row(x->node) < 5) return clock_sig(x, (uint8_t)clk_row(x->node));
    if (x->kind == RK_ITEM && x->node == N_MOPT && x->val == PLAYBACK_MUSIC_CLOCK && !large())   /* 12-07: Small's sample */
        return music_clock_sig(x);
#ifdef MENU_PROBE
    /* 11-04: the Floor probe's rows, exact, in 0x0400-0x0FFF (no other
     * kind's; never 0): the two ticks rows with bit 11 set, bit 10 which of
     * them, the ticks in bits 2-9; the colour rows and Split with bit 11
     * clear, bit 10 set, the row (1, 2, 3) in bits 8-9, the colour or the
     * switch in bits 2-3; the capture (bullet) and the lit bit in 1-0. Each
     * row's values are its own (codex, the split's review: two index bits
     * had Ticks R at 0 share the blank row's 0 and Split share Color's). */
    if (x->kind == RK_ITEM && x->node == N_PROW) {
        uint16_t bits = (uint16_t)((x->bullet ? 2u : 0u) | (x->lit ? 1u : 0u));
        if (x->val == PR_TICKS || x->val == PR_TICKS2)
            return (uint16_t)(0x0800u | (x->val == PR_TICKS2 ? 0x0400u : 0u) | ((uint16_t)x->line << 2) | bits);
        uint16_t code = x->val == PR_COLOUR ? 1u : x->val == PR_COLOUR2 ? 2u : 3u;
        return (uint16_t)(0x0400u | (code << 8) | ((uint16_t)(x->line & 3u) << 2) | bits);
    }
#endif
    switch (x->kind) {
        case RK_ITEM:   /* bit 2: P5b's `*` (line, 0 on every other item) */
            return (uint16_t)((1u << 14) | ((uint16_t)x->node << 8) | ((uint16_t)(x->val & 15u) << 4) |
                              ((uint16_t)(x->line & 1u) << 2) | (x->bullet ? 2u : 0u) | (x->lit ? 1u : 0u));
        case RK_PNOTE: {   /* P5b: 0xC800 | line << 9 | the record's crc << 1 (equal crc, equal text); 0xCE00 | line << 1
                            * empty. Bit 0 stays clear: a row's bit 0 is its lit bit, which the scheduler reads. The
                            * crc byte read raw: the snapshot vouched for the record this pass */
            uint8_t s = x->val, crc;
            if (!pfs_valid(s)) return (uint16_t)(0xCE00u | ((uint16_t)x->line << 1));
            env_prof_read((uint16_t)(PROF_BASE + PROF_REC_OFF(s) + PR_CRC), &crc, 1);
            return (uint16_t)(0xC800u | ((uint16_t)(x->line & 3u) << 9) | ((uint16_t)crc << 1));
        }
        case RK_TEXT:
            return (uint16_t)((2u << 14) | ((uint16_t)(x->node - N_TOPIC0) << 11) | ((uint16_t)x->line << 5));
        case RK_ABOUT:
            return (uint16_t)((3u << 14) | ((uint16_t)x->line << 8));
        case RK_MORE:   /* P1d: as a fifth topic's lines; the face's change re-lays out the page */
            return (uint16_t)((2u << 14) | (4u << 11) | ((uint16_t)x->line << 5));
        case RK_VALUE: {   /* P1b: 0xE000 | which << 10 | variant << 9 | value << 1 | lit (bit 0 is lit) */
            /* The variant: Speed's Second color, or P2a's Charging light (which 7, with Lock lights). */
            uint16_t variant = ((x->node == N_SPEED && two_tone()) || x->node == N_CHGL) ? 1u : 0u;
            return (uint16_t)(0xE000u | ((uint16_t)value_which(x->node) << 10) | (variant << 9) |
                              ((uint16_t)x->val << 1) | (x->lit ? 1u : 0u));
        }
        default:
            return 0;
    }
}

/* The scrollbar: blank when everything fits, else the count and the top. */
static void bar_state(uint8_t *count, uint8_t *top) {
    frame_t *f = cur();
    *top       = f->top;
    *count     = is_page(f->node) ? page_lines(f->node) : row_count(f->node);
    /* A list pages by a screen, so its last page's top can pass count - ROWS
     * (nine rows: 8); the thumb sits at the end then (codex: it was drawn off
     * the panel). */
    if (*count > ROWS && *top > *count - ROWS) *top = (uint8_t)(*count - ROWS);
}
static uint16_t bar_sig(void) {
    uint8_t count, top;
    bar_state(&count, &top);
    if (count <= ROWS) return 0xFFFFu;
    return (uint16_t)(((uint16_t)(count & 63u) << 8) | (top & 63u));
}

static uint16_t l_sig(uint8_t s) {
    if (s == S_TITLE) return title_id;
    if (s == S_SEP) return 1;
    if (s == S_BAR) return bar_sig();
    row_t x = row_at((uint8_t)(s - S_ROW0));
    return row_sig(&x);
}
static bool    is_row(uint8_t s) { return s >= S_ROW0; }
/* P3: a row whose cells 0-1 take a colour of their own (the top level's icons
 * in white; the saved option's green box; the current slot's status icon): 0
 * for none. Read from the row's content, so it follows the signature (the
 * icon is its node's, the state its val, the saved option or current slot its
 * bullet, the lit tint its lit bit). */
static uint16_t row_icon_colour(const row_t *x) {
    if (x->kind == RK_NOTE && x->node == N_MUSIC)   /* 12-07: the preview's play icon, beside a song */
        return x->line == 0u && x->val != PLAYBACK_MUSIC_OFF ? MENU_PLAY : 0u;
    if (x->kind != RK_ITEM && x->kind != RK_VALUE) return 0u;
    /* JD, 10-25: white "so they pop"; on the selected row a whiter yellow than
     * its text ("feels weird when they don't change at all") */
    if (icon_of(x->node)) return x->lit ? MENU_ICON_LIT : pal[MP_WHITE];
    if (x->kind != RK_ITEM || !x->bullet || !is_option(x->node)) return 0u;
    return x->node >= N_BT0 && x->node <= N_BT2 ? link_colour[x->val % 5u] : MENU_SAVED;
}
static bool row_split(uint8_t s) {
    row_t x = row_at((uint8_t)(s - S_ROW0));
    return row_icon_colour(&x) != 0;
}
/* A row: its lead, then cells 0-9 and cells 10-19 with the trail; a split row
 * (P3) has cells 0-1 as a chunk of their own between the lead and cells 2-9. */
/* JD (10-26): a profile's summary, under Delete, looked like another
 * action. A rule over it, grey as the title's separator, on its first line's
 * top pixel row, which no glyph inks (the cursor, which does, never sits on
 * the summary): a chunk of its own, after the text's, whose pieces clear
 * that row. Battery's note has it too, while it says something (10-30): its
 * line's key is 0 exactly when it's empty, so the signature changes with
 * the rule. */
#define RULE_CHUNK 3u
static uint32_t batt_key(const row_t *x);
static bool     row_ruled(const row_t *x) {
    if (x->line != 0u) return false;
    return x->kind == RK_PNOTE || (x->kind == RK_NOTE && x->node == N_BATT && batt_key(x) != 0u) ||
           (x->kind == RK_NOTE && x->node == N_MUSIC);   /* 12-07: the Music page's preview, always */
}
/* The rule's chunk: after the text's halves (RULE_CHUNK), and after a split
 * row's icon too (12-07: the Music preview's first line has both). */
static uint8_t rule_chunk(const row_t *x) { return row_icon_colour(x) != 0u ? RULE_CHUNK + 1u : RULE_CHUNK; }
/* 10-27 (JD: "use the power mode icons that we show on the battery row,
 * right aligned on the right edge"): a Power option's row ends in its mode's
 * bulb, the dashboard's (graphics/power_bulb.c), at x 111-123 beside the
 * trail's column: a chunk of its own, every pixel row at once, and the
 * text's right half stops at x 110, so no pixel is painted twice. Its
 * colours don't follow the cursor or the saved option: the node's. It is the
 * row's first chunk, so l_first() skips it while the row stays the same
 * option: a move or a commit repaints the text, never the bulb (the board,
 * 10-27: a move between two bulbs' rows took ~340 ms against ~230). */
#define BULB_X       111u
#define BULB_CHUNK_W (TEXT_X + COLS_S * MT_CELL_W + 1u - BULB_X)   /* 14: the bulb's 13 and the trail */
_Static_assert(BULB_CHUNK_W == BULB_W + 1u && BULB_H == ROWH_S && 1u + BULB_H <= ROWH_L,
               "the bulb: Small's row's height; Large's, a row down in its 16 (the mock-up's BULB_DY)");
_Static_assert(BULB_CHUNK_W * ROWH_L * 2u <= MB_PASS_BYTES, "the bulb: one piece, Large's taller row too (448 B)");
/* Large's top level shows the power mode as its bulb, no name (the mock-up's
 * "icons and values"). */
static bool row_bulb(const row_t *x) {
    return x->kind == RK_ITEM && ((x->node >= N_POW0 && x->node <= N_POW3) || (x->node == N_POWER && large()));
}
static uint8_t title_chunks(void);   /* 10-28: Large's icons, below */
static uint8_t l_chunks(uint8_t s) {
    if (s == S_SEP || s == S_BAR) return 1;
    if (!is_row(s)) return title_chunks();
    row_t   x = row_at((uint8_t)(s - S_ROW0));
    if (x.kind == RK_MORE) return more_chunks(x.line);   /* P1d */
    uint8_t n = (uint8_t)(3u + (row_ruled(&x) ? 1u : 0u) + (row_icon_colour(&x) != 0u ? 1u : 0u));   /* the rule; a split row's icon */
    return row_bulb(&x) ? (uint8_t)(n + 1u) : n;                    /* the bulb first */
}
/* A bulb's row: its chunk 0 the bulb, its own chunks from 1. */
static bool bulb_at(uint8_t s) {
    if (!is_row(s)) return false;
    row_t x = row_at((uint8_t)(s - S_ROW0));
    return row_bulb(&x);
}
typedef struct { uint8_t mode, dy; } bulb_ctx_t;   /* dy: Large's bulb a pixel row down; row 0's 255 is background */
static void bulb_row(const void *v, uint16_t row, uint16_t *px, uint16_t w) {
    const bulb_ctx_t *b = v;
    power_bulb_row(b->mode, (uint8_t)(row - b->dy), px, (uint8_t)w, 0u, true);   /* MB_PANEL's order */
}
_Static_assert(MB_PANEL(0x1234u) == 0x3412u, "power_bulb_row()'s swap is MB_PANEL()");
/* 12-07: the Music preview's play icon, the dashboard's triangle (display.c's
 * icon_run()s): column pair i lit on rows i to size - 1 - i, from dy down;
 * Small's 10 wide, so its two cells keep the artist's first column clear;
 * Large's 12, the dashboard's. */
typedef struct { uint8_t size, dy; uint16_t fg; } play_ctx_t;
static void play_row(const void *v, uint16_t row, uint16_t *px, uint16_t w) {
    const play_ctx_t *k = v;
    uint16_t          r = (uint16_t)(row - k->dy);   /* wraps above dy: blank */
    for (uint16_t i = 0; i < w; i++) px[i] = i < k->size && r >= (i >> 1) && r < k->size - (i >> 1) ? k->fg : 0u;
}
static uint8_t rows_per_piece(void) { return (uint8_t)(MB_PASS_BYTES / (CHUNK_MAX * 2u)); }   /* 4, both faces */
/* A split row's cells 2-9 are narrower, so their pieces take 5 pixel rows: 3
 * pieces, not 4, which pays for the icon's own piece. Each piece costs about
 * a pass whatever its size: the top level's white icons (JD, 10-25) added 8
 * pieces, ~100 ms, to its repaint until this. */
#define SPLIT_W_S (HALF_W - 2u * MT_CELL_W)     /* 48 */
#define SPLIT_W_L (HALF_W - 2u * MT_CELL_W_L)   /* 44 */
#define SPLIT_W   (large() ? SPLIT_W_L : SPLIT_W_S)
static uint8_t rows_per_split(void) { return (uint8_t)(MB_PASS_BYTES / (SPLIT_W * 2u)); }   /* 5, both faces */
static uint8_t l_pieces(uint8_t s, uint8_t c) {
    if (is_row(s) && cur()->node == N_MORE) {   /* P1d: its own chunks */
        row_t x = row_at((uint8_t)(s - S_ROW0));
        if (x.kind == RK_MORE) return more_pieces(x.line, c);
    }
    if (bulb_at(s)) {                                                  /* 10-27: the bulb, every pixel row at once */
        if (c == 0) return 1;
        c--;
    }
    if (s == S_SEP || s == S_BAR || (is_row(s) && c == 0)) return 1;   /* a row's lead: every pixel row at once */
    if (s == S_TITLE && c == 2) return 1;                              /* 10-28: Large's title's icon, one piece */
    if (is_row(s) && c >= RULE_CHUNK) {                               /* the summary's rule: one fill */
        row_t x = row_at((uint8_t)(s - S_ROW0));
        if (row_ruled(&x) && c == rule_chunk(&x)) return 1;
    }
    const bool split = is_row(s) && row_split(s);
    if (split && c == 1) return 1;                                     /* the icon's two cells: every row at once too */
    uint8_t r = split && c == 2 ? rows_per_split() : rows_per_piece();
    uint8_t h = (uint8_t)(mt_cell_h(face()) - (s == S_TITLE ? geo()->title_r0 : 0u));   /* Large's title: glyph rows 1-15 */
    return (uint8_t)((h + r - 1u) / r);
}
_Static_assert(MB_PASS_BYTES / (CHUNK_MAX * 2u) >= 1 && (MB_PASS_BYTES / (CHUNK_MAX * 2u)) * ((CHUNK_MAX + 7u) / 8u) <= BITS_MAX,
               "a half-row piece: whole pixel rows, its bits in the buffer");
_Static_assert(MB_PASS_BYTES / (SPLIT_W_S * 2u) <= MT_CELL_H && (MB_PASS_BYTES / (SPLIT_W_S * 2u)) * ((SPLIT_W_S + 7u) / 8u) <= BITS_MAX &&
               MB_PASS_BYTES / (SPLIT_W_L * 2u) <= MT_CELL_H_L && (MB_PASS_BYTES / (SPLIT_W_L * 2u)) * ((SPLIT_W_L + 7u) / 8u) <= BITS_MAX,
               "a split row's cells 2-9: whole pixel rows, its bits in the buffer");
_Static_assert(ROW_LEAD * MT_CELL_H_MAX * 2u <= MB_PASS_BYTES && ROW_LEAD <= 8u && MT_CELL_H_MAX <= BITS_MAX, "a row's lead: one piece");
_Static_assert(2u * MT_CELL_W * MT_CELL_H * 2u <= MB_PASS_BYTES && ((2u * MT_CELL_W + 7u) / 8u) * MT_CELL_H <= BITS_MAX &&
               2u * MT_CELL_W_L * MT_CELL_H_L * 2u <= MB_PASS_BYTES && ((2u * MT_CELL_W_L + 7u) / 8u) * MT_CELL_H_L <= BITS_MAX,
               "a row's icon (two cells): one piece (Large's exactly 512 B, at the limit)");
#define RPP_ (MB_PASS_BYTES / (CHUNK_MAX * 2u))
_Static_assert((MT_CELL_H_L - 1u + RPP_ - 1u) / RPP_ == (MT_CELL_H_L + RPP_ - 1u) / RPP_,
               "Large's title (15 rows) takes the pieces of a full line: c_pieces() and e_pieces() count by the title");

/* --- Large's icons: 12 px in four greys (10-28) -----------------------------
 * The set JD drew with ak820-pro-90: its packed table, made by `icons12.py
 * pack` in ~/Documents/ak820pro-icons/tools and copied here verbatim
 * (graphics/res/icons12_2bpp.h; plans/MENU-8X16-PLAN.md, "After this
 * build"). Terminus Bold's face draws them in place of its 1-bit icon codes
 * in the two places an icon has cells of its own: a row's cells 0-1 (the
 * split row's chunk) and a title's (a chunk of its own after the text's).
 * Each is a 16 x 16 cell at 2 bpp, the icon on its pixels 1-12; level n is
 * the icon's colour at n/3 a channel over the black background, so the
 * colours stay the 1-bit set's (white, the lit row's, the saved green, a
 * slot's link). Back's and a page's triangles, one cell in the text, stay
 * the face's 1-bit glyphs, as does Cozette's whole set. */
#include "../graphics/res/icons12_2bpp.h"
#define ICON12_NONE 0xFFu
/* Each icon's code in the face (its first, for a two-cell one); NULL: not
 * drawn from the set (the triangles, above). */
static const char *const icon12_code[ICONS12_N] = {
    [ICON12_LIGHTING] = MT_I_LIGHT,   [ICON12_SCREEN] = MT_I_SCREEN,       [ICON12_CONNECTION] = MT_I_CONN,
    [ICON12_POWER] = MT_I_POWER,      [ICON12_INDICATORS] = MT_I_IND,      [ICON12_CLOCK] = MT_I_CLOCK,
    [ICON12_BATTERY] = MT_I_BATT,     [ICON12_PROFILES] = MT_I_PROF,       [ICON12_BOOTLOADER] = MT_I_BOOT,
    [ICON12_RESET_SETTINGS] = MT_I_RESET, [ICON12_DIAGNOSTICS] = MT_I_DIAG, [ICON12_HELP] = MT_I_HELP,
    [ICON12_ABOUT] = MT_I_ABOUT,      [ICON12_EXIT] = MT_I_EXIT,           [ICON12_LOAD] = MT_I_LOAD,
    [ICON12_SAVE] = MT_I_SAVE,        [ICON12_RENAME] = MT_I_RENAME,       [ICON12_DELETE] = MT_I_DELETE,
    [ICON12_SAVED] = MT_CHECK_BOX,    [ICON12_TRYING] = MT_I_WAIT,         [ICON12_FAILED] = MT_I_FAIL,
    [ICON12_MENU_TITLE] = MT_WRENCH,  [ICON12_FONT] = MT_I_FONT,         [ICON12_MUSIC] = MT_I_MUSIC,   /* 12-07 */
};
static uint8_t icon12_of(uint8_t code) {
    for (uint8_t i = 0; i < ICONS12_N; i++)
        if (icon12_code[i] && (uint8_t)icon12_code[i][0] == code) return i;
    return ICON12_NONE;
}
/* The current title's icon in the set, Large only. */
static uint8_t title_icon12(void) {
    if (!large()) return ICON12_NONE;
    const char *ic = title_icon(title_id);
    return ic[0] ? icon12_of((uint8_t)ic[0]) : ICON12_NONE;
}
/* A title's chunks: its halves, and its icon after them in Large. */
static uint8_t title_chunks(void) { return title_icon12() != ICON12_NONE ? 3u : 2u; }
#define TICON_W (1u + 2u * MT_CELL_W_L)   /* 17: the title's 1 px lead and the icon's two cells */
_Static_assert(TICON_W * (MT_CELL_H_L - 1u) * 2u <= MB_PASS_BYTES, "a title's icon: one piece (510 B)");
_Static_assert(ICONS12_N == 26 && ICON12_FONT == 24 && ICON12_MUSIC == 25, "the set: 26 icons, Music last (12-07)");
static uint16_t lv_scale(uint16_t c, uint8_t n) {   /* n/3 of each channel, to the nearest */
    uint16_t r = (uint16_t)(((c >> 11) * n + 1u) / 3u), g = (uint16_t)((((c >> 5) & 63u) * n + 1u) / 3u),
             b = (uint16_t)(((c & 31u) * n + 1u) / 3u);
    return (uint16_t)((r << 11) | (g << 5) | b);
}
typedef struct { uint8_t icon, dx, dy; uint16_t lv[4]; } icon12_ctx_t;   /* dx, dy: the cell's place in the piece */
static void icon12_row(const void *v, uint16_t row, uint16_t *px, uint16_t w) {
    const icon12_ctx_t *k   = v;
    const uint8_t      *src = icons12[k->icon] + (uint16_t)(row + k->dy) * 4u;
    for (uint16_t i = 0; i < w; i++) {
        uint16_t x = (uint16_t)(i - k->dx);   /* wraps below dx: blank */
        px[i]      = x < 16u ? k->lv[(src[x >> 2] >> (6u - 2u * (x & 3u))) & 3u] : 0u;
    }
}
static bool icon12_paint(uint8_t icon, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t dx, uint8_t dy, uint16_t fg) {
    icon12_ctx_t k = {icon, dx, dy, {0u, MB_PANEL(lv_scale(fg, 1)), MB_PANEL(lv_scale(fg, 2)), MB_PANEL(fg)}};
    return mb_rows(x, y, w, h, icon12_row, &k);
}

/* One piece of a COLS-cell text slot at y: chunk c, piece p's pixel rows. A
 * row (`row`) has the 4 px lead, with `cursor` (a code, or 0) in it in
 * `cursor_fg`; the title and the confirm's lines a 1 px one. g0: the first
 * glyph row drawn, at y (Large's title, 1: its rows 1-15 at y 0-14). */
static ms_paint_t text_piece(const char *cells, uint16_t y, bool row, uint8_t cursor, uint16_t cursor_fg, uint8_t c,
                             uint8_t p, uint16_t fg, uint16_t icon_fg, bool bulb, uint8_t g0, bool ticon, bool title,
                             bool band) {
    const uint8_t  lead  = row ? ROW_LEAD : 1u;
    /* 12-07, `band`: the Music preview's band, the bold face's 15 cells in any face's row, its glyph rows from g0
     * (Small's 14-row row: rows 1-14, as the dashboard's song font crops them) */
    const uint8_t  fc    = face(), cw = mt_cell_w(fc), ch = band ? (uint8_t)ROW_H : (uint8_t)(mt_cell_h(fc) - g0);
    /* 10-28: Regular's glyphs, but a title in Bold's (JD: "we still judiciously use bold"); the same cell */
    mt_line_t      l     = {cells, band ? (uint8_t)COLS_L : COLS, lead, 1, false, false, cursor,
                            band ? (uint8_t)MT_LARGE : title ? fc : gface()};
    const bool     lc    = row && c == 0;              /* the row's lead */
    const bool     split = row && icon_fg != 0;        /* P3: cells 0-1 a chunk of their own */
    const bool     ic    = split && c == 1;            /* that chunk */
    const uint8_t  k     = split && c > 1 ? (uint8_t)(c - 1u) : c;   /* the halves' chunk, as unsplit */
    uint16_t       c0, w;                              /* the chunk's line columns, [c0, c0 + w) */
    if (!row) {                            /* [0, 61), [61, 122); a title with its icon in greys: [17, 61) */
        c0 = c ? (uint16_t)(lead + HALF_W) : ticon ? (uint16_t)(lead + 2u * cw) : 0u;
        w  = c ? (uint16_t)(HALF_W + 1u) : (uint16_t)(lead + HALF_W - c0);
    } else if (lc) {                       /* [0, 4) */
        c0 = 0;
        w  = lead;
    } else if (ic) {                       /* [4, 16); Large's [4, 20) */
        c0 = lead;
        w  = (uint16_t)(2u * cw);
    } else {                               /* [4, 64), [64, 125); split: [16, 64), Large's [20, 64); a bulb's row: [64, 111) */
        c0 = k == 1 ? (uint16_t)(lead + (split ? 2u * cw : 0u)) : (uint16_t)(lead + HALF_W);
        w  = k == 1 ? (uint16_t)(split ? SPLIT_W : HALF_W) : bulb ? (uint16_t)(BULB_X - (TEXT_X - lead + c0)) : (uint16_t)(HALF_W + 1u);
    }
    if (ic && large()) {                   /* 10-28: the set's icon, in greys */
        uint8_t k = icon12_of((uint8_t)cells[0]);
        if (k != ICON12_NONE)
            return icon12_paint(k, (uint16_t)(TEXT_X - lead + c0), y, w, ch, 0, g0, icon_fg) ? MS_PAINT_DONE : MS_PAINT_FAILED;
    }
    const uint8_t  rpp  = split && c == 2 ? rows_per_split() : rows_per_piece();   /* as l_pieces() */
    const bool     all  = lc || ic;        /* one piece, every pixel row */
    const uint8_t  r0   = all ? 0 : (uint8_t)(p * rpp);
    const uint8_t  rows = all ? ch : (uint8_t)(r0 + rpp > ch ? ch - r0 : rpp);
    const uint8_t  st   = (uint8_t)((w + 7u) / 8u);
    uint8_t        bits[BITS_MAX];
    mt_bits(&l, c0, w, (uint8_t)(g0 + r0), rows, bits, st);
    return mb_mono(bits, st, (uint16_t)(TEXT_X - lead + c0), (uint16_t)(y + r0), w, rows,
                   lc ? cursor_fg : ic ? icon_fg : fg, 0)
               ? MS_PAINT_DONE : MS_PAINT_FAILED;
}

static ms_paint_t l_paint(uint8_t s, uint8_t c, uint8_t p) {
    char cells[COLS_S + 1];
    if (s == S_SEP) return mb_fill(4, geo()->sep_y, 123, geo()->sep_y, pal[MP_GREY]) ? MS_PAINT_DONE : MS_PAINT_FAILED;
    if (s == S_BAR) {
        uint8_t count, top;
        bar_state(&count, &top);
        if (count <= ROWS) return mb_fill(BAR_X, BAR_Y0, BAR_X, BAR_Y0 + BAR_H - 1, 0) ? MS_PAINT_DONE : MS_PAINT_FAILED;
        /* The mockup's: a track, and a thumb at least 6 px, placed by the top. */
        uint16_t th = (uint16_t)((BAR_H * ROWS + count / 2u) / count);
        if (th < 6) th = 6;
        uint16_t ty = (uint16_t)(BAR_Y0 + ((uint32_t)(BAR_H - th) * top + (count - ROWS) / 2u) / (count - ROWS));
        if (!mb_fill(BAR_X, BAR_Y0, BAR_X, BAR_Y0 + BAR_H - 1, pal[MP_TRACK])) return MS_PAINT_FAILED;
        return mb_fill(BAR_X, ty, BAR_X, (uint16_t)(ty + th - 1u), pal[MP_WHITE]) ? MS_PAINT_DONE : MS_PAINT_FAILED;
    }
    if (s == S_TITLE) {
        const uint8_t N = COLS;
        memset(cells, ' ', N);
        cells[N]       = '\0';
        char        nm[PROF_NAME + 1];
        const char *ic = title_icon(title_id), *tt = title_text(title_id);
        const uint8_t k = title_icon12();
        if (k != ICON12_NONE && c == 2)   /* 10-28: the icon in greys, its rows 1-15 as the text's */
            return icon12_paint(k, TEXT_X - 1u, 0, TICON_W, (uint16_t)(MT_CELL_H_L - geo()->title_r0), 1, geo()->title_r0,
                                pal[MP_WHITE])
                       ? MS_PAINT_DONE : MS_PAINT_FAILED;
        if (title_id >= T_PSLOT0 && title_id < T_PSLOT0 + PROF_SLOTS) {   /* P5b: a slot's page, its name */
            uint8_t rec[PROF_REC], s = (uint8_t)(title_id - T_PSLOT0);
            if (!prof_slot(s, rec)) rec[PR_FIELDS] = 0;
            prof_name(s, rec, nm);
            ic = icon_of(N_PROFILES);
            tt = nm;
        }
        size_t      ni = strlen(ic), n = strlen(tt);
        if (k != ICON12_NONE) ni = 2;   /* Large: the icon's two cells, painted by chunk 2; the text from cell 2 */
        else if (large() && ni + n > N && ni && ic[ni - 1u] == ' ') ni--;   /* Large: the icon's space goes first (the mock-up's) */
        memcpy(cells, ic, ni);
        memcpy(cells + ni, tt, n > N - ni ? N - ni : n);
        return text_piece(cells, 0, false, 0, 0, c, p, pal[MP_WHITE], 0, false, geo()->title_r0, k != ICON12_NONE, true,
                          false);
    }
    row_t x = row_at((uint8_t)(s - S_ROW0));
    if (x.kind == RK_MORE) return more_paint(x.line, (uint16_t)(ROW_Y0 + (s - S_ROW0) * ROW_H), c, p);   /* P1d */
    if (row_bulb(&x)) {   /* 10-27: chunk 0 the bulb, the row's own after it */
        if (c == 0) {   /* Large's top level: the model's mode (row_at()'s val) */
            bulb_ctx_t b = {x.node == N_POWER ? (uint8_t)(x.val & 3u) : (uint8_t)(x.node - N_POW0), geo()->bulb_dy};
            return mb_rows(BULB_X, (uint16_t)(ROW_Y0 + (s - S_ROW0) * ROW_H), BULB_CHUNK_W, ROW_H, bulb_row, &b)
                       ? MS_PAINT_DONE : MS_PAINT_FAILED;
        }
        c--;
    }
    if (c >= RULE_CHUNK && row_ruled(&x) && c == rule_chunk(&x)) {
        uint16_t y = (uint16_t)(ROW_Y0 + (s - S_ROW0) * ROW_H);
        return mb_fill(4, y, 123, y, pal[MP_GREY]) ? MS_PAINT_DONE : MS_PAINT_FAILED;
    }
    const bool band = x.kind == RK_NOTE && x.node == N_MUSIC && music_band_line(x.line);   /* 12-07 */
    if (c == 1u && x.kind == RK_NOTE && x.node == N_MUSIC && row_icon_colour(&x) != 0u) {   /* 12-07: the play icon */
        play_ctx_t k = {(uint8_t)(large() ? 12u : 10u), 2u, MB_PANEL(MENU_PLAY)};
        return mb_rows(TEXT_X, (uint16_t)(ROW_Y0 + (s - S_ROW0) * ROW_H), (uint16_t)(2u * mt_cell_w(face())), ROW_H, play_row, &k)
                   ? MS_PAINT_DONE : MS_PAINT_FAILED;
    }
    row_text(&x, cells);
    uint16_t fg = x.kind != RK_ITEM && x.kind != RK_VALUE ? pal[MP_WHITE]   /* a page's text, About's lines */
                : x.lit              ? pal[MP_LIT]
                : (x.node == N_BACK || x.node == N_EXIT) ? pal[MP_LEAVE]
                : x.node == N_PNEW && x.val ? pal[MP_GREY]   /* P5d: Save new, every slot saved */
                                     : pal[MP_DIM];
    /* The cursor (JD, 10-24): in the lit row's lead, in its own colour. */
    return text_piece(cells, (uint16_t)(ROW_Y0 + (s - S_ROW0) * ROW_H), true, x.lit ? (uint8_t)MT_CURSOR[0] : 0u,
                      pal[MP_CURSOR], c, p, fg, row_icon_colour(&x), row_bulb(&x), band && !large() ? 1u : 0u, false,
                      x.kind == RK_NOTE && x.node == N_MUSIC && x.line == 0u && large(),   /* the title bold, as the dashboard's */
                      band);
}

/* A Clock example's tick (10-25): the right half only, its cells 10-19 and
 * the trail, when nothing but the tick changed (clock_sig()); not Date,
 * whose text crosses the halves. A split row's right half is chunk 3.
 * Large's examples are left-aligned labels whose digits sit in both halves,
 * so they repaint whole. */
static uint8_t l_first(uint8_t s, uint16_t was, uint16_t now) {
    if (bulb_at(s)) {   /* 10-27: the same option before and after (RK_ITEM's kind and node, bits 8-15): its bulb stands */
        row_t    x    = row_at((uint8_t)(s - S_ROW0));
        /* Large's top-level Power row: the mode too (val, bits 4-7), or Fn+B would leave the old bulb */
        uint16_t mask = x.node == N_POWER ? 0xFFF0u : 0xFF00u;
        uint16_t mine = (uint16_t)(((1u << 14) | ((uint16_t)x.node << 8) | ((uint16_t)(x.val & 15u) << 4)) & mask);
        return (was & mask) == mine && (now & mask) == mine ? 1u : 0u;
    }
    if (large() || !is_row(s) || (was & 0xE000u) != 0x2000u || (now & 0xE000u) != 0x2000u) return 0;
    if (((was ^ now) & (uint16_t)~0x01FCu) != 0u || ((now >> 10) & 7u) == 4u) return 0;
    return row_split(s) ? 3u : 2u;
}
static const ms_layout_t L_LISTS[2] = {
    [MT_SMALL] = {S_ROW0 + ROWS_S, l_sig, l_chunks, l_pieces, l_paint, S_ROW0, ROWS_S, l_first},
    [MT_LARGE] = {S_ROW0 + ROWS_L, l_sig, l_chunks, l_pieces, l_paint, S_ROW0, ROWS_L, l_first},
};
static const ms_layout_t *l_list(void) { return &L_LISTS[face()]; }

/* --- The confirm geometry: Reset counters' two pages (the mockup: text at y
 * 22, 36, 72 and 86 under the title and the separator; Large's 24, 40, 80
 * and 96, geo()'s c_y). Each page's words in Small, then in Large (the
 * mock-up's confirmLines()). */
static const char *const c_lines[2][2][4] = {
    {{"Clear the health", "counters?", "Click: reset", "Hold: cancel"}, {"Counters reset.", "", "Click: back", ""}},
    {{"Clear health", "counters?", "Click: reset", "Hold: cancel"}, {"Counters reset.", "", "Click: back", ""}},
};
/* The bootloader item's (JD, 10-24; the words wait for his text pass): the
 * question, and the refusal on the battery's reserve. */
static const char *const boot_lines[2][2][4] = {
    {{"For a firmware", "update over USB.", "Click: enter", "Hold: cancel"}, {"Plug in first:", "the battery is low.", "Click: back", ""}},
    {{"For a firmware", "update via USB.", "Click: enter", "Hold: cancel"}, {"Plug in first:", "battery is low.", "Click: back", ""}},
};
/* Reset settings' (10-27; the words wait for JD's text pass): the question,
 * then done. The defaults are env_defaults()'s, what a flash leaves. */
static const char *const defaults_lines[2][2][4] = {
    {{"Back to defaults?", "Profiles are kept.", "Click: reset", "Hold: cancel"}, {"Settings reset.", "", "Click: back", ""}},
    {{"Use defaults?", "Profiles stay.", "Click: reset", "Hold: cancel"}, {"Settings reset.", "", "Click: back", ""}},
};
/* P3, Connection off BT (JD, 10-25: "a screen saying 'Switch to BT mode to
 * change Bluetooth settings' or such"): fixed, its lines at y 22, 36, 50 and
 * 86 so the sentence isn't split by the confirm pages' gap. */
static const char *const info_lines[2][4] = {{"Switch to BT mode to", "change Bluetooth", "settings.", "Click: back"},
                                             {"Slide to BT to", "change these", "settings.", "Click: back"}};
/* The Pairing page's lines by phase (PP_*); a NULL is the slot's line,
 * written below. The words wait for JD's text pass (MENU-TEXT.md). */
static const char *const pair_lines[2][6][3] = {{
    {NULL, "Getting ready...", "Click or hold: stop"},
    {"On the device, add", NULL, "Click or hold: stop"},   /* JD, 10-25: a phone or an iPad too; the band's exact advertised name */
    {NULL, "connected.", "Click: back"},
    {"Pairing ended.", "", "Click: back"},
    {"Pairing didn't", "start. Try again.", "Click: back"},
    {"The radio didn't", "confirm pairing.", "Click or hold: stop"},
}, {   /* Large's (the mock-up's; the last two, which it never modelled, worded to fit) */
    {NULL, "Getting ready", "Click: stop"},
    {"On the device,", NULL, "Click: stop"},
    {NULL, "connected.", "Click: back"},
    {"Pairing ended.", "", "Click: back"},
    {"Pairing didn't", "start. Retry.", "Click: back"},
    {"Radio didn't", "confirm pairing", "Click: stop"},
}};
static void pair_line(uint8_t slot, uint8_t phase, uint8_t i, char *out, size_t sz) {
    const char *s = i < 3 ? pair_lines[large()][phase][i] : "";
    if (s) snprintf(out, sz, "%s", s);
    else if (phase == PP_OPEN) snprintf(out, sz, large() ? "add AK820 5.1-%u" : "AK820 5.1-%u", (unsigned)(slot + 1u));
    else snprintf(out, sz, "Bluetooth %u%s", (unsigned)(slot + 1u), phase == PP_DONE ? " is" : "");
}
/* P5b's confirms, the slot's name in the question (the words wait for JD's
 * text pass). "Replace " or "Delete " and "?" leave 12 for the name. */
static void pconfirm_line(uint8_t node, uint8_t slot, uint8_t i, char *out, size_t sz) {
    static const char *const tail[2][3] = {{"with these settings?", "Click: replace", "Hold: cancel"},
                                           {"", "Click: delete", "Hold: cancel"}};
    static const char *const tail_l[2][3] = {{"Save over", "", "Click: save"}, {"Delete", "", "Click: delete"}};
    const bool del = node == N_PDELETE, w = large();   /* Large: the verb, then the name and its "?" (the mock-up's) */
    if (w ? i != 1u : i != 0u) {
        snprintf(out, sz, "%s", w ? (i == 3u ? "Hold: cancel" : tail_l[del][i % 3u]) : tail[del][(i - 1u) % 3u]);
        return;
    }
    char    nm[PROF_NAME + 1];
    uint8_t rec[PROF_REC];
    if (!prof_slot(slot, rec)) rec[PR_FIELDS] = 0;
    prof_name(slot, rec, nm);
    snprintf(out, sz, w ? "%s?" : del ? "Delete %s?" : "Replace %s", nm);
}
static uint16_t c_sig(uint8_t s) {
    if (s == 0) return title_id;
    if (s == 1) return 1;
    uint8_t n = cur()->node;
    if (n == N_CONNINFO) return (uint16_t)(0x8000u | (uint16_t)(s - 2u));
    if (n == N_PRENAME) return rename_sig((uint8_t)(s - 2u));   /* P5c */
    if (n == N_PSAVE || n == N_PDELETE)   /* P5b: the slot's (its name repaints at the layout change) */
        return (uint16_t)((n == N_PSAVE ? 0x300u : 0x400u) | ((uint16_t)cur()->cursor << 4) | (uint16_t)(s - 2u));
    if (n == N_PAIRING) {
        uint8_t slot = cur()->cursor;
        return (uint16_t)(0xA000u | ((uint16_t)slot << 8) | ((uint16_t)pair_phase(slot) << 4) | (uint16_t)(s - 2u));
    }
    return (uint16_t)((n == N_BOOT ? 0x200u : n == N_DEFAULTS ? 0x700u : 0x100u) | ((uint16_t)confirm_page << 4) |
                      (uint16_t)(s - 2u));
}
static uint8_t c_chunks(uint8_t s) { return s == 1 ? 1 : s == 0 ? title_chunks() : 2; }
static uint8_t c_pieces(uint8_t s, uint8_t c) { return l_pieces(s == 1 ? S_SEP : S_TITLE, c); }
static ms_paint_t c_paint(uint8_t s, uint8_t c, uint8_t p) {
    if (s <= 1) return l_paint(s, c, p);
    char          cells[COLS_S + 1], buf[24];
    uint8_t       node = cur()->node, i = (uint8_t)(s - 2u);
    const uint8_t N = COLS, w = large() ? 1u : 0u;
    memset(cells, ' ', N);
    cells[N] = '\0';
    if (node == N_CONNINFO) snprintf(buf, sizeof buf, "%s", info_lines[w][i]);
    else if (node == N_PAIRING) pair_line(cur()->cursor, pair_phase(cur()->cursor), i, buf, sizeof buf);
    else if (node == N_PSAVE || node == N_PDELETE) pconfirm_line(node, cur()->cursor, i, buf, sizeof buf);
    else if (node == N_PRENAME) rename_line(i, buf, sizeof buf);   /* P5c */
    else snprintf(buf, sizeof buf, "%s",
                  (node == N_BOOT ? boot_lines : node == N_DEFAULTS ? defaults_lines : c_lines)[w][confirm_page & 1u][i]);
    size_t n = strlen(buf);
    memcpy(cells, buf, n > N ? N : n);
    return text_piece(cells, (node == N_CONNINFO ? geo()->info_y : geo()->c_y)[i], false, 0, 0, c, p, pal[MP_WHITE], 0, false, 0,
                      false, false, false);
}
static const ms_layout_t L_CONFIRM = {6, c_sig, c_chunks, c_pieces, c_paint, 0, 0, 0};

/* --- The editors (P1b; C8's geometry) ----------------------------------------
 * Range: the title, the separator, the bar as 7 column bands, the value, the
 * three hints. Hue: the title, the separator, the envelope as 16 column
 * bands, the value, the hints. The bands come first, so the bar or the marker
 * moves at once and the number follows (as the scrollbar leads the rows).
 * Each band is one piece (<= 336 B) of generated pixels; its signature names
 * every pixel it paints. */
#define BAR_X0  13          /* the outline: x 13-114, y 51-60 (Large's 56-65) */
#define BAR_X1  114
#define BAR_YT  (geo()->bar_yt)
#define BAR_YB  (BAR_YT + BAR_HT - 1u)
#define BAR_BW  16          /* bands of 16 columns, the last 6 */
#define BAR_N   7
#define ENV_Y0  (geo()->env_y0)   /* the envelope: x 0-127, y 20-40 (Large's 22-42) */
#define ENV_Y1  (ENV_Y0 + ENV_H - 1u)
#define ENV_BW  8
#define ENV_N   16
#define STRIP_X0 4          /* the strip: x 4-123, y 22-35 (Large's 24-37) */
#define STRIP_X1 123
#define STRIP_YT (geo()->strip_yt)
#define STRIP_YB (STRIP_YT + 13)
#define VAL_X   14          /* the value: 10 big cells, centred */
#define VAL_CELLS 10
#define HINT_Y0 (geo()->hint_y0)
static const char *const hint_lines[3] = {"Turn: change", "Click: save", "Hold: cancel"};

static uint8_t e_bands(void) { return is_hue_editor(cur()->node) ? ENV_N : BAR_N; }
static uint8_t e_value_slot(void) { return (uint8_t)(2u + e_bands()); }
static uint8_t e_range_max(void) {
    uint8_t n = cur()->node;
    return n == N_SCREEN ? (uint8_t)MENU_LCD_MAX : is_ind_editor(n) ? (uint8_t)ENV_IND_MAX : 255u;
}

/* The bar's fill edge: the first column not filled, 14 (empty) to 114 (full). */
static uint8_t bar_edge(void) {
    uint16_t max = e_range_max();
    return (uint8_t)(BAR_X0 + 1u + (me_value() * 100u + max / 2u) / max);
}
/* The marker's column for the hue it shows: Second color's lands at hue +
 * speed. 4 + round(a * 120 / 256): 4-124. */
static uint8_t marker_x(void) {
    uint8_t a = me_value();
    if (cur()->node == N_SPEED) {
        env_rgb_t c;
        env_rgb_get(&c);
        a = (uint8_t)(c.h + a);
    }
    return (uint8_t)(STRIP_X0 + (a * 120u + 128u) / 256u);
}
/* A hue at full saturation and value, RGB565, by QMK's own arithmetic
 * (quantum/color.c's hsv_to_rgb_impl() with s = v = 255), so the strip's
 * colours are the keys' (codex, P1b's code review). */
static uint16_t hue565(uint8_t h) {
    uint8_t region = (uint8_t)(h * 6u / 255u), rem = (uint8_t)((h * 2 - region * 85) * 3);
    uint8_t q = (uint8_t)((255u * (255u - ((255u * rem) >> 8))) >> 8);
    uint8_t t = (uint8_t)((255u * (255u - ((255u * (255u - rem)) >> 8))) >> 8);
    uint8_t r, g, b;
    switch (region) {
        case 6:
        case 0:  r = 255; g = t; b = 0; break;
        case 1:  r = q; g = 255; b = 0; break;
        case 2:  r = 0; g = 255; b = t; break;
        case 3:  r = 0; g = q; b = 255; break;
        case 4:  r = t; g = 0; b = 255; break;
        default: r = 255; g = 0; b = q; break;
    }
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

/* The bands' rows, filled a row at a time in panel order (MB_PANEL): a
 * precomputed row copied, then the few pixels that differ set. */
typedef struct { uint8_t x0, edge; uint16_t grey, white; } bar_ctx_t;
static void bar_row(const void *v, uint16_t row, uint16_t *px, uint16_t w) {
    const bar_ctx_t *c = v;
    const uint16_t   y = (uint16_t)(BAR_YT + row);
    for (uint16_t i = 0; i < w; i++) {
        const uint16_t x = (uint16_t)(c->x0 + i);
        px[i] = (y == BAR_YT || y == BAR_YB || x == BAR_X0 || x == BAR_X1) ? c->grey : x < c->edge ? c->white : 0u;
    }
}
typedef struct { uint8_t x0, mx; uint16_t white, tri; uint16_t col[ENV_BW]; } env_ctx_t;
static void env_row(const void *v, uint16_t row, uint16_t *px, uint16_t w) {
    const env_ctx_t *c = v;
    const int16_t    y = (int16_t)(ENV_Y0 + row), rel = (int16_t)(c->mx - c->x0);
    if (y >= STRIP_YT && y <= STRIP_YB) memcpy(px, c->col, (size_t)w * 2u);   /* the strip; 0 outside it */
    else memset(px, 0, (size_t)w * 2u);
    if (y >= (int16_t)(ENV_Y1 - 2)) {   /* the triangle: 5, 3, 1 */
        int16_t half = (int16_t)(2 - (y - (int16_t)(ENV_Y1 - 2)));
        for (int16_t d = (int16_t)-half; d <= half; d++)
            if (rel + d >= 0 && rel + d < (int16_t)w) px[rel + d] = c->tri;
    } else if (rel >= 0 && rel < (int16_t)w)
        px[rel] = c->white;   /* the line, y 20-37 (Large's 22-39) */
}

/* A band's signature: the bar's, where the edge falls in it (the outline and
 * the background are fixed); the envelope's, the marker's centre relative to
 * it, -2..9 (the triangle reaches two columns either side), or none. */
static uint16_t band_sig(uint8_t k) {
    if (!is_hue_editor(cur()->node)) {
        int16_t x0 = (int16_t)(BAR_X0 + k * BAR_BW), w = k + 1 == BAR_N ? (int16_t)(BAR_X1 - x0 + 1) : BAR_BW;
        int16_t st = (int16_t)(bar_edge() - x0);
        if (st < 0) st = 0;
        if (st > w) st = w;
        return (uint16_t)(0x4000u | ((uint16_t)k << 5) | (uint16_t)st);
    }
    int16_t rel = (int16_t)(marker_x() - k * ENV_BW);
    return (uint16_t)(0x8000u | ((uint16_t)k << 5) | (rel >= -2 && rel <= 9 ? (uint16_t)(rel + 3) : 0u));
}
static ms_paint_t band_paint(uint8_t k) {
    if (!is_hue_editor(cur()->node)) {
        bar_ctx_t c = {(uint8_t)(BAR_X0 + k * BAR_BW), bar_edge(), MB_PANEL(pal[MP_GREY]), MB_PANEL(pal[MP_WHITE])};
        uint16_t  w = k + 1 == BAR_N ? (uint16_t)(BAR_X1 - c.x0 + 1u) : BAR_BW;
        return mb_rows(c.x0, BAR_YT, w, BAR_YB - BAR_YT + 1u, bar_row, &c) ? MS_PAINT_DONE : MS_PAINT_FAILED;
    }
    env_ctx_t c = {(uint8_t)(k * ENV_BW), marker_x(), MB_PANEL(pal[MP_WHITE]), MB_PANEL(pal[MP_LIT]), {0}};
    for (uint8_t i = 0; i < ENV_BW; i++) {
        uint16_t x = (uint16_t)(c.x0 + i);
        if (x >= STRIP_X0 && x <= STRIP_X1) c.col[i] = MB_PANEL(hue565((uint8_t)(((x - STRIP_X0) * 256u + 60u) / 120u)));
    }
    return mb_rows(c.x0, ENV_Y0, ENV_BW, ENV_Y1 - ENV_Y0 + 1u, env_row, &c) ? MS_PAINT_DONE : MS_PAINT_FAILED;
}

/* The value, centred in its 10 big cells. */
static void value_cells(char *out) {
    char b[12];
    fmt_value(cur()->node, me_value(), b, sizeof b);
    size_t n = strlen(b), at = n < VAL_CELLS ? (VAL_CELLS - n) / 2u : 0u;
    memset(out, ' ', VAL_CELLS);
    out[VAL_CELLS] = '\0';
    memcpy(out + at, b, n > VAL_CELLS ? VAL_CELLS : n);
}

static uint16_t e_sig(uint8_t s) {
    if (s == S_TITLE) return title_id;
    if (s == S_SEP) return 1;
    uint8_t vs = e_value_slot();
    if (s < vs) return band_sig((uint8_t)(s - 2u));
    if (s == vs) return (uint16_t)(((uint16_t)field_of(cur()->node) << 8) | me_value());
    return (uint16_t)(0x100u | (s - vs));   /* a hint: fixed */
}
static uint8_t e_chunks(uint8_t s) {
    if (s == S_SEP) return 1;
    uint8_t vs = e_value_slot();
    if (s >= 2 && s < vs) return 1;
    return s == vs ? VAL_CELLS : s == S_TITLE ? title_chunks() : 2;   /* the value: a glyph a chunk; the title and the hints: half rows */
}
static uint8_t e_pieces(uint8_t s, uint8_t c) {
    uint8_t vs = e_value_slot();
    if (s == S_SEP || (s >= 2 && s <= vs)) return 1;
    return l_pieces(S_TITLE, c);
}
static ms_paint_t e_paint(uint8_t s, uint8_t c, uint8_t p) {
    if (s <= S_SEP) return l_paint(s, c, p);
    uint8_t vs = e_value_slot();
    if (s < vs) return band_paint((uint8_t)(s - 2u));
    if (s == vs) {
        char cells[VAL_CELLS + 1];
        value_cells(cells);
        uint16_t y = geo()->val_y[is_hue_editor(cur()->node) ? 1 : 0];
        return mb_glyph_big(cells[c], (uint16_t)(VAL_X + c * MB_BIG_W), y) ? MS_PAINT_DONE : MS_PAINT_BUSY;
    }
    char        cells[COLS_S + 1];
    const char *ln = hint_lines[s - vs - 1u];
    memset(cells, ' ', COLS);
    cells[COLS] = '\0';
    memcpy(cells, ln, strlen(ln));
    return text_piece(cells, (uint16_t)(HINT_Y0 + (s - vs - 1u) * ROW_H), false, 0, 0, c, p, pal[MP_WHITE], 0, false, 0,
                      false, false, false);
}
static const ms_layout_t L_RANGE = {2 + BAR_N + 1 + 3, e_sig, e_chunks, e_pieces, e_paint, 0, 0, 0};
static const ms_layout_t L_HUE   = {2 + ENV_N + 1 + 3, e_sig, e_chunks, e_pieces, e_paint, 0, 0, 0};
_Static_assert(2 + ENV_N + 1 + 3 <= MS_MAX_SLOTS, "the hue editor's slots");
_Static_assert(ENV_BW * ENV_H * 2 <= MB_PASS_BYTES && BAR_BW * BAR_HT * 2 <= MB_PASS_BYTES, "a band is one piece, in both faces");

/* --- Navigation -------------------------------------------------------------- */

static void retitle(uint32_t now);
static bool sync_model(void);
static uint32_t last_idle;   /* menu_tick's latest idle time, for retitle() between ticks */

static void push(uint8_t node, uint8_t cursor) {
    if (depth >= sizeof stack / sizeof stack[0]) return;   /* four deep at most: P5b's confirms */
    stack[depth++] = (frame_t){node, cursor, (uint8_t)(cursor / ROWS * ROWS)};
}
static void flash(uint8_t id, uint32_t now) {
    flash_id = id;
    flash_t0 = (uint16_t)now;
}

void menu_open(uint32_t now) {
#ifdef MENU_PROBE
    menu_probe_closed();   /* 11-04: the backstop to do_close()'s release: a new session inherits no pattern */
#endif
    depth        = 0;
    last_idle    = 0;   /* the opening is knob input */
    flash_id     = 0;
    confirm_page = 0;
    model_power  = env_power_mode();
    model_clock  = env_clock_mode();
    model_music  = env_music_mode();
    model_link   = env_link();
    model_pf     = env_bt_pair_facts();
    (void)me_take_pending();   /* changes from before the session aren't its targets */
    pv = PV_LIVE;              /* P5e: the panel's release rolled any preview back */
    push(N_TOP, 0);
    title_id = T_TOP;
    retitle(now);
    ms_set_layout(l_list(), true);
}

void menu_return_from_diag(uint32_t now) {
#ifdef MENU_PROBE
    menu_probe_closed();   /* the probe's pattern never outlives the page that set it, Fn+D's round trip included (F-043) */
#endif
    depth        = 0;
    last_idle    = 0;
    flash_id     = 0;
    confirm_page = 0;
    model_power  = env_power_mode();
    model_clock  = env_clock_mode();
    model_music  = env_music_mode();
    model_link   = env_link();
    model_pf     = env_bt_pair_facts();
    (void)me_take_pending();
    pv = PV_LIVE;
    push(N_TOP, row_index(N_TOP, N_DIAG));   /* Diagnostics' row, wherever it is */
    push(N_DIAG, DIAG_ROW_HEALTH);
    title_id = T_DIAG;
    retitle(now);
    ms_set_layout(l_list(), true);
}

void menu_invalidate(void) { ms_invalidate_all(); }

/* 10-28: the face changed under an open menu (menu_font_set() in menu_ops.c
 * calls it only while the configuration menu holds the panel): each frame
 * pages afresh by the new row count, a page of text from its first line
 * (Help and About wrap differently in each face), and the current page's
 * layout in the new face, cleared in bands, every slot repainted. */
void menu_refont(void) {
    if (!depth) return;
    for (uint8_t i = 0; i < depth; i++) {
        frame_t *f = &stack[i];
        f->top     = is_page(f->node) ? 0u : (uint8_t)(f->cursor / ROWS * ROWS);
    }
    menu_reclear();
}

/* The current page's layout again, cleared in bands, every slot repainted,
 * where it is: menu_refont()'s end, and (12-10) an orientation change, which
 * keeps each page's place (a page of text, More info's QR code: codex, the
 * code's second review, 5). */
void menu_reclear(void) {
    if (!depth) return;
    uint8_t n = cur()->node;
    ms_set_layout(is_confirm(n) ? &L_CONFIRM : is_editor(n) ? (is_hue_editor(n) ? &L_HUE : &L_RANGE) : l_list(), true);
}

/* A screen change within the list geometry: a retarget. Into or out of
 * Reset counters: a layout change (its clear). */
static void show(bool to_confirm, bool from_confirm, uint32_t now) {
    retitle(now);
    if (to_confirm) ms_set_layout(&L_CONFIRM, false);
    else if (from_confirm) ms_set_layout(l_list(), false);
    else ms_retarget();
}

static void open_about(uint32_t now) {
    env_about(&pg.snap);
    push(N_ABOUT, 0);
    retitle(now);
    /* A new snapshot: About's rows repaint whatever their signature (a
     * committed row from an earlier visit could equal it). No clear. */
    ms_invalidate_rows(S_ROW0, ROWS);
    ms_retarget();
}

static menu_result_t pop(uint32_t now) {
    if (depth <= 1) return MENU_CLOSE;
    uint8_t from = cur()->node;
    if (is_editor(from) || is_preview(from)) me_cancel();   /* never leave an edit open (a no-op once saved) */
    if (from == N_PROFILES) pv_show(PV_LIVE);                /* P5e: out of Profiles, the live settings */
#ifdef MENU_PROBE
    if (from == N_PROBE) pr_leave();                         /* 11-04: its pattern goes */
#endif
    depth--;
    if (cur()->node == N_PSLOT) pv_show(pslot);              /* P5e: back from a confirm, its profile again */
    /* P5d: back on its row, wherever a host's write moved it; in range either way */
    if (from == N_PSLOT && pfs_valid(pslot)) cur()->cursor = (uint8_t)(1u + pfs_rank(pslot));
    prof_list_fit(cur());
    if (is_editor(from)) {   /* back to its list: a layout change, both ways (ms_set_layout's clear) */
        retitle(now);
        ms_set_layout(l_list(), false);
    } else
        show(false, is_confirm(from), now);
    return MENU_NONE;
}

/* P5b: a profile action's outcome, as the title's flash. */
static void prof_outcome(uint8_t st, uint8_t ok, uint32_t now) {
    flash(st == PROF_OK                  ? ok
          : st == PROF_OK_EFFECT_SKIPPED ? T_LOADED_NOFX
          : st == PROF_BUSY              ? T_PBUSY
                                         : T_SAVE_FAILED,
          now);
}
/* A page that shows names, which the rows' signatures don't carry: entered,
 * those slots repaint whatever their signature, as About's do. */
static void enter_named(uint8_t first, uint8_t n, uint32_t now) {
    retitle(now);
    ms_invalidate_rows(S_TITLE, 1);
    ms_invalidate_rows(first, n);
    ms_retarget();
}

/* P1b: an editor opens on its field's edit, its own layout. */
static void open_editor(uint8_t node, uint32_t now) {
    me_open(field_of(node));
    ft_have = false;
    push(node, 0);
    retitle(now);
    ms_set_layout(is_hue_editor(node) ? &L_HUE : &L_RANGE, false);
}

/* A 0-255 value as its percentage (fmt_value's rounding), and the value
 * that shows a percentage: pct_of(val_of_pct(p)) == p for every p. */
static int16_t pct_of(int16_t v) { return (int16_t)((v * 100 + 127) / 255); }
static int16_t val_of_pct(int16_t p) { return (int16_t)((p * 255 + 50) / 100); }

/* A turn in an editor: the field's next value, previewed. The step by the
 * spin (menu.h's tiers; the mockup's rule and codex's predicate were two
 * tiers): a fast turn is two or more detents in one input, or one within
 * MENU_FAST_MS of the editor's last turn; a medium one within MENU_MED_MS;
 * a slow detent is the finest step the value shows (JD, 10-25:
 * "micro-adjustments by one value/percent"): a hue's unit, a level, or the
 * next percentage of a 0-255 value. A range clamps; a hue wraps. The
 * Screen's levels are 0-100 since P2b, as the indicators'. */
static void edit_turn(int8_t turns, uint32_t now) {
    uint32_t gap  = ft_have ? (uint32_t)(now - ft_last) : UINT32_MAX;
    bool     fast = turns >= 2 || turns <= -2 || gap < MENU_FAST_MS;
    bool     med  = !fast && gap < MENU_MED_MS;
    ft_have       = true;
    ft_last       = now;
    uint8_t node  = cur()->node;
    int16_t v     = me_value();
    int16_t step_pct = fast ? MENU_FAST_PCT : (med ? MENU_MED_PCT : 1);
    int16_t step_hue = fast ? MENU_FAST_HUE : (med ? MENU_MED_HUE : 1);
    if (is_hue_editor(node))
        v = (int16_t)((v + turns * step_hue) & 255);
    else if (node == N_SCREEN || is_ind_editor(node)) {   /* levels 0-100: the Screen's, the indicators' */
        int16_t max = e_range_max();
        v = (int16_t)(v + turns * step_pct);
        if (v < 0) v = 0;
        if (v > max) v = max;
    } else {   /* a 0-255 value shown as a percentage */
        int16_t p = (int16_t)(pct_of(v) + turns * step_pct);
        if (p < 0) p = 0;
        if (p > 100) p = 100;
        v = val_of_pct(p);
    }
    me_preview((uint8_t)v);
    ms_retarget();
}

#ifdef MENU_PROBE
/* --- 11-04, dev builds: the Floor probe ------------------------------------------
 * Stage 6's floor per colour (plans/ROW-ISR-PLAN.md, "The floor is measured
 * first, per colour") by hand at the board (JD: "can I manually drive that
 * somehow? Can we stick something in the menus"): every LED on one colour at
 * the ticks shown, the bytes raw to the driver (env_probe(): dev op 28 sub
 * 3's pattern, index 254, past the CIE table and the value; on the devprobe
 * flavour a byte is its pulse width in ticks, on dev the usual 4.6875).
 * A row's click takes the knob, its value in angle brackets, and a click
 * gives the knob back: Color's turns go round red, green, blue (JD, 12:3x
 * 11-04: a colour change without a click, since a held key brightens the
 * LEDs above and below it in its column, the scan's microsecond on the
 * deselected rail, and the click is a key); Ticks' turns are a tick each, 0
 * to 255 without wrapping. Split's click (14:0x) turns the split on: the
 * left half of the board (columns 0-7) at Color and Ticks, the right half
 * (8-14) at Color R and Ticks R, two fields abutting for the per-colour
 * gain by eye (one side's ticks turned until the halves match); off, every
 * LED at Color and Ticks. The page opens dark (red at 0), and leaving
 * it, or the session closing (menu_probe_closed(): at panel_owner.c's
 * do_close(), at menu_open() and at Fn+D's return as backstops, and each
 * pass without a session in menu_ops.c), releases the pattern to the
 * effect; the release is of the page's own, a pattern the host set after
 * it stands (menu_env.h). Nothing is saved. The pattern rides the render,
 * so it needs an effect rendering (RGB on, not NONE). The Write test (10-27)
 * had these slots until 11-04. */
static bool pr_live;   /* the pattern is this page's: released on every way out */
static void pr_apply(void) {
    uint8_t c[3] = {0, 0, 0}, d[3] = {0, 0, 0};
    c[pg.pr.colour % 3u]  = pg.pr.ticks;
    d[pg.pr.colour2 % 3u] = pg.pr.ticks2;
    if (pg.pr.split) env_probe_split(c[0], c[1], c[2], d[0], d[1], d[2]);
    else env_probe(c[0], c[1], c[2]);
    pr_live = true;
}
static void pr_leave(void) {
    pg.pr.editing = 0;
    menu_probe_closed();
}
void menu_probe_closed(void) {
    if (!pr_live) return;
    env_probe_off();
    pr_live = false;
}
static void pr_click(uint8_t i) {   /* the row's click takes the knob, or gives it back; Split's toggles it */
    if (i == PR_SPLIT) {
        pg.pr.split = (uint8_t)!pg.pr.split;
        pr_apply();
    } else {
        pg.pr.editing = pg.pr.editing == i ? 0u : i;
    }
}
static void pr_turn(int8_t turns) {   /* the captured row's: a colour round, ticks clamped */
    uint8_t *colour = pg.pr.editing == PR_COLOUR ? &pg.pr.colour : pg.pr.editing == PR_COLOUR2 ? &pg.pr.colour2 : NULL;
    uint8_t *ticks  = pg.pr.editing == PR_TICKS ? &pg.pr.ticks : pg.pr.editing == PR_TICKS2 ? &pg.pr.ticks2 : NULL;
    if (colour) {
        int16_t c = (int16_t)((*colour + turns) % 3);
        *colour   = (uint8_t)(c < 0 ? c + 3 : c);
    } else if (ticks) {
        int16_t t = (int16_t)(*ticks + turns);
        *ticks    = (uint8_t)(t < 0 ? 0 : t > 255 ? 255 : t);
    } else {
        return;
    }
    pr_apply();
}
#endif

static menu_result_t activate(uint32_t now) {
    frame_t *f = cur();
    uint8_t  val, node = row_node(f->node, f->cursor, &val);
    if (node == N_NONE) return MENU_NONE;
    if (node == N_BACK) {
        if (is_choice(f->node)) flash(T_CANCELLED, now);   /* a previewing choice's: pop() cancels it */
        return pop(now);
    }
    if (is_preview(f->node)) {   /* P1b: save the option under the cursor (already previewed) */
        me_preview(option_value(node, val));
        me_save();
        flash(T_SAVED, now);
        return pop(now);
    }
    if (is_choice(f->node)) {   /* commit the option under the cursor */
        uint8_t i = (uint8_t)(f->cursor - 1u);
        if (f->node == N_POWER) { env_power_set(i); model_power = i; }
        else if (f->node == N_BATT) env_batt_view_set((uint8_t)(i + 1u));   /* P4: row i is view i + 1 */
        else if (f->node == N_MUSIC) { env_music_set(i); model_music = i; }  /* 12-07: row i is value i */
        else { env_clock_set(clock_enum[i]); model_clock = clock_enum[i]; }
        flash(T_SAVED, now);
        return pop(now);
    }
    switch (node) {
        case N_POWER:
        case N_CLOCK:
        case N_BATT:
        case N_MUSIC:
            if (node == N_CLOCK || node == N_MUSIC) {
                /* About's bytes: read afresh. Its examples repaint whole:
                 * rows a quick re-entry left committed could alias (codex). */
                pg.clk.have = false;
                ms_invalidate_rows(S_ROW0 + 1u, node == N_MUSIC ? (uint8_t)(ROWS - 1u) : CLOCK_EXAMPLES);   /* Music's preview too */
            }
            if (node == N_BATT) {
                /* Its rows repaint whole, as the Clock's: a quick re-entry
                 * can find a row's last text still committed with a
                 * signature the new text's hashes to (codex, Both's fix). */
                env_batt_t b;
                env_batt_facts(&b);
                pg.batt_class = batt_class(&b);
                ms_invalidate_rows(S_ROW0 + 1u, ROWS - 1u);
            }
            push(node, saved_row(node));
            show(false, false, now);
            return MENU_NONE;
        case N_EFFECT:
        case N_LIGHTS:   /* P1b: a previewing choice opens its edit, then on the saved option */
        case N_FONT:     /* 10-28: its preview's edit, the saved face shown */
            me_open(field_of(node));
            push(node, saved_row(node));
            show(false, false, now);
            return MENU_NONE;
        case N_SCREEN:
        case N_BRIGHT:
        case N_HUE:
        case N_SAT:
        case N_SPEED:
        case N_LOCKS:
        case N_CHGL:
            open_editor(node, now);
            return MENU_NONE;
        case N_DIAG:
        case N_HELP:
        case N_LIGHT:
        case N_IND:
#ifdef MENU_PROBE
        case N_PROBE:
            if (node == N_PROBE) {   /* 11-04: opens dark, red at 0 */
                memset(&pg.pr, 0, sizeof pg.pr);
                pr_apply();
            }
#endif
            push(node, 1);
            show(false, false, now);
            return MENU_NONE;
#ifdef MENU_PROBE
        case N_PROW:
            pr_click(val);
            return MENU_NONE;
#endif
        case N_CONN:   /* P3: the slots on BT, the cursor on the current one; off it, JD's page */
            if (on_bt()) {
                push(N_CONN, (uint8_t)(1u + (link_slot() > 2u ? 0u : link_slot())));
                show(false, false, now);
            } else {
                push(N_CONNINFO, 0);
                show(true, false, now);
            }
            return MENU_NONE;
        case N_BT0:
        case N_BT1:
        case N_BT2: {   /* the tap's select; nothing for the current slot while linked or linking, on a live select */
            uint8_t slot = (uint8_t)(node - N_BT0), st = link_state();
            /* A lost select re-selects whatever the state reads: a stale
             * CONNECTED can stand over one that never got through (codex). */
            if (slot == link_slot() && !(model_pf & ENV_PF_SEL_LOST) &&
                (st == ENV_LINK_CONNECTED || st == ENV_LINK_LINKING)) {
                env_bt_pair_cancel();   /* nothing sent, but a pending pair or a key's hold is superseded (codex) */
                (void)sync_model();
                flash((uint8_t)(T_ALREADY_BT1 + slot), now);
            } else {
                env_bt_select(slot);
                (void)sync_model();
                flash((uint8_t)(T_NOW_BT1 + slot), now);
            }
            retitle(now);
            ms_retarget();
            return MENU_NONE;
        }
        case N_PAIRNOW: {   /* the current slot (JD, 10-25), straight to its page; Connection's cursor on its row */
            uint8_t slot = link_slot() > 2u ? 2u : link_slot();
            env_bt_pair(slot);
            (void)sync_model();
            f->cursor = (uint8_t)(1u + slot);
            push(N_PAIRING, slot);
            retitle(now);
            ms_set_layout(&L_CONFIRM, false);
            return MENU_NONE;
        }
        case N_ABOUT:
            open_about(now);
            return MENU_NONE;
        case N_ORIENT:   /* 12-10: flipped at once, saved; the panel's owner (the menu) repaints in the new one */
            env_orient_set(env_flipped() ? ENV_ORIENT_STANDARD : ENV_ORIENT_FLIPPED);
            retitle(now);
            ms_retarget();
            return MENU_NONE;
        case N_PROFILES: {   /* P5b: the cursor on the active slot; not while a host restore is open */
            if (prof_restore_open()) {
                flash(T_PBUSY, now);
                retitle(now);
                ms_retarget();
                return MENU_NONE;
            }
            uint8_t a = pfs_active();   /* P5d: on the active slot's row, else the first (Save new, none saved) */
            push(N_PROFILES, (uint8_t)(1u + (a < PROF_SLOTS ? pfs_rank(a) : 0u)));
            enter_named(S_ROW0 + 1u, ROWS - 1u, now);
            return MENU_NONE;
        }
        case N_PSLOT: {   /* a saved slot: its page, on Load */
            uint8_t rec[PROF_REC];
            if (!prof_slot(val, rec)) {   /* emptied since the snapshot (the host's): the list as it now is */
                retitle(now);
                ms_retarget();
                return MENU_NONE;
            }
            pslot = val;
            pv_show(val);   /* P5e: at once, not after a rest: a click is deliberate */
            push(N_PSLOT, 1);
            enter_named(S_ROW0 + PSUM_ROW0, PSUM_LINES, now);
            return MENU_NONE;
        }
        case N_PNEW: {   /* P5d: the live settings into the first free slot as Profile n, which becomes the active one */
            pv_show(PV_LIVE);   /* P5e: the live settings, not a preview's */
            /* The free slot from the snapshot, read afresh this pass (the
             * input marked it stale), and on success the snapshot set, not
             * read again: the board's pass for this click was 22 ms, its
             * three writes, the reads and a paint piece (P5d). */
            uint8_t v = (uint8_t)pfs_get(), s = 0;
            while (s < PROF_USER && ((v >> s) & 1u)) s++;
            if (s >= PROF_USER) {   /* 10-27: seven, the eighth record the last */
                flash(T_PFULL, now);
            } else {
                uint8_t st = prof_save(s, NULL);
                prof_outcome(st, T_SAVED, now);
                if (st == PROF_OK) {   /* saved from the live settings: active, no `*`; its row the cursor's */
                    pfs       = (uint16_t)(v | (1u << s) | ((uint16_t)s << 8));
                    f->cursor = (uint8_t)(1u + pfs_rank(s));
                    f->top    = (uint8_t)(f->cursor / ROWS * ROWS);
                } else {
                    pfs_flags |= PFS_STALE;
                }
            }
            retitle(now);
            ms_retarget();
            return MENU_NONE;
        }
        case N_PLOAD: {   /* commits like a choice: back to Profiles, where the check moves */
            pv_show(PV_LIVE);   /* P5e: the live settings back first: Load applies over them, as with no preview (codex) */
            uint8_t st = prof_load(pslot);
            if (st == PROF_OK || st == PROF_OK_EFFECT_SKIPPED) {
                pv          = pslot;   /* P5e: the live settings are its now: nothing to preview on its row */
                model_clock = env_clock_mode();   /* the latched model, as a choice's commit sets it */
                model_music = env_music_mode();   /* 12-07: the record's Music with its clock */
                prof_outcome(st, T_LOADED, now);
                return pop(now);
            }
            if (st == PROF_INVALID) return pop(now);   /* emptied meanwhile (the host's) */
            pv_show(pslot);   /* refused: its preview again */
            prof_outcome(st, T_LOADED, now);
            retitle(now);
            ms_retarget();
            return MENU_NONE;
        }
        case N_PRENAME:   /* P5c: its page, the name as it is; the keys wait until they're all up */
            rename_open(pslot, now);
            return MENU_NONE;
        case N_PSAVE:
        case N_PDELETE:   /* overwriting and deleting ask first (Decided 5) */
            if (node == N_PSAVE) pv_show(PV_LIVE);   /* P5e: Save's confirm shows what it would save */
            push(node, pslot);
            show(true, false, now);
            return MENU_NONE;
        case N_EXIT:
            return MENU_CLOSE;
        case N_HEALTH: return MENU_DIAG_HEALTH;
        case N_RESET:
        case N_BOOT:
        case N_DEFAULTS:
            confirm_page = 0;
            push(node, 0);
            show(true, false, now);
            return MENU_NONE;
        default:
            if (is_topic(node) || node == N_MORE) {
                push(node, 0);
                cur()->top = 0;
                show(false, false, now);
            }
            return MENU_NONE;
    }
}

/* The latched model, read fresh (Fn+B, Fn+C; P3: the link and the pairing
 * facts). True: it changed. */
static bool sync_model(void) {
    uint8_t p = env_power_mode(), c = env_clock_mode(), m = env_music_mode(), l = env_link(), f = env_bt_pair_facts();
    if (p == model_power && c == model_clock && m == model_music && l == model_link && f == model_pf) return false;
    model_power = p;
    model_clock = c;
    model_music = m;   /* 12-07: Fn+M */
    model_link  = l;
    model_pf    = f;
    return true;
}

/* P5b: a confirm's click. Save: back to the slot's page, its summary the
 * new record's. Delete: back past the slot's page to Profiles. Refused (a
 * recovery; a write failed): back to the slot's page, saying so. */
static menu_result_t pconfirm_click(uint32_t now) {
    frame_t *f = cur();
    if (f->node == N_PSAVE) {
        prof_outcome(prof_save(f->cursor, NULL), T_SAVED, now);
        return pop(now);
    }
    uint8_t st = prof_delete(f->cursor);
    prof_outcome(st, T_DELETED, now);
    if (st != PROF_OK) return pop(now);
    pv_show(PV_LIVE);                /* P5e: its profile gone, the live settings */
    depth = (uint8_t)(depth - 2u);   /* the confirm and the slot's page */
    prof_list_fit(cur());            /* P5d: the deleted row's index, now the next row's */
    retitle(now);
    ms_set_layout(l_list(), false);
    return MENU_NONE;
}

/* P5c: Rename's page, on the confirm layout: the name and its cursor, then
 * the keys. The name's line signs a hash of the name (a collision delays a
 * repaint to the name's next change). */
static void rename_open(uint8_t slot, uint32_t now) {
    uint8_t rec[PROF_REC];
    memset(pg.name, 0, sizeof pg.name);
    if (prof_slot(slot, rec) && (rec[PR_FIELDS] & PF_NAME)) memcpy(pg.name, &rec[PR_NAME], PROF_NAME);
    /* WAIT, from off; a DRAIN still running (a key held since the last
     * Rename) runs on, swallowing that key's release, and the capture starts
     * when it ends (codex, P5c's review: a release can act, VIA's RM_* keys
     * on theirs). */
    rn = (rn & RN_STATE) == RN_DRAIN ? RN_DRAIN : RN_WAIT;
    push(N_PRENAME, slot);
    show(true, false, now);
}
static uint16_t rename_sig(uint8_t i) {
    if (i) return (uint16_t)(0x0600u | i);
    uint16_t h = 0x811Cu;
    for (uint8_t k = 0; k < PROF_NAME && pg.name[k]; k++) h = (uint16_t)((h ^ (uint8_t)pg.name[k]) * 0x0193u);
    return (uint16_t)(0x5000u | ((uint16_t)strnlen(pg.name, PROF_NAME) << 8) | (h & 0xFFu));
}
static void rename_line(uint8_t i, char *out, size_t sz) {
    static const char *const keys[2][3] = {{"Type a name", "Enter, click: save", "Esc, hold: cancel"},
                                           {"Type a name", "Enter: save", "Esc: cancel"}};
    if (i) {
        snprintf(out, sz, "%s", keys[large()][(i - 1u) % 3u]);
        return;
    }
    size_t n = strnlen(pg.name, PROF_NAME);
    memcpy(out, pg.name, n);
    out[n]      = '_';   /* the cursor, at the end */
    out[n + 1u] = '\0';
}
/* Enter or the knob's click: the name written, its trailing spaces dropped
 * (an empty name: "Profile n" again); back to the slot's page. */
static menu_result_t rename_commit(uint32_t now) {
    size_t n = strnlen(pg.name, PROF_NAME);
    while (n && pg.name[n - 1u] == ' ') pg.name[--n] = '\0';
    uint8_t st = prof_rename(cur()->cursor, pg.name);
    prof_outcome(st, T_RENAMED, now);
    if (st == PROF_BUSY) {   /* a deep sleep's recovery, a few passes: the page and the name kept, to try again */
        retitle(now);
        ms_retarget();
        return MENU_NONE;
    }
    return pop(now);
}

/* P3: leaving the Pairing page, a click or a hold: while it's starting,
 * advertising or unsure, that stops it. */
static menu_result_t pair_leave(uint32_t now) {
    if (pair_stoppable(pair_phase(cur()->cursor))) {
        env_bt_pair_stop();
        (void)sync_model();
        flash(T_PAIR_STOPPED, now);
    }
    return pop(now);
}

menu_result_t menu_input(int8_t turns, mi_latch_t latch, uint32_t now) {
    if (!depth) return MENU_NONE;
    /* Before navigation reads it (codex, P1a's code review: a choice opened
     * on the previous pass's saved value, and a click committed it); and the
     * input is knob input, so the hint's idle time restarts here, not a tick
     * later (no target for the hint between). An open choice's cursor stays
     * where it is: only its bullet follows the model. */
    bool changed = sync_model();
    last_idle    = 0;
    pfs_flags   |= PFS_STALE;   /* P5b: a click may write a slot; the store is read afresh */
    /* P5e: the knob moved: the rest previews again. And an external change
     * menu_tick() hasn't taken yet (input runs first in a pass) while pv
     * names a slot with no preview open: that slot may no longer show, so
     * a click on it must preview it (codex's verify). */
    if (pv == PV_HELD || (pv < PROF_SLOTS && me_field() != ME_PROFILE && me_pending())) pv = PV_LIVE;
    /* An editor or a previewing choice whose edit an external write has
     * already rolled back takes no more input: menu_tick() pops it with
     * "Cancelled" (codex, P1b's code review: a click queued behind the write
     * showed "Saved" for an edit that no longer existed). */
    if ((is_editor(cur()->node) || is_preview(cur()->node)) && !me_active()) return MENU_NONE;
    uint8_t g0   = ms_tgen();
    frame_t *f = cur();
    if (turns) {
#ifdef MENU_PROBE
        if (f->node == N_PROBE && pg.pr.editing) pr_turn(turns);   /* 11-04: a row has the knob (its row's signature repaints it) */
        else
#endif
        if (is_editor(f->node))
            edit_turn(turns, now);
        else if (is_list(f->node) || is_choice(f->node)) {
            uint8_t n = row_count(f->node);
            int16_t c = (int16_t)((f->cursor + turns) % (int16_t)n);
            if (c < 0) c += n;
            f->cursor = (uint8_t)c;
            f->top    = (uint8_t)(f->cursor / ROWS * ROWS);   /* lists page by a screen */
            if (is_preview(f->node) && f->node != N_FONT) {   /* P1b: the option under the cursor shows at once; on Back, the old value */
                uint8_t val, node = row_node(f->node, f->cursor, &val);
                me_preview(node == N_BACK ? me_saved() : option_value(node, val));
            }
            ms_retarget();
        } else if (is_page(f->node)) {   /* About scrolls in Large (10-28); Small's fits. More info: its two screens */
            int16_t lines  = page_lines(f->node);
            int16_t maxtop = lines > ROWS ? (int16_t)(lines - ROWS) : 0;
            int16_t t      = (int16_t)(f->top + (turns > 0 ? ROWS : -ROWS));
            if (t < 0) t = 0;
            if (t > maxtop) t = maxtop;
            if (t != f->top) {
                f->top = (uint8_t)t;
                ms_retarget();
            }
        }
    }
    if (latch == MI_LATCH_CLICK) {
        if (is_editor(f->node)) {   /* P1b: save */
            me_save();
            flash(T_SAVED, now);
            return pop(now);
        }
        if (is_list(f->node) || is_choice(f->node)) return activate(now);
        if (f->node == N_BOOT) {   /* enter it, unless the battery is in its reserve (flash.sh's rule) */
            if (confirm_page == 0) {
                if (!env_reserve()) return MENU_BOOTLOADER;
                confirm_page = 1;
                ms_retarget();
                return MENU_NONE;
            }
            return pop(now);
        }
        if (f->node == N_RESET) {
            if (confirm_page == 0) {
                env_health_reset();
                confirm_page = 1;
                flash(T_RESET_DONE, now);
                retitle(now);
                ms_retarget();
                return MENU_NONE;
            }
            return pop(now);
        }
        if (f->node == N_DEFAULTS) {   /* 10-27: the defaults, saved; the profiles kept, neither side's */
            if (confirm_page == 0) {
                if (prof_reset() == PROF_BUSY) {
                    flash(T_PBUSY, now);
                    return MENU_NONE;
                }
                menu_font_set(ENV_FONT_LARGE);   /* 10-28: the default face too; the confirm re-lays out in it */
                pfs_flags |= PFS_STALE;
                confirm_page = 1;
                flash(T_DEFAULTS_DONE, now);
                retitle(now);
                ms_retarget();
                return MENU_NONE;
            }
            return pop(now);
        }
        if (f->node == N_PAIRING) return pair_leave(now);
        if (f->node == N_PSAVE || f->node == N_PDELETE) return pconfirm_click(now);   /* P5b */
        if (f->node == N_PRENAME) return rename_commit(now);                          /* P5c */
        return pop(now);   /* a topic, About, Connection off BT: back */
    }
    if (latch == MI_LATCH_BACK) {   /* pop() cancels an editor's or a previewing choice's edit */
        if (f->node == N_PAIRING) return pair_leave(now);   /* the same as a click (the mockup's "Click or hold: stop") */
        if (is_choice(f->node) || is_editor(f->node) ||
            ((f->node == N_RESET || f->node == N_BOOT || f->node == N_DEFAULTS) && confirm_page == 0) ||
            f->node == N_PSAVE || f->node == N_PDELETE || f->node == N_PRENAME)
            flash(T_CANCELLED, now);
        return pop(now);
    }
    if (changed && ms_tgen() == g0) ms_retarget();   /* nothing navigated: the model's change is the target */
    return MENU_NONE;
}

/* The title the screen wants now: a flash, the hint (lists only), or its own. */
static uint8_t want_title(uint32_t now, uint32_t idle_ms) {
    if (flash_id && (uint16_t)((uint16_t)now - flash_t0) < MENU_FLASH_MS) return flash_id;
    flash_id = 0;
    if (is_list(cur()->node) && idle_ms >= MENU_HINT_FROM) {
        uint32_t ph = idle_ms % MENU_HINT_EVERY;   /* 4 s the title, 1 s each hint */
        if (ph >= MENU_HINT_FROM) return ph < MENU_HINT_FROM + 1000u ? T_HINT : T_HINT_BACK;
    }
    return screen_title();
}
static void retitle(uint32_t now) { title_id = want_title(now, last_idle); }

void menu_tick(uint32_t now, uint32_t idle_ms) {
    if (!depth) return;
    last_idle = idle_ms;
    /* P1b: an external write is a new target (codex, round two); one that
     * cancelled the open edit also pops it, with "Cancelled". */
    uint8_t pend  = me_take_pending();
    bool    moved = sync_model();   /* Fn+B, Fn+C, while the menu shows */
    if (rn & (RN_ENTER | RN_ESC | RN_EDITED)) {   /* P5c: Rename's keys, taken in menu_key() */
        uint8_t k = rn;
        rn &= (uint8_t)~(RN_ENTER | RN_ESC | RN_EDITED);
        if (cur()->node == N_PRENAME) {
            if (k & RN_EDITED) {
                /* The name's line repaints: its signature's hash can repeat
                 * ("cd", "da"), so it's invalidated too, first, whatever
                 * else came in the same pass (a refused Enter keeps the
                 * page: codex's verify). */
                ms_invalidate_rows(2, 1);
                moved = true;
            }
            if (k & RN_ENTER) (void)rename_commit(now);
            else if (k & RN_ESC) {
                flash(T_CANCELLED, now);
                (void)pop(now);
            }
        }
    }
    if (pend && pv < PROF_SLOTS && me_field() != ME_PROFILE) {
        /* P5e: an external write rolled the preview back, or changed the
         * live settings a Load made a slot's (codex: pv stayed that slot,
         * and a click on it showed nothing): the live settings until the
         * knob moves. */
        pv         = PV_HELD;
        pfs_flags |= PFS_STALE;
    }
    if ((pend & ME_PEND_CANCELLED) && (is_editor(cur()->node) || is_preview(cur()->node))) {
        flash(T_CANCELLED, now);
        (void)pop(now);   /* its target is the new one (one target, not two: codex) */
        moved = false;
    } else if (pend)
        moved = true;
    /* P5b: the host wrote the block (a restore, the dev hooks): the names
     * repaint, which the rows' signatures don't carry. Here, outside the
     * scheduler's scans, as the Clock's jump below. */
    bool host_changed = prof_take_changed();
    if (host_changed) {
        ms_invalidate_all();
        pfs_flags |= PFS_STALE;
        for (uint8_t i = 0; i < depth; i++) prof_list_fit(&stack[i]);   /* P5d: a host's delete shrinks the list */
        moved = true;
    }
    uint8_t tk = (uint8_t)((now >> 7) << 2) & PFS_TICKS;   /* the profiles' snapshot: every 128 ms */
    if ((pfs_flags & PFS_TICKS) != tk) pfs_flags = (uint8_t)((pfs_flags & ~PFS_TICKS) | tk | PFS_STALE);
    /* A profile write failed where no click shows it (the active slot's,
     * deferred to kb_eeconfig's settle; codex): "Save failed" when the latch
     * rises, here or at the next open. A click's own failure flashed it too. */
    bool failed = prof_write_failed();
    if (failed && !(pfs_flags & PFS_FAILED)) flash(T_SAVE_FAILED, now);
    pfs_flags = (uint8_t)(failed ? pfs_flags | PFS_FAILED : pfs_flags & ~PFS_FAILED);
    /* P3: the Connection screens follow the slider. Its BT screens off BT, or
     * the off-BT page on BT: back to the top level, the cursor on Connection,
     * whose value shows the new link. P5b: a host restore pops the profile
     * pages the same way, the cursor on Profiles (their writes would be
     * refused). */
    uint8_t n = cur()->node, row = N_NONE;
    if ((is_bt_screen(n) && !on_bt()) || (n == N_CONNINFO && on_bt())) row = N_CONN;
    else if (is_prof_screen(n) && prof_restore_open()) row = N_PROFILES;
    /* 12-10: a slot's page or its confirm whose profile a host has deleted
     * (the settings window): back to Profiles, as the back button goes, or
     * Save there would bring it back (codex, P2's review, 3). Rename stays:
     * its write to an emptied slot is refused. */
    else if (host_changed && (n == N_PSLOT || n == N_PSAVE || n == N_PDELETE)) {
        uint8_t rec[PROF_REC];
        if (!prof_slot(pslot, rec)) {
            while (depth > 2 && cur()->node != N_PROFILES) (void)pop(now);
            moved = false;
        }
    }
    if (row != N_NONE) {
        pv_show(PV_LIVE);   /* P5e: a restore's pop, out of Profiles */
        depth           = 1;
        stack[0].cursor = row_index(N_TOP, row);
        stack[0].top    = (uint8_t)(stack[0].cursor / ROWS * ROWS);
        retitle(now);
        if (is_confirm(n)) ms_set_layout(l_list(), false);
        else ms_retarget();
        moved = false;
    }
    /* 10-28 (JD, through ak820-pro-90): the Font page's preview, once the knob
     * has rested MENU_PREVIEW_MS, as a profile's: the face under the cursor,
     * the saved one on Back, the whole menu re-laid out in it (a spin through
     * the options repaints nothing). Never written: the click saves. */
    if (cur()->node == N_FONT && me_field() == ME_FONT && idle_ms >= MENU_PREVIEW_MS) {
        uint8_t v, node = row_node(N_FONT, cur()->cursor, &v);
        me_preview(node == N_FOPT ? v : me_saved());
    }
    /* P5e: the preview, once the knob has rested on Profiles' row MENU_PREVIEW_MS:
     * a saved slot's, or the live settings on Back and Save new. */
    if (cur()->node == N_PROFILES && pv != PV_HELD && idle_ms >= MENU_PREVIEW_MS) {
        uint8_t v, node = row_node(N_PROFILES, cur()->cursor, &v);
        pv_show(node == N_PSLOT ? v : PV_LIVE);
    }
    /* The Clock list: a jump (clock_now()) repaints the examples whole, here,
     * outside the scheduler's scans (invalidating from a signature would
     * clear the slot ms_step() is painting): an INVALID row repaints
     * whatever its signature. */
    if (cur()->node == N_CLOCK || cur()->node == N_MUSIC) {   /* 12-07: Music's Music+clock row and preview read the same time */
        env_time_t now_t;
        (void)clock_now(&now_t);
        if (pg.clk.st & CK_JUMP) {
            pg.clk.st &= (uint8_t)~CK_JUMP;
            if (cur()->node == N_CLOCK) ms_invalidate_rows(S_ROW0 + 1u, CLOCK_EXAMPLES);
            else ms_invalidate_rows(S_ROW0 + 1u + PLAYBACK_MUSIC_CLOCK, (uint8_t)(ROWS - 1u - PLAYBACK_MUSIC_CLOCK));   /* to the band */
        }
    }
    /* The Battery page: the readout's class changing (batt_class()) repaints
     * its rows whole, as the Clock's jump does. The signatures are hashes, and
     * Both's "80% --" and "80% 57h" collide (codex, Both's review), where
     * nothing else would change for up to an hour. */
    if (cur()->node == N_BATT) {
        env_batt_t b;
        env_batt_facts(&b);
        uint8_t k = batt_class(&b);
        if (k != pg.batt_class) {
            pg.batt_class = k;
            ms_invalidate_rows(S_ROW0 + 1u, ROWS - 1u);
        }
    }
    uint8_t t = want_title(now, idle_ms);
    if (t != title_id) {
        title_id = t;
        moved    = true;
    }
    if (moved) ms_retarget();
}

void menu_bootloader_refused(uint32_t now) {
    if (!depth) return;
    flash(T_BOOT_BUSY, now);
    retitle(now);
    ms_retarget();
}

uint8_t menu_screen_id(void) { return depth ? (uint8_t)(16u + cur()->node) : 0; }
uint8_t menu_cursor(void) {
    if (!depth) return 0xFF;
    frame_t *f = cur();
    if (is_topic(f->node) || f->node == N_MORE) return f->top;
    if (f->node == N_PAIRING) return (uint8_t)(f->cursor << 4 | pair_phase(f->cursor));   /* P3: the slot and the phase */
    if (f->node == N_CONNINFO) return 0;   /* one page: not Reset's or Bootloader's confirm_page (codex) */
    if (f->node == N_PSAVE || f->node == N_PDELETE) return f->cursor;   /* P5b: the slot */
    if (f->node == N_PSLOT) return (uint8_t)(pslot << 4 | f->cursor);  /* P5d: the slot and the row */
    if (f->node == N_PRENAME) return (uint8_t)((rn & RN_STATE) << 4 | f->cursor);   /* P5c: the capture's state, the slot */
    if (is_confirm(f->node)) return confirm_page;
    if (is_editor(f->node)) return me_value();   /* P1b: an editor's value */
    return f->cursor;
}

/* P3: the Pairing page holds the menu to the backstop, not the idle timeout:
 * adding a device on a computer can take longer than 60 s, and the idle
 * time dates from the last knob input, so a page that turned connected after
 * that would close the moment it did (codex). A close leaves pairing
 * running. */
bool menu_long_wait(void) { return depth && (cur()->node == N_PAIRING || cur()->node == N_PRENAME); }   /* P5c: Rename too */
