// timer.c - countdown timers: a gallery of the timers (one per page, bezel / swipe up-down to
// move), a page to set a new one with the bezel, a ringing page, the options of a timer
// (pause, more time, rename, keep in the list, delete) and the sound settings. A timer with a
// name stays in the list after it rang and starts again with a tap. A pomodoro goes from work
// to break by itself once its ring is answered.
#include "ui.h"
#include "audio.h"
#include "keyboard.h"
#include "settings.h"
#include "timers.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// pages after the timers
enum { CARD_NEW = -1, CARD_POMO = -2, CARD_SOUND = -3 };
#define EXTRA 3

static int cards[TMR_MAX + EXTRA];   // slot of a timer, or CARD_*
static int n_cards, cur;
static int focus = CARD_NEW;         // the card to show when the gallery opens
static lv_obj_t *arc, *icon_l, *name_l, *time_l, *sub_l, *hint_l, *page_l;
static int shown_used = -1;

extern menu_t timer_sound_menu;

static const int phase_str[] = {S_TMR_WORK, S_TMR_SHORT, S_TMR_LONG};

static void timer_title(const tmr_t *t, char *b, int n)
{
    if (t->name[0]) snprintf(b, n, "%s", t->name);
    else if (t->kind == TMR_POMO) snprintf(b, n, "%s", T(S_TMR_POMO));
    else tmr_fmt_dur(t->total_s, b, n);
}

/* ---------------- the gallery ---------------- */

static void order_cards(void)
{
    int o[TMR_MAX];
    int k = tmr_order(g_tmr, TMR_MAX, timers_now(), o);
    n_cards = 0;
    for (int i = 0; i < k; i++) cards[n_cards++] = o[i];
    cards[n_cards++] = CARD_NEW;
    cards[n_cards++] = CARD_POMO;
    cards[n_cards++] = CARD_SOUND;
    shown_used = k;
}

static void show_card(int c);

static void refresh(void)
{
    int c = cards[cur];
    char b[64];
    snprintf(b, sizeof(b), "%d / %d", cur + 1, n_cards);
    ui_set_text(page_l, b);
    if (c < 0) {
        lv_arc_set_value(arc, 0);
        return;
    }
    const tmr_t *t = &g_tmr[c];
    int64_t now = timers_now();
    tmr_fmt(tmr_left_ms(t, now), b, sizeof(b));
    ui_set_text(time_l, b);
    lv_obj_set_style_text_font(time_l, strlen(b) > 5 ? &font_l : &font_xl, 0);
    lv_arc_set_value(arc, t->state == TMR_IDLE ? 1000 : 1000 - tmr_progress(t, now));
    int s = t->state == TMR_RUNNING ? S_TMR_RUNNING : t->state == TMR_PAUSED ? S_TMR_PAUSED
          : t->state == TMR_RINGING ? S_TMR_DONE : S_TMR_IDLE;
    ui_set_text(sub_l, T(s));
    lv_obj_set_style_text_color(time_l, t->state == TMR_PAUSED ? C_DIM : C_TEXT, 0);
    lv_obj_set_style_arc_color(arc, t->state == TMR_PAUSED || t->state == TMR_IDLE ? C_DIM : ui_accent(),
                               LV_PART_INDICATOR);
}

