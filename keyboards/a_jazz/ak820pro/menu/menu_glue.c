// Copyright 2026 JD Lien
// SPDX-License-Identifier: GPL-2.0-or-later
/* The menu wired into the firmware: menu_backend.h and menu_env.h on
 * lcd_bus.c and display.c, the knob's identity, and the entry points the
 * board calls. Everything with a decision in it is menu_ops.c's, which the
 * host tests run. plans/CONFIG-MENU-BUILD-PLAN.md. */
#include "menu_glue.h"
#include <string.h>   /* 12-10: prof_named()'s `*` */
#include "menu_backend.h"
#include "menu_env.h"
#include "menu_meas.h"
#include "menu.h"   /* P5c: menu_key(), menu_renaming(), Rename's keycodes */
#include "ak820pro.h"
#include "health.h"
#include "rtc/rtc.h"
#include "graphics/display.h"
#include "graphics/lcd_bus.h"
#include "graphics/batt_text.h"   /* BATT_VIEW_*, checked against kb_eeconfig's */
#include "battery.h"
#include "power.h"
#include "kb_eeconfig.h"
#include "bluetooth/ch582f_ajazz.h"
#include "bt_ui.h"
#include "rgb_effects.h"
#include "rgb/rowisr_diag.h"   /* rowisr_diag_pattern (the dev Floor probe) */
#include "indicators.h"
#include "indicator_levels.h"
#include "sleep.h"
#include "profiles.h"
#include "param_overlay.h"   /* P5b: the keys' name, kept from the RGB poll */
#include "eeprom.h"
#include "wear_leveling.h"
#include "wear_leveling_efl_config.h"   /* WEAR_LEVELING_LOGICAL_SIZE, eeprom.h's TOTAL_EEPROM_BYTE_COUNT */
#include "dynamic_keymap.h"                  /* P5d: the macros' start, for the block's assert */
#include "nvm_eeprom_eeconfig_internal.h"    /* EECONFIG_SIZE, which VIA's end is counted from */
#include "nvm_eeprom_via_internal.h"         /* VIA_EEPROM_CONFIG_END */
#include "encoder.h"                         /* NUM_ENCODERS */
#include "action_tapping.h"                  /* P5c: action_tapping_idle() */
#include "keymap_common.h"                  /* keymap_key_to_keycode() */

/* --- menu_backend.h ------------------------------------------------------------ */

bool mb_clear_band(uint8_t band) {
    return lcd_clear_rect_ok(0, (uint16_t)(band * MB_BAND_H), MB_W, MB_BAND_H);
}
bool mb_fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t rgb565) {
    return lcd_fill_rect_ok(x0, y0, x1, y1, rgb565);
}
bool mb_glyph(char c, uint16_t x, uint16_t y) {
    return lcd_draw_flash_glyph_try(ASSET_IOSEVKA_MEDIUM_13, c, x, y);   /* FONT_SMALL: Cozette 6x14 */
}
bool mb_glyph_big(char c, uint16_t x, uint16_t y) {
    return lcd_draw_flash_glyph_try(ASSET_IOSEVKA_MEDIUM_20, c, x, y);   /* FONT_STATUS: 10x23 */
}
bool mb_rows(uint16_t x, uint16_t y, uint16_t w, uint16_t h, mb_row_fn fn, const void *ctx) {
    return lcd_blit_rows(x, y, w, h, fn, ctx);
}
bool mb_mono(const uint8_t *bits, uint8_t stride, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t fg, uint16_t bg) {
    return lcd_blit_mono(bits, stride, x, y, w, h, fg, bg);
}
bool mb_busy(void) { return lcd_blit_busy(); }
bool mb_lost_pending(void) { return lcd_blit_lost_pending(); }
uint32_t mb_now_ticks(void) { return meas_ticks(); }
uint32_t mb_dma_end_ticks(void) { return meas_ticks_at16(lcd_blit_end_tick16()); }

/* --- menu_env.h ---------------------------------------------------------------- */

