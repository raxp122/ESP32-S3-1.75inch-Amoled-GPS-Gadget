// morse.c - the Morse trainer of the old Gadget, with touch instead of the BOOT key: a course
// to learn to listen (Koch method, answers tapped on screen), a course to learn to send (the
// whole screen is the key), a free key that decodes what you send, a text played in Morse,
// the table. Code, timing, decoding and the course logic in core.c (tested).
#include "ui.h"
#include "audio.h"
#include "keyboard.h"
#include "settings.h"
#include "timers.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_random.h"
#include "esp_timer.h"

/* ---------------- settings and progress (NVS "morse") ---------------- */

typedef struct {
    uint8_t  ver, wpm, eff, pad;   // speed of the signs, effective speed (Farnsworth)
    uint16_t hz, pad2;             // tone
    koch_t   k;                    // the listening course
} mcfg_t;
#define MCFG_VER 1

static mcfg_t cfg;
static bool cfg_loaded;

static void cfg_load(void)
{
    if (cfg_loaded) return;
    cfg_loaded = true;
    if (settings_blob_load("morse", &cfg, sizeof(cfg)) && cfg.ver == MCFG_VER && cfg.k.level >= 2 &&
        cfg.k.level <= KOCH_N && cfg.wpm >= 5 && cfg.wpm <= 35)
        return;
    memset(&cfg, 0, sizeof(cfg));
    cfg.ver = MCFG_VER;
    cfg.wpm = 15;
    cfg.eff = 8;
    cfg.hz = 700;
    koch_init(&cfg.k);
}

static void cfg_save(void) { settings_blob_save("morse", &cfg, sizeof(cfg)); }

static uint32_t rnd(void) { return esp_random(); }

/* ---------------- sound ---------------- */

static note_t notes[512];

static void play_text(const char *s, int eff)
{
    int n = morse_notes(s, cfg.wpm, eff, cfg.hz, notes, 512);
    if (n) audio_notes(notes, n, timers_volume());
}

static int text_ms(const char *s, int eff)
{
    static int16_t tl[512];
    int n = morse_timeline(s, cfg.wpm, eff, tl, 512), ms = 0;
    for (int i = 0; i < n; i++) ms += tl[i] < 0 ? -tl[i] : tl[i];
    return ms;
}

static lv_obj_t *letter_circle(lv_obj_t *root, int y, lv_obj_t **label)
{
    lv_obj_t *c = ui_circle(root, 124, ui_accent_dark());
    lv_obj_align(c, LV_ALIGN_CENTER, 0, y);
    *label = ui_label(c, &font_l, C_TEXT, "?");
    lv_obj_center(*label);
    return c;
}