static void show_card(int c)
{
    char b[64];
    bool timer = c >= 0;
    if (timer) lv_obj_remove_flag(arc, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    if (timer) {
        const tmr_t *t = &g_tmr[c];
        timer_title(t, b, sizeof(b));
        char ph[48];
        snprintf(ph, sizeof(ph), "%s %d/4", T(phase_str[t->phase % 3]), t->phase == POMO_WORK ? t->round % 4 + 1 : (t->round + 3) % 4 + 1);
        // a pomodoro: its phase on top (with a name: the name, the phase underneath)
        ui_set_text(name_l, t->kind == TMR_POMO && !t->name[0] ? ph : b);
        lv_label_set_text(icon_l, "");
        if (t->kind == TMR_POMO && t->name[0]) ui_set_text(hint_l, ph);
        else ui_set_text(hint_l, T(S_TMR_HOLD));
        lv_obj_align(name_l, LV_ALIGN_CENTER, 0, -100);
        lv_obj_align(time_l, LV_ALIGN_CENTER, 0, -6);
        lv_obj_align(sub_l, LV_ALIGN_CENTER, 0, 74);
        refresh();
        return;
    }
    // the extra pages: an icon, a name, a line
    lv_obj_set_style_text_font(time_l, &font_l, 0);
    ui_set_text(time_l, "");
    ui_set_text(hint_l, "");
    if (c == CARD_NEW) {
        lv_label_set_text(icon_l, IC_PLUS);
        ui_set_text(name_l, T(S_TMR_NEW));
        ui_set_text(sub_l, T(S_TMR_NEW_SUB));
    } else if (c == CARD_POMO) {
        pomo_cfg_t pc = timers_pomo();
        lv_label_set_text(icon_l, IC_HOURGLASS);
        ui_set_text(name_l, T(S_TMR_POMO));
        snprintf(b, sizeof(b), T(S_TMR_POMO_SUB), pc.work_min, pc.short_min);
        ui_set_text(sub_l, b);
    } else {
        lv_label_set_text(icon_l, IC_SLIDERS);
        ui_set_text(name_l, T(S_TMR_SOUND));
        int v = timers_volume();
        if (v) snprintf(b, sizeof(b), "%s · %d/10", T(S_TONE_CHIME + g_set.sound_tone % ringtone_count()), v);
        else snprintf(b, sizeof(b), "%s", T(S_MUTED));
        ui_set_text(sub_l, b);
    }
    lv_obj_align(icon_l, LV_ALIGN_CENTER, 0, -70);
    lv_obj_align(name_l, LV_ALIGN_CENTER, 0, 20);
    lv_obj_align(sub_l, LV_ALIGN_CENTER, 0, 64);
    refresh();
}

static void go(int dir)
{
    int n = cur + dir;
    if (n < 0 || n >= n_cards) return;
    cur = n;
    focus = cards[cur];
    show_card(focus);
}

static void enter(lv_obj_t *root, void *arg)
{
    order_cards();
    cur = 0;
    for (int i = 0; i < n_cards; i++) if (cards[i] == focus) cur = i;
    if (focus >= 0 && g_tmr[focus].state == TMR_FREE) cur = 0;   // gone meanwhile
    arc = lv_arc_create(root);
    lv_obj_set_size(arc, SCR_W - 16, SCR_H - 16);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 1000);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, C_CARD, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, ui_accent(), LV_PART_INDICATOR);

    icon_l = ui_label(root, &font_icon, ui_accent(), "");
    name_l = ui_label(root, &font_m, ui_accent(), "");
    ui_one_line(name_l, 320);
    lv_obj_set_style_text_align(name_l, LV_TEXT_ALIGN_CENTER, 0);
    time_l = ui_label(root, &font_xl, C_TEXT, "");
    sub_l = ui_label(root, &font_s, C_DIM, "");
    ui_one_line(sub_l, 330);
    lv_obj_set_style_text_align(sub_l, LV_TEXT_ALIGN_CENTER, 0);
    hint_l = ui_label(root, &font_xs, C_FAINT, "");
    lv_obj_align(hint_l, LV_ALIGN_CENTER, 0, 118);
    page_l = ui_label(root, &font_s, C_FAINT, "");
    lv_obj_align(page_l, LV_ALIGN_CENTER, 0, 168);
    focus = cards[cur];
    show_card(focus);
}

static void leave(void) {}