/* P1a's settings: the same calls as the keys that change them (Fn+B's mode
 * without its overlay, power_set_mode; Fn+C's pair for the clock). */
uint8_t env_power_mode(void) { return (uint8_t)power_mode(); }
void    env_power_set(uint8_t m) { power_set_mode((power_mode_t)m); }
uint8_t env_clock_mode(void) { return display_get_clock_mode(); }
void    env_clock_set(uint8_t m) {
    display_set_clock_mode(m);
    kb_eeconfig_set_clock_mode(m);
}
uint8_t env_music_mode(void) { return display_get_music_mode(); }   /* 12-07: Fn+M's pair */
void    env_music_set(uint8_t m) {
    display_set_music_mode(m);
    kb_eeconfig_set_music_mode(m);
}
void env_health_reset(void) {
    health_reset();
    display_debug_refresh();
}
bool env_clock_now(env_time_t *t) {
    rtc_time_t r;
    if (!rtc_get_time(&r)) return false;
    *t = (env_time_t){r.hours, r.minutes, r.seconds, r.day, r.month, r.year};
    return true;
}
uint16_t env_rtc_tick(void) { return (uint16_t)rtc_get_seconds(); }
/* P4: the battery readout. The dashboard reads the setting each time it
 * composes the text, so the menu's close (the staged restore) shows it. */
uint8_t env_batt_view(void) { return kb_eeconfig_get_batt_view(); }
void env_batt_view_set(uint8_t v) { kb_eeconfig_set_batt_view(v); }
/* 10-28, the menu's face: the readout's byte's bit 2 (kb_eeconfig.c). The
 * song text reads it when it queues a line, so a change asks for the lines
 * again (display_text_refont()). */
_Static_assert(ENV_FONT_LARGE == KB_FONT_LARGE && ENV_FONT_SMALL == KB_FONT_SMALL && ENV_FONT_REGULAR == KB_FONT_REGULAR,
               "menu_env.h's faces are kb_eeconfig's");
uint8_t env_font(void) { return kb_eeconfig_get_font(); }
void    env_font_set(uint8_t f) { kb_eeconfig_set_font(f); }
void    env_text_refont(void) { display_text_refont(); }
/* 12-10, the screen's orientation: the stored setting, the panel's, and the
 * change (saved deferred as the others; nothing when it's already so). */
uint8_t env_orient(void) { return kb_eeconfig_get_orientation(); }
bool    env_flipped(void) { return lcd_flipped(); }
void env_set_shown(uint8_t field, uint8_t v) {
#ifdef PARAM_OVERLAY
    switch (field) {
        case PSET_CLOCK: display_set_param_status(display_clock_label(v)); break;
        case PSET_MUSIC: display_set_param_status(display_music_label(v)); break;
        case PSET_LCD: param_show_lcd_brightness(); break;
        case PSET_POWER: display_set_param_status(power_mode_name(v)); break;
        default: break;
    }
#else
    (void)field;
    (void)v;
#endif
}
void    env_orient_set(uint8_t o) {
    if (o > KB_ORIENT_FLIPPED || o == kb_eeconfig_get_orientation()) return;
    kb_eeconfig_set_orientation(o);
    display_apply_orientation();   /* the loss path: the dashboard's repair, the debug page's */
    menu_orient_shown();           /* an open menu: laid out again, cleared */
}
void env_batt_facts(env_batt_t *b) {
    b->pct         = battery_level_pct();
    b->on_battery  = battery_state() == BATTERY_STATE_BATTERY;
    b->left_min    = battery_time_left_min();
    b->avg_minutes = battery_avg_minutes();
}