static lv_obj_t *centered(lv_obj_t *root, const lv_font_t *f, lv_color_t c, int w, int y)
{
    lv_obj_t *l = ui_label(root, f, c, "");
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

/* ---------------- learn to listen ---------------- */

#define OPT_D   84
#define OPT_Y   128
static int opt_x(int i, int n) { return (2 * i - (n - 1)) * 46; }   // centred, 92 px apart

static enum { L_PLAY, L_ANSWER, L_RESULT } l_state;
static int l_target = -1, l_opt[4], l_nopt, l_pick;
static bool l_right;
static int64_t l_until;   // L_PLAY: when the sound ends; L_RESULT (right): when the next one comes
static lv_obj_t *l_top, *l_big, *l_circle, *l_pat, *l_res, *l_optc[4], *l_optl[4];

static void l_render(void)
{
    char b[96];
    snprintf(b, sizeof(b), T(S_MO_LESSON), cfg.k.level - 1, cfg.k.level, koch_recent_pct(&cfg.k));
    ui_set_text(l_top, b);
    char c = MORSE_KOCH[l_target];
    if (l_state == L_RESULT) {
        b[0] = c;
        b[1] = 0;
        ui_set_text(l_big, b);
        morse_pretty(morse_code(c), b, sizeof(b));
        ui_set_text(l_pat, b);
        ui_set_text(l_res, T(l_right ? S_MO_RIGHT : S_MO_WRONG));
        lv_obj_set_style_text_color(l_res, l_right ? C_OK : C_WARN, 0);
        lv_obj_set_style_bg_color(l_circle, l_right ? lv_color_hex(0x1E4A30) : lv_color_hex(0x4A2420), 0);
    } else {
        ui_set_text(l_big, "?");
        ui_set_text(l_pat, "");
        ui_set_text(l_res, T(l_state == L_PLAY ? S_MO_LISTEN_NOW : S_MO_WHICH));
        lv_obj_set_style_text_color(l_res, C_DIM, 0);
        lv_obj_set_style_bg_color(l_circle, ui_accent_dark(), 0);
    }
    for (int i = 0; i < 4; i++) {
        if (i >= l_nopt) { lv_obj_add_flag(l_optc[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(l_optc[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(l_optc[i], LV_ALIGN_CENTER, opt_x(i, l_nopt), OPT_Y);
        b[0] = MORSE_KOCH[l_opt[i]];
        b[1] = 0;
        ui_set_text(l_optl[i], b);
        bool right = l_state == L_RESULT && l_opt[i] == l_target;
        bool wrong = l_state == L_RESULT && i == l_pick && !l_right;
        lv_obj_set_style_bg_color(l_optc[i], right ? C_OK : wrong ? C_WARN : C_CARD, 0);
        lv_obj_set_style_text_color(l_optl[i], right || wrong ? C_BG : C_TEXT, 0);
    }
}

static void l_play(void)
{
    char s[2] = {MORSE_KOCH[l_target], 0};
    play_text(s, cfg.wpm);
    l_until = esp_timer_get_time() + (text_ms(s, cfg.wpm) + 300) * 1000LL;
}

static void l_next(void)
{
    l_target = koch_pick(&cfg.k, l_target, rnd);
    // the options: the right one and up to three others among the open letters, shuffled
    l_nopt = cfg.k.level < 4 ? cfg.k.level : 4;
    l_opt[0] = l_target;
    for (int k = 1; k < l_nopt; k++) {
        int c;
        bool dup;
        do {
            c = rnd() % cfg.k.level;
            dup = false;
            for (int j = 0; j < k; j++) dup |= l_opt[j] == c;
        } while (dup);
        l_opt[k] = c;
    }
    for (int k = l_nopt - 1; k > 0; k--) { int j = rnd() % (k + 1), t = l_opt[k]; l_opt[k] = l_opt[j]; l_opt[j] = t; }
    l_state = L_PLAY;
    l_play();
}

static void l_answer(int i)
{
    l_pick = i;
    l_right = l_opt[i] == l_target;
    bool opened = koch_answer(&cfg.k, l_target, l_right);
    cfg_save();
    l_state = L_RESULT;
    l_until = l_right ? esp_timer_get_time() + 1200000LL : 0;   // right: the next one by itself
    if (opened) {
        char p[32], m[80], s[8];
        char c = MORSE_KOCH[cfg.k.level - 1];
        morse_pretty(morse_code(c), p, sizeof(p));
        snprintf(m, sizeof(m), T(S_MO_NEW_LETTER), c, p);
        ui_toast(m);
        snprintf(s, sizeof(s), "%c %c %c", c, c, c);   // the new letter, three times
        play_text(s, cfg.eff);
        l_until = esp_timer_get_time() + (text_ms(s, cfg.eff) + 800) * 1000LL;
    } else if (!l_right) {
        l_play();   // heard again with the answer in sight
        l_until = 0;
    }
}

static void l_enter(lv_obj_t *root, void *arg)
{
    cfg_load();
    if (!timers_volume()) ui_toast(T(S_MUTED));   // Settings › Sounds
    l_top = centered(root, &font_s, C_DIM, 320, -150);
    ui_one_line(l_top, 320);
    l_circle = letter_circle(root, -66, &l_big);
    l_pat = centered(root, &font_m, C_TEXT, 320, 22);
    l_res = centered(root, &font_s, C_DIM, 320, 60);
    for (int i = 0; i < 4; i++) {
        l_optc[i] = ui_circle(root, OPT_D, C_CARD);
        l_optl[i] = ui_label(l_optc[i], &font_l, C_TEXT, "");
        lv_obj_center(l_optl[i]);
    }
    if (l_target < 0 || l_state == L_RESULT) l_next();   // back from elsewhere: the same question
    else l_play();
    l_render();
}

static void l_leave(void) { if (ui_closing()) { audio_stop(); l_target = -1; } }

static bool l_event(ev_t e, int x, int y)
{
    if (e != EV_TAP) return e == EV_LONG_PRESS || e == EV_DOUBLE_TAP;
    if (l_state == L_RESULT) { l_next(); l_render(); return true; }
    // an option?
    for (int i = 0; i < l_nopt; i++) {
        int dx = x - (SCR_C + opt_x(i, l_nopt)), dy = y - (SCR_C + OPT_Y);
        if (dx * dx + dy * dy <= (OPT_D / 2 + 8) * (OPT_D / 2 + 8)) {
            l_answer(i);
            l_render();
            return true;
        }
    }
    l_play();   // anywhere else: hear it again
    return true;
}

static void l_tick(void)
{
    int64_t now = esp_timer_get_time();
    if (l_state == L_PLAY && now > l_until) { l_state = L_ANSWER; l_render(); }
    else if (l_state == L_RESULT && l_until && now > l_until) { l_next(); l_render(); }
}

const screen_t scr_morse_listen = {"morse-listen", l_enter, l_leave, l_event, l_tick, SCR_NO_SLEEP};

/* ---------------- the key: learn to send, free key ---------------- */

static bool k_free;                 // free key (else the sending course)
static morse_dec_t dk;
static bool k_down;
static int64_t k_up_us;             // when the finger last left (0: not yet)
static int k_target;
static enum { K_WAIT, K_RESULT } k_state;
static bool k_right;
static char k_got;
static int64_t k_t;
static lv_timer_t *k_timer;
static lv_obj_t *k_top, *k_big, *k_circle, *k_pat, *k_res, *k_text, *k_key, *k_keyl;

static void k_render(void)
{
    char b[96], p[48];
    snprintf(b, sizeof(b), T(k_free ? S_MO_FREE_TOP : S_MO_SEND_TOP), md_wpm(&dk));
    ui_set_text(k_top, b);
    // what is being sent right now
    md_signs(&dk, b, sizeof(b));
    morse_pretty(b, p, sizeof(p));
    if (k_free) {
        ui_set_text(k_text, dk.len ? dk.text + (dk.len > 44 ? dk.len - 44 : 0) : T(S_MO_FREE_EMPTY));   // the end
        lv_obj_set_style_text_color(k_text, dk.len ? C_TEXT : C_DIM, 0);
        ui_set_text(k_pat, p);
    } else {
        char c = MORSE_KOCH[k_target];
        b[0] = c;
        b[1] = 0;
        ui_set_text(k_big, b);
        morse_pretty(morse_code(c), b, sizeof(b));
        ui_set_text(k_pat, b);
        if (k_state == K_RESULT) {
            if (k_right) snprintf(b, sizeof(b), "%s", T(S_MO_RIGHT));
            else if (k_got == '?') snprintf(b, sizeof(b), "%s", T(S_MO_UNKNOWN));
            else snprintf(b, sizeof(b), T(S_MO_YOU_SENT), k_got);
            ui_set_text(k_res, b);
            lv_obj_set_style_text_color(k_res, k_right ? C_OK : C_WARN, 0);
        } else {
            ui_set_text(k_res, p);
            lv_obj_set_style_text_color(k_res, ui_accent(), 0);
        }
    }
    lv_obj_set_style_bg_color(k_key, k_down ? ui_accent() : C_CARD, 0);
    lv_obj_set_style_text_color(k_keyl, k_down ? C_BG : C_DIM, 0);
}

static void k_new(void)
{
    int prev = k_target;
    k_target = rnd() % cfg.k.level;
    if (k_target == prev && cfg.k.level > 1) k_target = (k_target + 1) % cfg.k.level;
    k_state = K_WAIT;
    md_clear(&dk);
}

// every 40 ms: the silence so far ends letters and words
static void k_poll(lv_timer_t *t)
{
    int64_t now = esp_timer_get_time();
    if (!k_down && k_up_us) {
        int n = dk.n;
        md_gap(&dk, (int)((now - k_up_us) / 1000));
        if (n && !dk.n) k_render();   // a letter ended
    }
    if (dk.got) {
        dk.got = false;
        if (!k_free) {
            k_got = dk.last;
            k_right = k_got == MORSE_KOCH[k_target];
            k_state = K_RESULT;
            k_t = now;
        }
        k_render();
    }
    if (!k_free && k_state == K_RESULT && now - k_t > (k_right ? 900000 : 1800000)) {
        if (k_right) k_new();
        else { k_state = K_WAIT; md_clear(&dk); }
        k_render();
    }
}

static void k_enter(lv_obj_t *root, void *arg)
{
    cfg_load();
    k_free = arg != NULL;
    k_top = centered(root, &font_s, C_DIM, 320, -150);
    ui_one_line(k_top, 320);
    if (k_free) {
        k_text = centered(root, &font_m, C_TEXT, 330, -62);
        lv_label_set_long_mode(k_text, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(k_text, 120);
        lv_obj_set_style_text_line_space(k_text, -4, 0);
        k_pat = centered(root, &font_m, ui_accent(), 320, 20);
    } else {
        k_circle = letter_circle(root, -76, &k_big);
        k_pat = centered(root, &font_m, C_TEXT, 320, 6);
        k_res = centered(root, &font_s, ui_accent(), 320, 42);
    }
    // the key, a picture: the whole screen is the key
    k_key = ui_circle(root, 150, C_CARD);
    lv_obj_align(k_key, LV_ALIGN_CENTER, 0, 132);
    k_keyl = ui_label(k_key, &font_s, C_DIM, T(S_MO_KEY_HINT));
    lv_obj_set_width(k_keyl, 120);
    lv_obj_set_style_text_align(k_keyl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(k_keyl, LV_LABEL_LONG_WRAP);
    lv_obj_align(k_keyl, LV_ALIGN_CENTER, 0, -16);
    md_init(&dk, cfg.wpm);
    k_down = false;
    k_up_us = 0;
    if (!k_free) k_new();
    input_set_quick_release(true);
    audio_key_begin(cfg.hz, timers_volume());
    k_timer = lv_timer_create(k_poll, 40, NULL);
    k_render();
}

static void k_leave(void)
{
    if (k_timer) { lv_timer_delete(k_timer); k_timer = NULL; }
    input_set_quick_release(false);
    audio_stop();
}

static bool k_event(ev_t e, int x, int y)
{
    switch (e) {
    case EV_TOUCH_DOWN: {
        int64_t t = input_touch_down_us();
        if (k_up_us) md_gap(&dk, (int)((t - k_up_us) / 1000));
        if (dk.got) k_poll(NULL);
        if (!k_free && k_state == K_RESULT) { k_state = K_WAIT; md_clear(&dk); }
        k_down = true;
        audio_key(true);
        k_render();
        return true;
    }
    case EV_TOUCH_UP: {
        if (!k_down) return true;
        k_down = false;
        audio_key(false);
        // the finger left between the last poll that saw it and the next one
        int64_t up = input_touch_last_us() + 6000;
        md_mark(&dk, (int)((up - input_touch_down_us()) / 1000));
        k_up_us = up;
        k_render();
        return true;
    }
    case EV_SWIPE_UP:   // free key: clear the text; course: another letter
        if (k_free) md_clear(&dk);
        else k_new();
        k_render();
        return true;
    case EV_SWIPE_RIGHT: case EV_BOOT_CLICK: case EV_BOOT_LONG: return false;   // back
    default: return true;   // taps and holds are the key
    }
}

const screen_t scr_morse_key = {"morse-key", k_enter, k_leave, k_event, NULL, SCR_NO_SLEEP | SCR_NO_PULL};

/* ---------------- a text in Morse ---------------- */

static char t_text[121];
static kb_arg_t t_kb;
static int64_t t_start;
static int t_ms;
static int t_off[121];              // when each character starts (ms)
static lv_obj_t *t_big, *t_pat, *t_all, *t_arc;
static int t_shown = -2;

static void t_play(void)
{
    // the start of each character, to show the one playing
    int at = 0;
    for (int i = 0; t_text[i]; i++) {
        t_off[i] = at;
        char s[2] = {t_text[i], 0};
        at += text_ms(s, cfg.eff);
    }
    t_ms = text_ms(t_text, cfg.eff);
    play_text(t_text, cfg.eff);
    t_start = esp_timer_get_time();
    t_shown = -2;
}

static void t_update(void)
{
    int el = (int)((esp_timer_get_time() - t_start) / 1000);
    int cur = -1;
    if (el < t_ms) for (int i = 0; t_text[i]; i++) if (t_off[i] <= el) cur = i;
    lv_arc_set_value(t_arc, el >= t_ms ? 1000 : el * 1000 / (t_ms ? t_ms : 1));
    if (cur == t_shown) return;
    t_shown = cur;
    char b[48];
    if (cur < 0) {
        ui_set_text(t_big, IC_PLAY);
        ui_set_text(t_pat, T(S_MO_TAP_AGAIN));
        return;
    }
    char c = t_text[cur];
    if (c >= 'a' && c <= 'z') c -= 32;
    snprintf(b, sizeof(b), "%c", c == ' ' ? ' ' : c);
    ui_set_text(t_big, b);
    const char *m = morse_code(c);
    morse_pretty(m ? m : "", b, sizeof(b));
    ui_set_text(t_pat, b);
}

static void t_enter(lv_obj_t *root, void *arg)
{
    t_arc = lv_arc_create(root);
    lv_obj_set_size(t_arc, SCR_W - 16, SCR_H - 16);
    lv_obj_center(t_arc);
    lv_arc_set_rotation(t_arc, 270);
    lv_arc_set_bg_angles(t_arc, 0, 360);
    lv_arc_set_range(t_arc, 0, 1000);
    lv_obj_remove_style(t_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(t_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(t_arc, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_color(t_arc, C_CARD, LV_PART_MAIN);
    lv_obj_set_style_arc_width(t_arc, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(t_arc, ui_accent(), LV_PART_INDICATOR);
    lv_obj_t *c = letter_circle(root, -80, &t_big);
    (void)c;
    t_pat = centered(root, &font_m, C_TEXT, 320, 10);
    t_all = centered(root, &font_s, C_DIM, 320, 92);
    lv_label_set_long_mode(t_all, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(t_all, 90);
    ui_set_text(t_all, t_text);
    t_shown = -2;
    t_update();
}

static void t_leave(void) { if (ui_closing()) audio_stop(); }

static bool t_event(ev_t e, int x, int y)
{
    if (e == EV_TAP) { t_play(); return true; }
    return false;
}

static void t_tick(void) { t_update(); }

const screen_t scr_morse_text = {"morse-text", t_enter, t_leave, t_event, t_tick, 0};

static void t_typed(const char *text, void *user)
{
    if (!text || !text[0]) return;
    strlcpy(t_text, text, sizeof(t_text));
    t_play();
    ui_push(&scr_morse_text, NULL);
}

static void s_text(void)
{
    cfg_load();
    t_kb = (kb_arg_t){.title = T(S_MO_TEXT_TITLE), .initial = t_text, .maxlen = sizeof(t_text) - 1, .done = t_typed};
    keyboard_open(&t_kb);
}

/* ---------------- the table ---------------- */

static menu_item_t tab_items[64];
static char tab_names[64][2];
static menu_t tab_menu = {S_MO_TABLE, tab_items, 0, 0};

static void tab_value(char *b, int n) { morse_pretty(morse_code(morse_nth(tab_menu.sel)), b, n); }
static void tab_play(void)
{
    char s[2] = {morse_nth(tab_menu.sel), 0};
    play_text(s, cfg.wpm);
}

static void tab_enter(lv_obj_t *r, void *a)
{
    cfg_load();
    int n = morse_count();
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) {
        tab_names[i][0] = morse_nth(i);
        tab_names[i][1] = 0;
        tab_items[i] = (menu_item_t){.icon = IC_PLAY, .str = -1, .text = tab_names[i], .value = tab_value, .select = tab_play};
    }
    tab_menu.count = n;
    scr_menu.enter(r, &tab_menu);
}
static void tab_leave(void) { scr_menu.leave(); if (ui_closing()) audio_stop(); }
static bool tab_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void tab_tick(void) { scr_menu.tick(); }
const screen_t scr_morse_table = {"morse-table", tab_enter, tab_leave, tab_event, tab_tick, 0};

/* ---------------- settings ---------------- */

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void v_wpm(char *b, int n) { cfg_load(); snprintf(b, n, T(S_MO_WPM_V), cfg.wpm); }
static void a_wpm(int d)
{
    cfg.wpm = (uint8_t)clampi(cfg.wpm + d, 5, 35);
    if (cfg.eff > cfg.wpm) cfg.eff = cfg.wpm;
    cfg_save();
    play_text("K", cfg.wpm);
}
static void v_eff(char *b, int n)
{
    cfg_load();
    if (cfg.eff >= cfg.wpm) snprintf(b, n, "%s", T(S_MO_EFF_SAME));
    else snprintf(b, n, T(S_MO_WPM_V), cfg.eff);
}
static void a_eff(int d) { cfg.eff = (uint8_t)clampi(cfg.eff + d, 3, cfg.wpm); cfg_save(); }
static void v_hz(char *b, int n) { cfg_load(); snprintf(b, n, "%d Hz", cfg.hz); }
static void a_hz(int d) { cfg.hz = (uint16_t)clampi(cfg.hz + d * 50, 400, 1200); cfg_save(); play_text("E", cfg.wpm); }
static void s_try(void) { cfg_load(); play_text("PARIS", cfg.eff); }
static void s_reset(void)
{
    koch_init(&cfg.k);
    cfg_save();
    ui_toast(T(S_MO_RESET_DONE));
}

static const menu_item_t set_items[] = {
    {IC_SYNC, S_MO_WPM, NULL, v_wpm, NULL, a_wpm},
    {IC_HOURGLASS, S_MO_EFF, NULL, v_eff, NULL, a_eff},
    {IC_SLIDERS, S_MO_TONE, NULL, v_hz, NULL, a_hz},
    {IC_PLAY, S_MO_TRY, NULL, NULL, s_try},
    {IC_TRASH, S_MO_RESET, NULL, NULL, s_reset, .confirm = true},
};
static menu_t set_menu = {S_APP_SETTINGS, set_items, sizeof(set_items) / sizeof(set_items[0]), 0};

/* ---------------- the app: a round menu ---------------- */

static void v_speed(char *b, int n) { cfg_load(); snprintf(b, n, T(S_MO_WPM_V), cfg.wpm); }

static void v_lesson(char *b, int n)
{
    cfg_load();
    char l[KOCH_N + 1];
    int k = 0;
    for (int i = 0; i < cfg.k.level && i < KOCH_N; i++) l[k++] = MORSE_KOCH[i];
    l[k] = 0;
    snprintf(b, n, T(S_MO_LESSON_V), cfg.k.level - 1, l);
}
static void v_send(char *b, int n) { v_speed(b, n); }

static void v_free(char *b, int n) { snprintf(b, n, "%s", T(S_MO_FREE_V)); }
static void v_text(char *b, int n) { snprintf(b, n, "%s", T(S_MO_TEXT_V)); }

static const menu_item_t top_items[] = {
    {IC_PLAY, S_MO_LEARN_LISTEN, NULL, v_lesson, NULL, NULL, &scr_morse_listen},
    {IC_BOLT, S_MO_LEARN_SEND, NULL, v_send, NULL, NULL, &scr_morse_key, NULL},
    {IC_MAGIC, S_MO_FREE, NULL, v_free, NULL, NULL, &scr_morse_key, (void *)1},
    {IC_KEYBOARD, S_MO_TEXT, NULL, v_text, s_text},
    {IC_INFO, S_MO_TABLE, NULL, NULL, NULL, NULL, &scr_morse_table},
    {IC_COG, S_APP_SETTINGS, NULL, v_speed, NULL, NULL, &scr_menu, &set_menu},
};
static menu_t top_menu = {S_APP_MORSE, top_items, sizeof(top_items) / sizeof(top_items[0]), 0};

MENU_SCREEN(scr_morse, "morse", &top_menu);