static void tap(void)
{
    int c = cards[cur];
    int64_t now = timers_now();
    if (c == CARD_NEW) { ui_push(&scr_timer_set, NULL); return; }
    if (c == CARD_SOUND) { ui_push(&scr_menu, &timer_sound_menu); return; }
    if (c == CARD_POMO) {
        pomo_cfg_t pc = timers_pomo();
        int i = tmr_new(g_tmr, TMR_MAX, 0, TMR_POMO, &pc, now);
        if (i < 0) { ui_toast(T(S_TMR_FULL)); return; }
        focus = i;
        ui_rebuild();
        return;
    }
    tmr_t *t = &g_tmr[c];
    pomo_cfg_t pc = timers_pomo();
    switch (t->state) {
    case TMR_RUNNING: tmr_pause(t, now); break;
    case TMR_PAUSED: tmr_resume(t, now); break;
    case TMR_IDLE: tmr_start(t, &pc, now); break;
    case TMR_RINGING: ui_push(&scr_timer_ring, NULL); return;
    }
    show_card(c);
}

static bool event(ev_t e, int x, int y)
{
    switch (e) {
    case EV_DIAL_CW: case EV_SWIPE_UP: go(1); return true;
    case EV_DIAL_CCW: case EV_SWIPE_DOWN: go(-1); return true;
    case EV_TAP: tap(); return true;
    case EV_LONG_PRESS:
        if (cards[cur] >= 0) ui_push(&scr_timer_opts, (void *)(intptr_t)cards[cur]);
        return true;
    default: return false;
    }
}

static void tick(void)
{
    if (tmr_count(g_tmr, TMR_MAX, -1) != shown_used) {   // one went away (rang, deleted)
        order_cards();
        int c = focus;
        cur = 0;
        for (int i = 0; i < n_cards; i++) if (cards[i] == c) cur = i;
        focus = cards[cur];
        show_card(focus);
        return;
    }
    refresh();
}

const screen_t scr_timer = {"timer", enter, leave, event, tick, 0};

/* ---------------- a new timer: the bezel sets the time ---------------- */

static uint32_t set_s = 300;   // the last time set
static lv_obj_t *set_time, *set_arc;
static kb_arg_t set_kb;

static void set_show(void)
{
    char b[24];
    tmr_fmt((int64_t)set_s * 1000, b, sizeof(b));
    ui_set_text(set_time, b);
    lv_obj_set_style_text_font(set_time, strlen(b) > 5 ? &font_l : &font_xl, 0);
    // the ring goes round once an hour, the hours as full turns
    lv_arc_set_value(set_arc, set_s >= 3600 && set_s % 3600 == 0 ? 3600 : set_s % 3600);
}

static int start_new(const char *name)
{
    pomo_cfg_t pc = timers_pomo();
    int i = tmr_new(g_tmr, TMR_MAX, set_s, TMR_PLAIN, &pc, timers_now());
    if (i < 0) { ui_toast(T(S_TMR_FULL)); return -1; }
    if (name && name[0]) {
        strlcpy(g_tmr[i].name, name, TMR_NAME);
        g_tmr[i].saved = 1;
        timers_save();
    }
    focus = i;
    return i;
}

// the keyboard is gone already (the set page on top again): named, it starts and the set
// page goes; cancelled, the set page stays
static void set_named(const char *text, void *user)
{
    if (!text || !text[0]) return;
    if (start_new(text) >= 0) {
        ui_toast(T(S_TMR_SAVED));
        ui_pop();
    }
}