/* P1b's primitives (menu_edit.c sequences them): one QMK or board call each. */
void env_rgb_get(env_rgb_t *c) {
    c->mode   = rgb_matrix_get_mode();
    c->h      = rgb_matrix_get_hue();
    c->s      = rgb_matrix_get_sat();
    c->v      = rgb_matrix_get_val();
    c->speed  = rgb_matrix_get_speed();
    c->enable = rgb_matrix_is_enabled() ? 1u : 0u;
    c->flags  = rgb_matrix_get_flags();
}
void env_rgb_mode(uint8_t mode, bool save) { save ? rgb_matrix_mode(mode) : rgb_matrix_mode_noeeprom(mode); }
void env_rgb_hsv(uint8_t h, uint8_t s, uint8_t v, bool save) {
    save ? rgb_matrix_sethsv(h, s, v) : rgb_matrix_sethsv_noeeprom(h, s, v);
}
void env_rgb_speed(uint8_t speed, bool save) { save ? rgb_matrix_set_speed(speed) : rgb_matrix_set_speed_noeeprom(speed); }
void env_rgb_flags(uint8_t flags) { rgb_matrix_set_flags_noeeprom(flags); }
void env_rgb_enable(bool on, bool save) {
    if (on) save ? rgb_matrix_enable() : rgb_matrix_enable_noeeprom();
    else save ? rgb_matrix_disable() : rgb_matrix_disable_noeeprom();
}
uint8_t env_lcd_level(void) { return display_get_brightness(); }
void    env_lcd_set(uint8_t level, bool save) {
    display_set_brightness(level);
    if (save) kb_eeconfig_set_lcd_brightness(level);
}
_Static_assert((int)ENV_IND_LOCKS == (int)IND_LOCKS && (int)ENV_IND_CHARGING == (int)IND_CHARGING && ENV_IND_MAX == IND_LEVEL_MAX,
               "menu_env.h's indicator groups are indicators.h's");
uint8_t env_ind_level(uint8_t which) { return indicator_get_level(which); }
void    env_ind_set(uint8_t which, uint8_t level, bool save) {
    indicator_set_level(which, level);
    if (save) kb_eeconfig_set_ind_level(which, level);
}
void        env_ind_force(uint8_t which, bool on) { indicator_force(which, on); }
uint8_t     env_ind_forced(void) { return indicator_forced(); }
uint8_t     env_effects(void) { return rgb_effects_n; }
uint8_t     env_effect_mode(uint8_t i) { return i < rgb_effects_n ? rgb_effects[i].mode : 0; }
const char *env_effect_name(uint8_t i) { return i < rgb_effects_n ? rgb_effects[i].name : ""; }
uint8_t     env_effect_id(uint8_t i) { return i < rgb_effects_n ? rgb_effects[i].id : 0xFFu; }
/* The bootloader item: the raw-HID jump's preparation (hid_protocol.c,
 * HC_BOOTLOADER; codex on the item: over BT clear_keyboard()'s releases are
 * frames the main loop pumps, so pump them and see them ACKed, or a key stays
 * down at the host through the flash), then exactly Fn+Esc's path (ak820pro.c,
 * QK_BOOT): the notice, held long enough to read, then QMK's clean reset into
 * the ROM. Never the direct jump to SN32_BOOTLOADER_ADDRESS: it made flashing
 * unreliable (the comment at QK_BOOT, 2026-08-31). The raw-HID path's 2 s
 * idle guard isn't copied: the knob's click is input activity. */
bool env_bootloader(void) {
    clear_keyboard();
    bool queued = ch582_is_usb() || ch582_send_releases();   /* fresh, on every attempt */
    if (!queued || !ch582_tx_drain(500)) return false;
    display_bootloader_splash();
    wait_ms(1500);
    reset_keyboard();   /* does not return */
    return true;
}
/* flash.sh's rule exactly: on battery AND the RGB cut fired (the cut stays
 * latched a few seconds after power arrives). */
bool env_reserve(void) { return battery_on_battery() && power_lights_cut(); }

/* P5a, the settings profiles (menu/profiles.c). The block is the EEPROM's top
 * 218 B (P5d's eight slots), the settings' owner the byte below it (the
 * 10-31 audit's review), and the dynamic keymap's macros end below that
 * (config.h): their start is nvm_dynamic_keymap.c's, computed the same way
 * here, and their size config.h's. Its writes
 * call wear_leveling_write() for the status QMK's EEPROM wrapper discards;
 * they skip eeprom_wear_leveling_write_hook(), so flash_stats counts them as
 * FW_OTHER's, which they are. The ranges profiles.c checks a record against
 * are the firmware's own. */
_Static_assert(PROF_BASE + PROF_BLOCK_SIZE == TOTAL_EEPROM_BYTE_COUNT, "the profile block is the EEPROM's top 218 B");
#if !defined(VIA_ENABLE) || !defined(ENCODER_MAP_ENABLE) || defined(DYNAMIC_KEYMAP_EEPROM_ADDR) || \
    defined(DYNAMIC_KEYMAP_ENCODER_EEPROM_ADDR) || defined(DYNAMIC_KEYMAP_MACRO_EEPROM_ADDR)
#    error "the macros' start below is nvm_dynamic_keymap.c's for VIA with the encoder map, nothing overridden"
#endif
#define PROF_MACRO_ADDR (VIA_EEPROM_CONFIG_END + DYNAMIC_KEYMAP_LAYER_COUNT * MATRIX_ROWS * MATRIX_COLS * 2 + \
                         DYNAMIC_KEYMAP_LAYER_COUNT * NUM_ENCODERS * 2 * 2)
_Static_assert(PROF_MACRO_ADDR + DYNAMIC_KEYMAP_MACRO_EEPROM_SIZE == PROF_OWNER_ADDR && PROF_OWNER_ADDR + 1u == PROF_BASE,
               "the macros end just below the settings' owner, and it just below the profile block");
_Static_assert(DISPLAY_CLOCK_MODE_COUNT == 6 && POWER_MODE_COUNT == 4 && KB_BATT_VIEW_PERCENT == 1 && KB_BATT_VIEW_HOURS == 2 &&
               KB_BATT_VIEW_BOTH == 3 && KB_BATT_VIEW_ICON == 4, "profiles.c's ranges");
_Static_assert(BATT_VIEW_PERCENT == KB_BATT_VIEW_PERCENT && BATT_VIEW_HOURS == KB_BATT_VIEW_HOURS &&
               BATT_VIEW_BOTH == KB_BATT_VIEW_BOTH && BATT_VIEW_ICON == KB_BATT_VIEW_ICON, "batt_text.h's views are kb_eeconfig's");
void env_prof_read(uint16_t addr, void *dst, uint8_t n) { eeprom_read_block(dst, (const void *)(uintptr_t)addr, n); }
uint8_t env_prof_write(uint16_t addr, const void *src, uint8_t n) {
    switch (wear_leveling_write(addr, src, n)) {
        case WEAR_LEVELING_SUCCESS:      return ENV_WR_OK;
        case WEAR_LEVELING_CONSOLIDATED: return ENV_WR_CONSOLIDATED;
        default:                         return ENV_WR_FAILED;
    }
}
bool env_recovering(void) { return sleep_recovering(); }
/* P5b's Next and Previous profile keys: the menu's Load (profiles.c's
 * prof_step()), and the slot's name in the dashboard's status band, as Fn+B
 * and Fn+C post theirs. The band holds 12 characters (CONN_STATUS_MAX), a
 * name's limit, so the name stands alone. With the menu open the band drops
 * it (C1), and the menu's rows show the change. A flip of the Win/Mac
 * switch (10-27) names its load the same way, and a refusal not at all: a
 * failed write's latch has the menu's "Save failed". */