static void set_enter(lv_obj_t *root, void *arg)
{
    set_arc = lv_arc_create(root);
    lv_obj_set_size(set_arc, SCR_W - 16, SCR_H - 16);
    lv_obj_center(set_arc);
    lv_arc_set_rotation(set_arc, 270);
    lv_arc_set_bg_angles(set_arc, 0, 360);
    lv_arc_set_range(set_arc, 0, 3600);
    lv_obj_remove_style(set_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(set_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(set_arc, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(set_arc, C_CARD, LV_PART_MAIN);
    lv_obj_set_style_arc_width(set_arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(set_arc, ui_accent(), LV_PART_INDICATOR);
    lv_obj_t *t = ui_label(root, &font_m, ui_accent(), T(S_TMR_NEW));
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -100);
    set_time = ui_label(root, &font_xl, C_TEXT, "");
    lv_obj_align(set_time, LV_ALIGN_CENTER, 0, -6);
    lv_obj_t *h = ui_label(root, &font_s, C_DIM, T(S_TMR_SET_HINT));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(h, 300);
    lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
    lv_obj_align(h, LV_ALIGN_CENTER, 0, 92);
    lv_obj_t *h2 = ui_label(root, &font_xs, C_FAINT, T(S_TMR_SET_HINT2));
    lv_obj_align(h2, LV_ALIGN_CENTER, 0, 150);
    set_show();
}

static bool set_event(ev_t e, int x, int y)
{
    switch (e) {
    case EV_DIAL_CW: case EV_SWIPE_UP: set_s = tmr_dial(set_s, 1); set_show(); return true;
    case EV_DIAL_CCW: case EV_SWIPE_DOWN: set_s = tmr_dial(set_s, -1); set_show(); return true;
    case EV_TAP:
        if (!set_s) return true;
        if (start_new(NULL) >= 0) ui_pop();
        return true;
    case EV_LONG_PRESS:
        if (!set_s) return true;
        set_kb = (kb_arg_t){.title = T(S_TMR_NAME), .initial = "", .maxlen = TMR_NAME - 1, .done = set_named};
        keyboard_open(&set_kb);
        return true;
    default: return false;
    }
}

const screen_t scr_timer_set = {"timer-set", set_enter, NULL, set_event, NULL, 0};

/* ---------------- ringing ---------------- */

static int ring_i = -1;
static lv_obj_t *ring_arc, *ring_over, *ring_name, *ring_btn1, *ring_btn2;
static int ring_blink;

static lv_obj_t *round_button(lv_obj_t *root, int dx, const char *icon, const char *text, bool primary)
{
    lv_obj_t *c = ui_circle(root, 112, primary ? ui_accent() : C_CARD);
    lv_obj_align(c, LV_ALIGN_CENTER, dx, 112);
    lv_obj_t *i = ui_label(c, &font_m, primary ? C_BG : C_TEXT, icon);
    lv_obj_align(i, LV_ALIGN_CENTER, 0, text ? -14 : 0);
    if (text) {
        lv_obj_t *l = ui_label(c, &font_xs, primary ? C_BG : C_TEXT, text);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 22);
    }
    return c;
}

static void ring_build(lv_obj_t *root)
{
    tmr_t *t = &g_tmr[ring_i];
    ring_arc = lv_arc_create(root);
    lv_obj_set_size(ring_arc, SCR_W - 16, SCR_H - 16);
    lv_obj_center(ring_arc);
    lv_arc_set_bg_angles(ring_arc, 0, 360);
    lv_arc_set_value(ring_arc, 0);
    lv_obj_remove_style(ring_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(ring_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(ring_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring_arc, ui_accent(), LV_PART_MAIN);
    lv_obj_set_style_arc_width(ring_arc, 0, LV_PART_INDICATOR);

    char b[64];
    timer_title(t, b, sizeof(b));
    ring_name = ui_label(root, &font_m, ui_accent(), b);
    ui_one_line(ring_name, 320);
    lv_obj_set_style_text_align(ring_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ring_name, LV_ALIGN_CENTER, 0, -128);
    const char *msg = T(S_TMR_DONE);
    if (t->kind == TMR_POMO) msg = T(t->phase == POMO_WORK ? S_TMR_TO_BREAK : S_TMR_TO_WORK);
    lv_obj_t *m = ui_label(root, &font_l, C_TEXT, msg);
    lv_obj_align(m, LV_ALIGN_CENTER, 0, -70);
    ring_over = ui_label(root, &font_m, C_DIM, "");
    lv_obj_align(ring_over, LV_ALIGN_CENTER, 0, -10);
    // left: more time (a pomodoro: stop); right, the main answer: stop (a pomodoro: next phase)
    if (t->kind == TMR_POMO) {
        ring_btn1 = round_button(root, -68, IC_CLOSE, T(S_TMR_STOP), false);
        ring_btn2 = round_button(root, 68, IC_PLAY, NULL, true);
    } else {
        ring_btn1 = round_button(root, -68, IC_PLUS, "1 min", false);
        ring_btn2 = round_button(root, 68, IC_CHECK, NULL, true);
    }
}

static void ring_update(void)
{
    if (ring_i < 0) return;
    tmr_t *t = &g_tmr[ring_i];
    char b[24], o[28];
    tmr_fmt(timers_now() - t->end_ms, b, sizeof(b));
    snprintf(o, sizeof(o), "+%s", b);
    ui_set_text(ring_over, o);
    // the ring pulses while the sound plays
    bool on = audio_playing() ? (ring_blink++ / 3) % 2 == 0 : true;
    lv_obj_set_style_arc_color(ring_arc, on ? ui_accent() : ui_accent_dark(), LV_PART_MAIN);
}

static void ring_enter(lv_obj_t *root, void *arg)
{
    ring_i = tmr_first(g_tmr, TMR_MAX, TMR_RINGING);
    if (ring_i < 0) { ui_pop(); return; }
    ring_blink = 0;
    ring_build(root);
    ring_update();
}

static void ring_leave(void)
{
    if (ui_closing()) timers_quiet();
}

// the answer: what is left ringing comes next, else back
static void ring_answer(bool primary)
{
    tmr_t *t = &g_tmr[ring_i];
    int64_t now = timers_now();
    pomo_cfg_t pc = timers_pomo();
    focus = ring_i;
    if (t->kind == TMR_POMO) {
        if (primary) tmr_next(t, &pc, now);
        else tmr_stop(t);
    } else {
        if (primary) tmr_stop(t);
        else tmr_add(t, 60, now);
    }
    if (t->state == TMR_FREE) focus = CARD_NEW;
    if (tmr_first(g_tmr, TMR_MAX, TMR_RINGING) >= 0) { ui_rebuild(); return; }
    timers_quiet();
    ui_pop();
}

static bool ring_event(ev_t e, int x, int y)
{
    switch (e) {
    case EV_TAP: {
        // the left button is the only other answer: anywhere else is the main one
        int dx = x - (SCR_C - 68), dy = y - (SCR_C + 112);
        ring_answer(!(dx * dx + dy * dy < 64 * 64));
        return true;
    }
    case EV_BOOT_CLICK: case EV_PWR_CLICK: ring_answer(true); return true;
    case EV_DIAL_CW: case EV_DIAL_CCW: case EV_SWIPE_UP: case EV_SWIPE_DOWN:
        timers_quiet();   // quiet, the answer is still to give
        return true;
    case EV_BOOT_LONG: return false;   // home: the timer stays ringing in the list, quiet
    default: return true;   // no swipe back: the ring is answered
    }
}

static void ring_tick(void) { ring_update(); }

const screen_t scr_timer_ring = {"timer-ring", ring_enter, ring_leave, ring_event, ring_tick, SCR_NO_PULL | SCR_NO_SLEEP};

// from the UI tick: a timer that just ended wakes the screen and rings
void timer_poll(void)
{
    bool fresh;
    int r = timers_check(&fresh);
    if (r < 0 || !fresh) return;
    timers_ring();
    if (display_direct_on()) display_direct_end();
    ui_wake();
    if (ui_current() != &scr_timer_ring) ui_push(&scr_timer_ring, NULL);
    else ui_rebuild();
}

/* ---------------- options of a timer ---------------- */

static int opt_i;
static menu_item_t opt_items[8];
static menu_t opt_menu = {S_APP_TIMER, opt_items, 0, 0};
static kb_arg_t opt_kb;

static void opt_build(void);

static void o_value(char *b, int n) { timer_title(&g_tmr[opt_i], b, n); }
static void o_pause(void)
{
    tmr_t *t = &g_tmr[opt_i];
    if (t->state == TMR_RUNNING) tmr_pause(t, timers_now());
    else tmr_resume(t, timers_now());
    opt_build();
    ui_rebuild();
}
static void o_plus(void) { tmr_add(&g_tmr[opt_i], 60, timers_now()); ui_pop(); }
static void o_restart(void)
{
    pomo_cfg_t pc = timers_pomo();
    tmr_t *t = &g_tmr[opt_i];
    if (t->state == TMR_RINGING) t->state = TMR_PAUSED;   // not a ring any more
    tmr_start(t, &pc, timers_now());
    ui_pop();
}
static void o_stop(void) { tmr_stop(&g_tmr[opt_i]); ui_pop(); }
static void o_named(const char *text, void *user)
{
    if (!text || !text[0]) return;
    tmr_t *t = &g_tmr[opt_i];
    strlcpy(t->name, text, TMR_NAME);
    t->saved = 1;
    timers_save();
    ui_toast(T(S_TMR_SAVED));
}
static void o_rename(void)
{
    opt_kb = (kb_arg_t){.title = T(S_TMR_NAME), .initial = g_tmr[opt_i].name, .maxlen = TMR_NAME - 1, .done = o_named};
    keyboard_open(&opt_kb);
}
static void o_keep_v(char *b, int n) { snprintf(b, n, "%s", T(g_tmr[opt_i].saved ? S_ON : S_OFF)); }
static void o_keep(void)
{
    tmr_t *t = &g_tmr[opt_i];
    if (!t->saved && !t->name[0]) { o_rename(); return; }   // kept by its name
    t->saved = !t->saved;
    timers_save();
    if (!t->saved && t->state == TMR_IDLE) { tmr_stop(t); ui_pop(); }
}
static void o_delete(void)
{
    tmr_t *t = &g_tmr[opt_i];
    bool was = t->saved;
    t->saved = 0;
    tmr_stop(t);
    if (was) timers_save();
    ui_toast(T(S_DELETED));
    ui_pop();
}

static void opt_build(void)
{
    const tmr_t *t = &g_tmr[opt_i];
    int n = 0;
    if (t->state == TMR_RUNNING || t->state == TMR_PAUSED)
        opt_items[n++] = (menu_item_t){t->state == TMR_RUNNING ? IC_PAUSE : IC_PLAY,
                                       t->state == TMR_RUNNING ? S_TMR_PAUSE : S_TMR_RESUME, NULL, o_value, o_pause};
    if (t->state == TMR_RUNNING || t->state == TMR_PAUSED)
        opt_items[n++] = (menu_item_t){IC_PLUS, S_TMR_PLUS1, NULL, NULL, o_plus};
    opt_items[n++] = (menu_item_t){IC_REFRESH, S_TMR_RESTART, NULL, NULL, o_restart};
    if (t->state == TMR_RUNNING || t->state == TMR_PAUSED)
        opt_items[n++] = (menu_item_t){IC_CLOSE, S_TMR_STOP, NULL, NULL, o_stop};
    opt_items[n++] = (menu_item_t){IC_KEYBOARD, S_TR_RENAME, NULL, o_value, o_rename};
    opt_items[n++] = (menu_item_t){IC_SAVE, S_TMR_KEEP, NULL, o_keep_v, o_keep};
    opt_items[n++] = (menu_item_t){IC_TRASH, S_ACT_DELETE, NULL, NULL, o_delete, .confirm = true};
    opt_menu.count = n;
    if (opt_menu.sel >= n) opt_menu.sel = 0;
}

static void opt_enter(lv_obj_t *r, void *a)
{
    if (opt_i != (int)(intptr_t)a) opt_menu.sel = 0;
    opt_i = (int)(intptr_t)a;
    if (opt_i < 0 || opt_i >= TMR_MAX || g_tmr[opt_i].state == TMR_FREE) { ui_pop(); return; }
    opt_build();
    scr_menu.enter(r, &opt_menu);
}
static void opt_leave(void) { scr_menu.leave(); }
static bool opt_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void opt_tick(void) { scr_menu.tick(); }
const screen_t scr_timer_opts = {"timer-opts", opt_enter, opt_leave, opt_event, opt_tick, 0};

/* ---------------- sound settings (also in Settings) ---------------- */

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void preview(void) { audio_ring(g_set.sound_tone % ringtone_count(), timers_volume(), 0); }

static void v_vol(char *b, int n)
{
    int v = timers_volume();
    if (v) snprintf(b, n, "%d / 10", v);
    else snprintf(b, n, "%s", T(S_MUTED));
}
static void a_vol(int d)
{
    g_set.sound_quiet = (uint8_t)(10 - clampi(timers_volume() + d, 0, 10));
    settings_mark();
    preview();
}
static void v_tone(char *b, int n) { snprintf(b, n, "%s", T(S_TONE_CHIME + g_set.sound_tone % ringtone_count())); }
static void a_tone(int d)
{
    int c = ringtone_count();
    g_set.sound_tone = (uint8_t)((g_set.sound_tone % c + d + c) % c);
    settings_mark();
    preview();
}
static void v_len(char *b, int n) { tmr_fmt_dur((uint32_t)timers_ring_s(), b, n); }
static void a_len(int d)
{
    // in order of length: 30 s, 1 min, 2 min, 5 min (stored with 1 min first, the default)
    static const uint8_t by_len[] = {1, 0, 2, 3};
    int k = 0, c = timers_ring_len_count();
    for (int i = 0; i < c; i++) if (by_len[i] == g_set.ring_len % c) k = i;
    g_set.ring_len = by_len[clampi(k + d, 0, c - 1)];
    settings_mark();
}
static void s_try(void) { if (audio_playing()) audio_stop(); else preview(); }

static void v_work(char *b, int n) { snprintf(b, n, "%d min", timers_pomo().work_min); }
static void a_work(int d) { g_set.pomo_work = (uint8_t)clampi(timers_pomo().work_min + d * 5, 5, 120); settings_mark(); }
static void v_short(char *b, int n) { snprintf(b, n, "%d min", timers_pomo().short_min); }
static void a_short(int d) { g_set.pomo_short = (uint8_t)clampi(timers_pomo().short_min + d, 1, 30); settings_mark(); }
static void v_long(char *b, int n) { snprintf(b, n, "%d min", timers_pomo().long_min); }
static void a_long(int d) { g_set.pomo_long = (uint8_t)clampi(timers_pomo().long_min + d * 5, 5, 60); settings_mark(); }

static const menu_item_t sound_items[] = {
    {IC_SLIDERS, S_VOLUME, NULL, v_vol, NULL, a_vol},
    {IC_STAR, S_RINGTONE, NULL, v_tone, NULL, a_tone},
    {IC_PLAY, S_SOUND_TRY, NULL, NULL, s_try},
    {IC_HOURGLASS, S_RING_LEN, NULL, v_len, NULL, a_len},
    {IC_CLOCK, S_POMO_WORK, NULL, v_work, NULL, a_work},
    {IC_HEART, S_POMO_SHORT, NULL, v_short, NULL, a_short},
    {IC_MOON, S_POMO_LONG, NULL, v_long, NULL, a_long},
};
menu_t timer_sound_menu = {S_SOUND, sound_items, sizeof(sound_items) / sizeof(sound_items[0]), 0};