static bool prof_named(uint8_t slot, uint8_t st) {
#ifdef PARAM_OVERLAY
    if (st != PROF_OK && st != PROF_OK_EFFECT_SKIPPED) return false;
    uint8_t rec[PROF_REC];
    char    name[PROF_NAME + 1];
    (void)prof_slot(slot, rec);
    prof_name(slot, rec, name);
    /* 12-10: a flip brings a side back as it was left, which can differ from
     * its profile; then the menu's `*`, after 11 of the name (JD: a flip named
     * Purple/Blue over other settings looked like a failed load). */
    if (prof_differs(rec)) {
        size_t n = strlen(name);
        if (n > PROF_NAME - 1u) n = PROF_NAME - 1u;
        name[n]      = '*';
        name[n + 1u] = '\0';
    }
    /* The load moved the lighting: the poll's next pass would post its
     * own readout over the name (codex, P5b's review). Its lighting
     * baseline takes the change. */
    param_status_rebase_rgb();
    display_set_param_status(name);
#else
    (void)slot;
    (void)st;
#endif
    return true;
}
void menu_prof_key(bool next) {
    uint8_t slot = 0, st = prof_step(next, &slot);
#ifdef PARAM_OVERLAY
    if (!prof_named(slot, st)) display_set_param_status(st == PROF_INVALID ? "No profiles" : "Busy");
#else
    (void)prof_named(slot, st);
#endif
}
void env_prof_switched(uint8_t slot, uint8_t st) { (void)prof_named(slot, st); }
void env_prof_done(uint8_t op, uint8_t slot, uint8_t st) {
    if (op == PWR_SAVE || op == PWR_RENAME) {
        (void)prof_named(slot, st);
        return;
    }
#ifdef PARAM_OVERLAY
    display_set_param_status(op == PWR_DELETE ? "Deleted" : "Defaults");   /* 12 characters at most */
#endif
}
/* 10-27, Reset settings: what a flash leaves, from the same definitions (JD's
 * defaults: the lighting keyboard.json's rgb_matrix.default, a warm white;
 * the screen and the lights config.h's; the clock and the power mode their
 * modules'; the battery readout kb_eeconfig's unset). */
void env_defaults(env_defaults_t *d) {
    d->rgb.mode     = RGB_MATRIX_DEFAULT_MODE;
    d->rgb.h        = RGB_MATRIX_DEFAULT_HUE;
    d->rgb.s        = RGB_MATRIX_DEFAULT_SAT;
    d->rgb.v        = RGB_MATRIX_DEFAULT_VAL;
    d->rgb.speed    = RGB_MATRIX_DEFAULT_SPD;
    d->rgb.enable   = RGB_MATRIX_DEFAULT_ON ? 1u : 0u;
    d->rgb.flags    = RGB_MATRIX_DEFAULT_FLAGS;   /* not a setting: the menu's Lights is the enable */
    d->lcd          = DISPLAY_BRIGHTNESS_DEFAULT;
    d->locks        = INDICATOR_BRIGHTNESS_DEFAULT;
    d->charging     = CHARGING_LED_BRIGHTNESS;
    d->clock        = DISPLAY_CLOCK_DEFAULT;
    d->bview        = KB_BATT_VIEW_PERCENT;
    d->power        = POWER_MODE_DEFAULT;
}

#ifdef AK820_DEV_HOOKS
/* 11-04: the Floor probe's (menu_env.h): dev op 28 sub 3's pattern, every
 * LED (index 254) at the bytes, as the menu's; the release is of the menu's
 * own, so a pattern the host's `led` command set after it stands
 * (rowisr_diag.c; codex). */
void env_probe(uint8_t r, uint8_t g, uint8_t b) { rowisr_diag_pattern(ROWISR_PAT_MENU, 0xFEu, r, g, b); }
void env_probe_split(uint8_t r, uint8_t g, uint8_t b, uint8_t r2, uint8_t g2, uint8_t b2) { rowisr_diag_pattern_split(ROWISR_PAT_MENU, r, g, b, r2, g2, b2); }
void env_probe_off(void) { (void)rowisr_diag_pattern_release(ROWISR_PAT_MENU); }
#endif
/* False when any write to the store has failed since the boot, these or an
 * earlier one: the EEPROM driver drops wear_leveling_write()'s status, and a
 * deferred write that failed left its bytes in the cache, so this flush
 * skipped them as unchanged (codex, the 10-31 audit's review, both rounds: a
 * flip, then a restore, published a settled owner over a failed write). */
bool env_settings_flush(void) {
    kb_eeconfig_flush();
    eeconfig_force_flush_rgb_matrix();
    return !env_store_failed();
}
bool env_store_failed(void) { return wear_leveling_failures() != 0u; }
void env_settings_touch(void) { kb_eeconfig_touch(); }
bool env_settings_pending(void) { return kb_eeconfig_write_pending(); }
bool        env_effect_two_tone(uint8_t mode) {
#ifdef ENABLE_RGB_MATRIX_ALPHAS_MODS
    return mode == RGB_MATRIX_ALPHAS_MODS;   /* alpha_mods_anim.h: hsv.h += speed */
#else
    (void)mode;
    return false;
#endif
}

/* About's snapshot (P1a): compact facts, frozen while the page shows. */
void env_about(env_about_t *a) {
    a->uptime_s = rtc_seconds_since_boot();   /* slept seconds included; timer_read32 stops asleep */
    a->batt_pm  = battery_level_permille();   /* 0xFFFF unknown */
    uint16_t mv = battery_pack_mv();
    a->pack_mv  = mv ? mv : ENV_UNKNOWN;       /* its unknown is 0 */
    a->left_min = battery_time_left_min();    /* 0xFFFF none */
    a->mode     = (uint8_t)power_mode();
    a->link     = env_link();
}

/* P3's Bluetooth (bt_ui.c decides; these only call and read). */
#ifdef AK820_DEV_HOOKS
static uint8_t standin_link = 0xFFu, standin_pf;   /* op 27 sub 16 */
void           env_bt_standin(uint8_t link, uint8_t facts) {
    standin_link = link;
    standin_pf   = facts;
}
#endif
uint8_t env_link(void) {
#ifdef AK820_DEV_HOOKS
    if (standin_link != 0xFFu) return standin_link;
#endif
    uint8_t tr = ch582_is_usb() ? ENV_LINK_USB : ch582_is_24g() ? ENV_LINK_24G : ENV_LINK_BT;
    uint8_t sl = ch582_get_target_slot();     /* 1-3 BT, 0 none */
    uint8_t st = (uint8_t)ch582_get_conn_state();
    return (uint8_t)(tr | ((sl ? (uint8_t)(sl - 1u) & 3u : 0u) << 2) | ((st & 7u) << 4));
}
_Static_assert((int)ENV_LINK_IDLE == (int)CH582_CONN_IDLE && (int)ENV_LINK_LINKING == (int)CH582_CONN_LINKING &&
                   (int)ENV_LINK_PAIRING == (int)CH582_CONN_PAIRING &&
                   (int)ENV_LINK_CONNECTED == (int)CH582_CONN_CONNECTED &&
                   (int)ENV_LINK_REJECTED == (int)CH582_CONN_REJECTED,
               "menu_env.h's link states are the driver's");
/* While the stand-in is set the calls go nowhere: the cable doesn't mean the
 * slider is on it (codex on P3's design). */
#ifdef AK820_DEV_HOOKS
#    define STANDIN_SET() (standin_link != 0xFFu)
#else
#    define STANDIN_SET() false
#endif
void env_bt_select(uint8_t slot) {
    if (!STANDIN_SET()) bt_ui_select_slot(slot);
}
void env_bt_pair(uint8_t slot) {
    if (!STANDIN_SET()) bt_ui_pair_slot(slot);
}
void env_bt_pair_stop(void) {
    if (!STANDIN_SET()) bt_ui_pair_stop();
}
void env_bt_pair_cancel(void) {
    if (!STANDIN_SET()) bt_ui_pair_cancel();
}
uint8_t env_bt_pair_facts(void) {
#ifdef AK820_DEV_HOOKS
    if (standin_link != 0xFFu) return standin_pf;
#endif
    return (uint8_t)((bt_ui_pair_waiting() ? ENV_PF_WAITING : 0u) | (ch582_pair_retrying() ? ENV_PF_RETRYING : 0u) |
                     (ch582_pair_confirmed() ? ENV_PF_CONFIRMED : 0u) |
                     (ch582_select_state() == CH582_SEL_LOST ? ENV_PF_SEL_LOST : 0u));
}

#ifndef AK820_BUILD_HASH
#    define AK820_BUILD_HASH 0u   /* a build without build.sh */
#endif
#ifndef AK820_BUILD_DIRTY
#    define AK820_BUILD_DIRTY 1
#endif
#ifndef AK820_BUILD_TOKEN
#    define AK820_BUILD_TOKEN 0u
#endif
uint32_t env_build_hash(void) { return AK820_BUILD_HASH; }
bool     env_build_dirty(void) { return AK820_BUILD_DIRTY != 0; }
uint32_t env_build_token(void) { return AK820_BUILD_TOKEN; }
const char *env_build_flavour(void) {
#if defined(AK820_DEVFAULT)
    return "fault";
#elif defined(LOOPGAP_INSTRUMENT)
    return "instr";
#elif defined(AK820_DEV_HOOKS)
    return "dev";
#elif defined(AK820PRO_LCD_VARIANT_FPB)
    return "fpb";
#else
    return "daily";
#endif
}

uint16_t env_po_event(po_event_t ev) { return display_po_event(ev); }
bool     env_wake_notice_take(void) { return display_wake_notice_take(); }
bool     env_wake_held(void) { return display_wake_held(); }
#ifdef AK820_DEV_HOOKS
/* The knob's rest states, read on the board (ENCODER_REST_PINS_EQUAL assumes
 * the pins agree at rest: 00 or 11). drivers/encoder/encoder_quadrature.c. */
uint8_t encoder_quadrature_state(uint8_t index);
uint8_t env_knob_state(void) { return encoder_quadrature_state(0); }
void    env_lost_inject(void) { lcd_blit_lost_inject(); }
bool    env_batt_dirty(void) { return display_batt_dirty(); }
bool    env_logo_stale(void) { return display_logo_stale(); }
uint8_t env_queue_depths(void) { return display_queue_depths(); }
bool    env_probe_handoff(uint8_t *out4) { return display_probe_handoff(out4); }

void env_meas(env_meas_t *m) {
    m->pass_max_ticks = meas_pass_max_ticks();
    m->pass_over15    = meas_pass_over15();
    m->passes         = meas_passes();
    m->band_max_ticks = meas_band_max_ticks();
    m->token          = meas_token();
    m->aliased        = meas_aliased();
    m->health_gen     = health_reset_generation();
    display_debug_meas(&m->page, &m->dbg_gen, &m->dbg_done_gen, &m->dbg_sec);
    rtc_time_t t;
    m->rtc_sec = rtc_get_time(&t) ? t.seconds : 0xFFu;
}
uint16_t env_meas_arm(void) { return meas_arm(); }
bool     env_debug_done(void) { return display_debug_done(); }
#endif

/* --- The knob -------------------------------------------------------------------- */

#define KNOB_ROW 0
#define KNOB_COL 14   /* keyboard.json: the encoder's press */

/* By physical identity, never by keycode, so a VIA-remapped knob still drives
 * the menu and KC_MUTE or the volume codes are never matched. Fn is a WINFN or
 * MACFN bit already active at the press: a layer-tap whose layer isn't on yet
 * isn't Fn. Runs from pre_process_record_kb, after QMK has cleared the weak
 * mods and done the layer lookup, before combos and tapping, which never see a
 * captured event. */
static bool detent_swallowed;   /* the last encoder half this dropped */

bool menu_pre_process(uint16_t keycode, keyrecord_t *record) {
    (void)keycode;
    const keyevent_t *e = &record->event;
    mi_control_t      c;
    if (e->type == ENCODER_CW_EVENT && e->key.col == 0) c = MI_CW;
    else if (e->type == ENCODER_CCW_EVENT && e->key.col == 0) c = MI_CCW;
    else if (e->type == KEY_EVENT && e->key.row == KNOB_ROW && e->key.col == KNOB_COL) c = MI_KNOB;
    else if (e->type == KEY_EVENT) return !menu_key(e->key.row, e->key.col, e->pressed, timer_read32());   /* P5c: Rename's */
    else return true;

    /* P5c: through Rename, Fn reads as up whatever layer_state says: a
     * toggled or latched Fn layer from before it would make a click the
     * menu's close (Fn's own press is swallowed in the capture). */
    bool fn = !menu_renaming() && (layer_state & (((layer_state_t)1 << WINFN) | ((layer_state_t)1 << MACFN))) != 0;
    bool fwd = menu_physical(c, e->pressed, fn, timer_read32());
    if (c != MI_KNOB) detent_swallowed = !fwd;
    return fwd;
}

/* P5c, Rename's capture (menu.c). */
_Static_assert(MENU_KC_A == KC_A && MENU_KC_A + 25u == KC_Z && MENU_KC_1 == KC_1 && MENU_KC_1 + 9u == KC_0 &&
                   MENU_KC_ENTER == KC_ENTER && MENU_KC_ESCAPE == KC_ESCAPE && MENU_KC_BSPC == KC_BACKSPACE &&
                   MENU_KC_SPACE == KC_SPACE && MENU_KC_MINUS == KC_MINUS && MENU_KC_MINUS + 11u == KC_SLASH &&
                   MENU_KC_KP_ENTER == KC_KP_ENTER && MENU_KC_LSHIFT == KC_LEFT_SHIFT && MENU_KC_RSHIFT == KC_RIGHT_SHIFT,
               "menu.h's keycodes are QMK's");
bool env_keys_idle(void) {
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        matrix_row_t row = matrix_get_row(r);
        if (r == KNOB_ROW) row &= ~((matrix_row_t)1 << KNOB_COL);
        if (row) return false;
    }
    return action_tapping_idle();
}
void env_clear_oneshots(void) {
#ifndef NO_ACTION_ONESHOT
    clear_oneshot_mods();
    /* A one-shot layer's layer too (codex, P5c's review): reset_oneshot_layer()
     * clears only its bookkeeping, leaving the layer on (an armed OSL(Fn)
     * would make an Esc after Rename the bootloader's). Every fulfilment bit
     * cleared turns it off. */
    if (is_oneshot_layer_active()) clear_oneshot_layer_state(ONESHOT_START | ONESHOT_TOGGLED);
    reset_oneshot_layer();
#endif
}
uint16_t env_default_keycode(uint8_t row, uint8_t col) {
    keypos_t k = {.col = col, .row = row};
    return keymap_key_to_keycode(get_highest_layer(default_layer_state), k);
}
bool env_shift_held(void) {
    uint8_t layer = get_highest_layer(default_layer_state);
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        matrix_row_t row = matrix_get_row(r);
        for (uint8_t col = 0; row && col < MATRIX_COLS; col++, row >>= 1) {
            if (!(row & 1u)) continue;
            uint16_t kc = keymap_key_to_keycode(layer, (keypos_t){.col = col, .row = r});
            if (kc == KC_LEFT_SHIFT || kc == KC_RIGHT_SHIFT) return true;
        }
    }
    return false;
}

#ifdef ENCODER_MAP_ENABLE
/* quantum/encoder.c waits ENCODER_MAP_KEY_DELAY after each half of a detent,
 * to pace the host's reports. A half the menu swallowed sent none, so a
 * captured spin paid two 1 ms waits a detent of blocked main loop for
 * nothing. Read once per half, right after its action_exec(), and cleared,
 * so a half that never reached here keeps the wait. */
bool encoder_map_delay_wanted_kb(void) {
    bool swallowed   = detent_swallowed;
    detent_swallowed = false;
    return !swallowed;
}
#endif

/* C10's pass timing, and the tick's extension: first thing in every pass,
 * beside health's own gap, so an interval is one whole pass (codex, 10-24:
 * from menu_task() it spanned the previous pass's pump and this one's second
 * edge). */
void menu_pass_begin(void) { meas_pass(timer_read32()); }

void menu_task(void) { menu_ops_task(timer_read32()); }

#ifdef AK820_DEV_HOOKS
bool menu_op27(uint8_t *data) { return menu_ops_op27(data, timer_read32()); }
#endif
