// dice.c - dice for D&D (and any other tabletop RPG).
//
// Main screen: the die in the middle, the result in big digits, the die types on the lower
// edge. Tap (or shake the pendant) rolls. Swipe right / left: the next / previous die type.
// Many dice: the die makes room for every value, in rows. Bezel: how many
// dice (in Daggerheart: the modifier). Swipe up / down: the roll mode (normal, advantage,
// disadvantage, Daggerheart, Daggerheart with advantage / disadvantage). Long press: options
// (modifier, saved rolls, ability scores, history...); so do three quick taps. BOOT leaves the
// app (in the dice firmware, where this is the only screen, BOOT opens the options).
// Round edge: the battery on the top arc, the last results on the left arc (tap: history).
// Saved rolls have a name (keyboard) and can be renamed, updated, moved and deleted; the history
// survives a restart (NVS "dhist", written a few seconds after the last roll, not at every one).
//
// Daggerheart: two d12, Hope and Fear. The total says "with Hope" or "with Fear" after the
// higher die; doubles are a critical. Advantage adds a d6, disadvantage takes one away.
#include "ui.h"
#include "board.h"
#include "core.h"
#include "sd.h"
#include "settings.h"
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include "esp_random.h"
#include "keyboard.h"
#include "power.h"

#define C_GOLD lv_color_hex(0xFFD54A)
#define C_HOPE lv_color_hex(0xFFC24D)
#define C_FEAR lv_color_hex(0xB07CFF)
#define TRAIL_N 4                  // last results on the left arc
#define DIE_R 100
#define MANY 7                     // from this many values the die makes room for them
#define LOG_DIR SD_MOUNT "/amulet/dice"

static const uint8_t types[] = {4, 6, 8, 10, 12, 20, 100};
#define N_TYPES (int)(sizeof(types) / sizeof(types[0]))

static dice_hist_t hist;           // the last rolls, newest first (NVS "dhist")
static bool hist_loaded;
static uint32_t hist_dirty_at;     // lv tick of the last roll not yet saved (0: saved)
static dice_saved_list_t saved;    // the named rolls (NVS "dsaved")
static bool saved_loaded;

static lv_obj_t *die, *outline, *inner, *num_l, *expr_l, *mode_l, *break_l, *type_l[N_TYPES];
static lv_obj_t *hope_l, *fear_l, *hope_cap, *fear_cap;   // Daggerheart: the two dice at the sides
static lv_point_precise_t pts_out[12], pts_in[8];
static lv_timer_t *anim_t, *shake_t;
static int anim_step;
static dice_result_t last;
static dice_spec_t last_spec;   // the roll of `last` (options may change the current one)
static bool have_last;
static bool many_shown;         // the layout for many dice
static dice_stats_t stats;      // every die ever rolled (NVS "dstats")
static bool stats_loaded;
static int stats_unsaved;       // rolls since the last save
// a roll is counted (history, statistics) once its die landed and no triple tap took it back
static bool pending_commit, prev_have;
static dice_result_t prev_last;
static dice_spec_t prev_spec;
static tap_burst_t burst;
static dice_spec_t burst_spec;  // the roll before the first tap of a row (a triple tap restores it)
static bool roll_on_enter;      // a saved roll was picked: roll it once back on this screen
static lv_obj_t *bat_arc, *bat_l, *trail_l[TRAIL_N];
static int bat_shown;
static bool bat_chg;

static void trail_show(void);
static void commit(void);

static uint32_t rng(void *ctx) { (void)ctx; return esp_random(); }

static int type_index(void)
{
    for (int i = 0; i < N_TYPES; i++)
        if (types[i] == g_set.dice.sides) return i;
    return 5;   // d20
}

static void fix_type(void) { g_set.dice.sides = types[type_index()]; }
static bool dh(void) { return dice_is_dh(&g_set.dice); }

static const int mode_names[DICE_MODES] = {S_DICE_NORMAL, S_DICE_ADV, S_DICE_DIS, S_DICE_DH, S_DICE_DH_ADV, S_DICE_DH_DIS};
static const char *const mode_tags[DICE_MODES] = {"", " ADV", " DIS", " DH", " DH+", " DH-"};

/* ---------------- drawing ---------------- */

// the outline of the die: a polygon per type (d20 with its inner triangle)
static void shape(void)
{
    int s = dh() ? 12 : g_set.dice.sides, n, start = -90;
    float sx = 1, sy = 1;
    switch (s) {
    case 4: n = 3; sy = 1.08f; break;
    case 6: n = 4; start = -45; break;
    case 8: n = 4; sx = 0.86f; break;
    case 10: n = 4; sx = 0.92f; sy = 1.0f; break;
    case 12: n = 5; break;
    case 20: n = 6; break;
    default: n = 10; break;   // d100
    }
    for (int i = 0; i <= n; i++) {
        float a = (start + 360.0f * i / n) * 0.0174533f;
        float r = DIE_R;
        if (s == 10 && (i % 4 == 2)) r = DIE_R * 0.8f;   // d10: shorter bottom tip
        pts_out[i].x = DIE_R + r * sx * cosf(a);
        pts_out[i].y = DIE_R + r * sy * sinf(a) + (s == 4 ? 12 : 0);
    }
    lv_line_set_points(outline, pts_out, n + 1);
    if (s == 20) {   // the facing triangle of a d20
        for (int i = 0; i <= 3; i++) {
            float a = (-90 + 120.0f * i) * 0.0174533f;
            pts_in[i].x = DIE_R + DIE_R * 0.56f * cosf(a + 3.14159f);
            pts_in[i].y = DIE_R + DIE_R * 0.56f * sinf(a + 3.14159f);
        }
        lv_line_set_points(inner, pts_in, 4);
        lv_obj_remove_flag(inner, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(inner, LV_OBJ_FLAG_HIDDEN);
    }
}

static void color(lv_color_t c)
{
    lv_obj_set_style_line_color(outline, c, 0);
    lv_obj_set_style_line_color(inner, c, 0);
    lv_obj_set_style_text_color(num_l, c, 0);
}

static void header(void)
{
    char b[32];
    dice_format(&g_set.dice, b, sizeof(b));
    ui_set_text(expr_l, b);
    if (!have_last || !(last.crit || last.fumble || last.dh != DH_NONE)) {
        ui_set_text(mode_l, g_set.dice.mode ? T(mode_names[g_set.dice.mode]) : "");
        lv_obj_set_style_text_color(mode_l, C_DIM, 0);
    }
    bool d = dh();
    lv_obj_update_flag(hope_l, LV_OBJ_FLAG_HIDDEN, !d);
    lv_obj_update_flag(fear_l, LV_OBJ_FLAG_HIDDEN, !d);
    lv_obj_update_flag(hope_cap, LV_OBJ_FLAG_HIDDEN, !d);
    lv_obj_update_flag(fear_cap, LV_OBJ_FLAG_HIDDEN, !d);
    for (int i = 0; i < N_TYPES; i++) {
        bool sel = !d && i == type_index();
        lv_obj_set_style_text_color(type_l[i], sel ? ui_accent() : C_DIM, 0);
        lv_obj_set_style_text_font(type_l[i], sel ? &font_m : &font_s, 0);
    }
}

// many values: no die outline and no die types, the total at the top and the values in rows
// across the widest part of the screen
static void layout(bool many)
{
    if (many == many_shown) return;
    many_shown = many;
    lv_obj_update_flag(die, LV_OBJ_FLAG_HIDDEN, many);
    for (int i = 0; i < N_TYPES; i++) lv_obj_update_flag(type_l[i], LV_OBJ_FLAG_HIDDEN, many);
    if (many) {
        lv_obj_set_style_text_font(num_l, &font_l, 0);
        lv_obj_align(num_l, LV_ALIGN_TOP_MID, 0, 106);
        lv_obj_set_style_text_font(break_l, &font_m, 0);
        lv_obj_set_size(break_l, 370, LV_SIZE_CONTENT);
        lv_label_set_long_mode(break_l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(break_l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(break_l, 6, 0);
        lv_obj_align(break_l, LV_ALIGN_TOP_MID, 0, 176);
    } else {
        lv_obj_set_style_text_font(num_l, &font_xl, 0);
        lv_obj_align(num_l, LV_ALIGN_CENTER, 0, -4);
        lv_obj_set_style_text_font(break_l, &font_s, 0);
        lv_obj_set_style_text_line_space(break_l, 0, 0);
        ui_one_line(break_l, 250);
        lv_obj_align(break_l, LV_ALIGN_CENTER, 0, 112);
    }
    if (trail_l[0]) trail_show();
}

static int values_of(const dice_spec_t *sp) { return dice_is_dh(sp) ? 2 : sp->count * (sp->mode == DICE_ADV || sp->mode == DICE_DIS ? 2 : 1); }

/* ---------------- statistics: every die ever rolled ---------------- */

static void stats_load(void)
{
    if (stats_loaded) return;
    stats_loaded = true;
    if (!settings_blob_load("dstats", &stats, sizeof(stats))) memset(&stats, 0, sizeof(stats));
}

// the rolls not yet on the card: written together with the statistics, not one file write
// per roll
static char log_buf[2048];
static size_t log_len;

static void log_flush(void)
{
    if (!log_len) return;
    if (sd_ok()) {
        mkdir(SD_MOUNT "/amulet", 0775);
        mkdir(LOG_DIR, 0775);
        FILE *f = fopen(LOG_DIR "/rolls.csv", "a");
        if (f) {
            fwrite(log_buf, 1, log_len, f);
            fclose(f);
        }
    }
    log_len = 0;
}

static void stats_save(void)
{
    log_flush();
    if (!stats_unsaved) return;
    stats_unsaved = 0;
    settings_blob_save("dstats", &stats, sizeof(stats));
}

// the roll counted, and kept for the card (one line per roll)
static void stats_log(const dice_spec_t *sp, const dice_result_t *r)
{
    stats_load();
    dstat_add_roll(&stats, sp, r);
    char e[24], v[DICE_MAX * 2 * 6];
    dice_format(sp, e, sizeof(e));
    dice_breakdown(r, v, sizeof(v));
    if (log_len + sizeof(v) + 64 > sizeof(log_buf)) log_flush();
    int k = snprintf(log_buf + log_len, sizeof(log_buf) - log_len, "%lld,%s%s,%s,%d\n", (long long)time(NULL), e,
                     mode_tags[sp->mode % DICE_MODES], v, r->total);
    if (k > 0 && log_len + k < sizeof(log_buf)) log_len += k;
    if (++stats_unsaved >= 20) stats_save();
}

/* ---------------- history and saved rolls (NVS) ---------------- */

static void hist_load(void)
{
    if (hist_loaded) return;
    hist_loaded = true;
    if (!settings_blob_load("dhist", &hist, sizeof(hist)) || hist.n > DHIST_MAX) memset(&hist, 0, sizeof(hist));
}

static void hist_save(void)
{
    if (!hist_dirty_at) return;
    hist_dirty_at = 0;
    settings_blob_save("dhist", &hist, sizeof(hist));
}

static void saved_load(void)
{
    if (saved_loaded) return;
    saved_loaded = true;
    if (settings_blob_load("dsaved", &saved, sizeof(saved))) { dsaved_fix(&saved); return; }
    // the first time: the unnamed rolls of earlier versions come along, named after the roll
    memset(&saved, 0, sizeof(saved));
    for (int i = 0; i < DICE_FAVS; i++)
        if (g_set.dice_fav[i].count) dsaved_add(&saved, NULL, &g_set.dice_fav[i]);
    settings_blob_save("dsaved", &saved, sizeof(saved));
}

static void saved_save(void) { settings_blob_save("dsaved", &saved, sizeof(saved)); }

/* ---------------- round edge: battery and the last results ---------------- */

static void battery_show(void)
{
    int p = power_battery_percent();
    bool c = power_charging();
    if (p == bat_shown && c == bat_chg) return;
    bat_shown = p;
    bat_chg = c;
    lv_obj_update_flag(bat_arc, LV_OBJ_FLAG_HIDDEN, p < 0);
    lv_obj_update_flag(bat_l, LV_OBJ_FLAG_HIDDEN, p < 0);
    if (p < 0) return;
    lv_color_t col = c ? C_OK : p <= 20 ? C_WARN : ui_accent();
    lv_arc_set_value(bat_arc, p < 3 ? 3 : p);   // a dot even when nearly empty
    lv_obj_set_style_arc_color(bat_arc, col, LV_PART_INDICATOR);
    char b[16];
    snprintf(b, sizeof(b), "%d%%", p);
    lv_label_set_text(bat_l, b);
    lv_obj_set_style_text_color(bat_l, c || p <= 20 ? col : C_DIM, 0);
}

// the results before the one on the die, newest at the top
static void trail_show(void)
{
    hist_load();
    int start = !pending_commit && have_last ? 1 : 0;
    bool hide = many_shown || dh();
    static const uint32_t cols[TRAIL_N] = {0xB8B2A6, 0x8C877D, 0x5E5A53, 0x46433E};
    for (int i = 0; i < TRAIL_N; i++) {
        int k = start + i;
        char b[8] = "";
        if (k < hist.n) snprintf(b, sizeof(b), "%d", hist.e[k].res.total);
        ui_set_text(trail_l[i], b);
        lv_obj_set_style_text_color(trail_l[i], lv_color_hex(cols[i]), 0);
        lv_obj_update_flag(trail_l[i], LV_OBJ_FLAG_HIDDEN, hide);
    }
}

// a new spec: forget the last result on screen
static void changed(void)
{
    have_last = false;
    lv_obj_set_style_translate_x(die, 0, 0);
    lv_obj_set_style_translate_y(die, 0, 0);
    layout(false);
    char b[8];
    snprintf(b, sizeof(b), "%d", dh() ? 12 : g_set.dice.sides);
    lv_label_set_text(num_l, b);
    lv_label_set_text(hope_l, "-");
    lv_label_set_text(fear_l, "-");
    lv_obj_set_style_text_opa(num_l, LV_OPA_30, 0);
    color(ui_accent());
    lv_label_set_text(break_l, T(S_DICE_HINT));
    lv_obj_set_style_text_color(break_l, C_DIM, 0);
    shape();
    header();
    trail_show();
    settings_mark();
}

// wider gaps between the values, so the rows read as single numbers
static void widen(char *b, size_t size)
{
    char t[DICE_MAX * 2 * 10];
    size_t j = 0;
    for (const char *c = b; *c && j + 4 < sizeof(t); c++) {
        if (*c == ' ') { t[j++] = ' '; t[j++] = ' '; }
        t[j++] = *c;
    }
    t[j] = 0;
    snprintf(b, size, "%s", t);
}

// natural 20s and 1s: one die names it, several dice count both
static void nat_text(const dice_result_t *r, char *b, int n)
{
    b[0] = 0;
    if (r->kept_n <= 1) {
        if (r->crit) snprintf(b, n, "%s", T(S_DICE_CRIT));
        else if (r->fumble) snprintf(b, n, "%s", T(S_DICE_FUMBLE));
        return;
    }
    int o = 0;
    if (r->n20) o = snprintf(b, n, T(S_DICE_NAT20_N), r->n20);
    if (r->n1 && o < n) {
        if (o) o += snprintf(b + o, n - o, "  \xC2\xB7  ");
        if (o < n) snprintf(b + o, n - o, T(S_DICE_NAT1_N), r->n1);
    }
}

static void show_result(void)
{
    char b[DICE_MAX * 2 * 10];
    layout(last.dh == DH_NONE && last.n >= MANY);
    snprintf(b, sizeof(b), "%d", last.total);
    lv_label_set_text(num_l, b);
    lv_obj_set_style_text_opa(num_l, LV_OPA_COVER, 0);
    lv_obj_set_style_translate_x(die, 0, 0);
    lv_obj_set_style_translate_y(die, 0, 0);
    color(last.crit ? C_GOLD : last.fumble ? C_WARN : C_TEXT);
    lv_obj_set_style_line_color(outline, last.crit ? C_GOLD : last.fumble ? C_WARN : ui_accent(), 0);
    lv_obj_set_style_line_color(inner, last.crit ? C_GOLD : last.fumble ? C_WARN : ui_accent(), 0);
    if (last.dh != DH_NONE) {   // Daggerheart: the two dice, the outcome, the colour of who won
        lv_color_t c = last.dh == DH_CRIT ? C_GOLD : last.dh == DH_HOPE ? C_HOPE : C_FEAR;
        color(c);
        lv_obj_set_style_line_color(outline, c, 0);
        snprintf(b, sizeof(b), "%d", last.hope);
        lv_label_set_text(hope_l, b);
        snprintf(b, sizeof(b), "%d", last.fear);
        lv_label_set_text(fear_l, b);
        int o = snprintf(b, sizeof(b), "%d + %d", last.hope, last.fear);
        if (last.d6) o += snprintf(b + o, sizeof(b) - o, " %c d6 %d", g_set.dice.mode == DICE_DH_ADV ? '+' : '-', last.d6);
        if (g_set.dice.mod) snprintf(b + o, sizeof(b) - o, " %+d", g_set.dice.mod);
        lv_label_set_text(break_l, b);
        lv_obj_set_style_text_color(break_l, C_DIM, 0);
        ui_set_text(mode_l, T(last.dh == DH_CRIT ? S_DH_CRIT : last.dh == DH_HOPE ? S_DH_WITH_HOPE : S_DH_WITH_FEAR));
        lv_obj_set_style_text_color(mode_l, c, 0);
        return;
    }
    // one die: nothing to break down, unless advantage shows the discarded one
    if (last.n > 1) dice_breakdown(&last, b, sizeof(b));
    else b[0] = 0;
    if (last.n >= MANY) widen(b, sizeof(b));
    if (g_set.dice.mod && last.n >= 1) {
        size_t o = strlen(b);
        snprintf(b + o, sizeof(b) - o, "%s%+d", o ? "  " : "", g_set.dice.mod);
    }
    lv_label_set_text(break_l, b);
    lv_obj_set_style_text_color(break_l, C_DIM, 0);
    char nat[64];
    nat_text(&last, nat, sizeof(nat));
    if (nat[0]) { ui_set_text(mode_l, nat); lv_obj_set_style_text_color(mode_l, last.n20 ? C_GOLD : C_WARN, 0); }
    else { lv_obj_set_style_text_color(mode_l, C_DIM, 0); header(); }
}

/* ---------------- rolling ---------------- */

static void anim_cb(lv_timer_t *t)
{
    anim_step++;
    const int steps = 14;
    if (anim_step >= steps) {
        lv_timer_delete(anim_t);
        anim_t = NULL;
        show_result();
        return;
    }
    // rattling: the die jumps around less and less while random faces flash by (a plain
    // offset, no LVGL transform: those need extra layers and tear on this panel)
    float p = anim_step / (float)steps, amp = 14 * (1 - p);
    lv_obj_set_style_translate_x(die, (int)(amp * sinf(anim_step * 2.3f)), 0);
    lv_obj_set_style_translate_y(die, (int)(-amp * fabsf(cosf(anim_step * 1.7f))), 0);
    char b[8];
    if (dh()) {
        snprintf(b, sizeof(b), "%d", 1 + (int)(esp_random() % 12));
        lv_label_set_text(hope_l, b);
        snprintf(b, sizeof(b), "%d", 1 + (int)(esp_random() % 12));
        lv_label_set_text(fear_l, b);
        snprintf(b, sizeof(b), "%d", 2 + (int)(esp_random() % 23) + g_set.dice.mod);
        lv_label_set_text(num_l, b);
        return;
    }
    int lo = g_set.dice.count + g_set.dice.mod, hi = g_set.dice.count * g_set.dice.sides + g_set.dice.mod;
    snprintf(b, sizeof(b), "%d", lo + (int)(esp_random() % (uint32_t)(hi - lo + 1)));
    lv_label_set_text(num_l, b);
}

// the roll on the die goes into the history and the statistics
static void commit(void)
{
    if (!pending_commit) return;
    pending_commit = false;
    stats_log(&last_spec, &last);
    hist_load();
    dhist_push(&hist, &last_spec, &last);
    hist_dirty_at = lv_tick_get() | 1;
    trail_show();
}

static void roll(void)
{
    if (anim_t) return;
    commit();
    prev_last = last;
    prev_spec = last_spec;
    prev_have = have_last;
    dice_roll(&g_set.dice, rng, NULL, &last);
    have_last = true;
    pending_commit = true;
    last_spec = g_set.dice;
    layout(!dh() && values_of(&g_set.dice) >= MANY);
    if (many_shown) ui_set_text(break_l, "");
    trail_show();
    lv_obj_set_style_text_opa(num_l, LV_OPA_COVER, 0);
    color(C_TEXT);
    lv_obj_set_style_line_color(outline, ui_accent(), 0);
    ui_set_text(break_l, "");
    ui_set_text(mode_l, "");
    anim_step = 0;
    anim_t = lv_timer_create(anim_cb, 45, NULL);
}

// three quick taps: the menu, and the roll (or die type) the first taps made is taken back
static void undo_taps(void)
{
    if (anim_t) { lv_timer_delete(anim_t); anim_t = NULL; }
    if (pending_commit) {
        pending_commit = false;
        last = prev_last;
        last_spec = prev_spec;
        have_last = prev_have;
    }
    g_set.dice = burst_spec;
    if (have_last && !memcmp(&last_spec, &g_set.dice, sizeof(dice_spec_t))) {
        shape();
        header();
        show_result();
        trail_show();
    } else {
        changed();
    }
}

// shake: two strong jolts within 0.6 s
static void shake_cb(lv_timer_t *t)
{
    static uint32_t first, cooldown;
    static int hits;
    vec3_t a;
    // the screen off: no rolls nobody sees (a pendant swinging on the neck would roll on and
    // on), and a slow timer so the chip can sleep
    lv_timer_set_period(t, ui_is_off() ? 1000 : 40);
    if (ui_is_off()) { hits = 0; return; }
    if (!g_set.dice_shake || !board_imu_accel(&a)) return;
    uint32_t now = lv_tick_get();
    if ((int32_t)(now - cooldown) < 0) return;
    float g = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
    if (fabsf(g - 1.0f) < 0.9f) return;
    if (!hits || now - first > 600) { hits = 1; first = now; return; }
    if (++hits >= 2) {
        hits = 0;
        cooldown = now + 1500;
        input_mark_activity();
        roll();
    }
}

/* ---------------- options (long press) ---------------- */

static void v_count(char *b, int n) { snprintf(b, n, "%d", g_set.dice.count); }
static void a_count(int d) { g_set.dice.count = g_set.dice.count + d < 1 ? 1 : g_set.dice.count + d > DICE_MAX ? DICE_MAX : g_set.dice.count + d; settings_mark(); }
static void v_mod(char *b, int n) { snprintf(b, n, "%+d", g_set.dice.mod); }
static void a_mod(int d) { int m = g_set.dice.mod + d; g_set.dice.mod = m < -20 ? -20 : m > 30 ? 30 : m; settings_mark(); }
static void v_mode(char *b, int n) { snprintf(b, n, "%s", T(mode_names[g_set.dice.mode % DICE_MODES])); }
static void a_mode(int d) { g_set.dice.mode = (g_set.dice.mode + d + DICE_MODES) % DICE_MODES; settings_mark(); }
static void v_shake(char *b, int n) { snprintf(b, n, "%s", T(g_set.dice_shake ? S_ON : S_OFF)); }
static void s_shake(void) { g_set.dice_shake = !g_set.dice_shake; settings_mark(); }
static void v_cur(char *b, int n)
{
    char e[24];
    dice_format(&g_set.dice, e, sizeof(e));
    snprintf(b, n, "%s%s", e, mode_tags[g_set.dice.mode % DICE_MODES]);
}
static void v_saved(char *b, int n) { saved_load(); snprintf(b, n, T(S_DICE_N_SAVED), saved.n); }
static void v_hist(char *b, int n) { hist_load(); snprintf(b, n, T(S_DICE_N_ROLLS), hist.n); }

// naming a roll: the keyboard, then the list
static kb_arg_t name_kb;
static char name_init[DSAVED_NAME];
static int name_i;              // the entry renamed, -1: a new one from the current roll

static void named(const char *text, void *user)
{
    if (!text) return;   // cancelled
    if (name_i < 0) {
        if (dsaved_add(&saved, text, &g_set.dice) < 0) { ui_toast(T(S_DICE_FULL)); return; }
        ui_toast(T(S_DICE_SAVED));
    } else if (name_i < saved.n) {
        dsaved_name(saved.e[name_i].name, text, &saved.e[name_i].spec);
    }
    saved_save();
    ui_rebuild();   // the list (or the roll) under the keyboard shows the new name
}

static void ask_name(int i)
{
    saved_load();
    if (i < 0 && saved.n >= DSAVED_MAX) { ui_toast(T(S_DICE_FULL)); return; }
    name_i = i;
    if (i >= 0) snprintf(name_init, sizeof(name_init), "%s", saved.e[i].name);
    else name_init[0] = 0;
    name_kb = (kb_arg_t){.title = T(S_DICE_NAME), .initial = name_init, .maxlen = DSAVED_NAME - 1, .done = named};
    keyboard_open(&name_kb);
}

static void s_save(void)
{
    saved_load();
    if (dsaved_find(&saved, &g_set.dice) >= 0) { ui_toast(T(S_DICE_ALREADY)); return; }
    ask_name(-1);
}
static void s_reset(void) { g_set.dice = (dice_spec_t){1, 20, 0, DICE_NORMAL, 0}; have_last = false; settings_mark(); ui_pop(); }
static void v_doff(char *b, int n)
{
    uint32_t ms = game_off_ms(g_set.dice_off_min);
    if (!ms) snprintf(b, n, "%s", T(S_NEVER));
    else snprintf(b, n, "%d min", (int)(ms / 60000));
}
static void a_doff(int d)
{
    static const uint8_t v[] = {2, 5, 10, 30, 255};
    int k = 1;
    for (int i = 0; i < 5; i++) if (game_off_ms(v[i]) == game_off_ms(g_set.dice_off_min)) k = i;
    k = (k + d + 5) % 5;
    g_set.dice_off_min = v[k] == 5 ? 0 : v[k];
    settings_mark();
}

static const menu_item_t opt_items[] = {
    {IC_STAR, S_DICE_FAVS, NULL, v_saved, NULL, NULL, &scr_dice_favs},
    {IC_SAVE, S_DICE_SAVE, NULL, v_cur, s_save},
    {IC_HISTORY, S_DICE_HISTORY, NULL, v_hist, NULL, NULL, &scr_dice_hist},
    {IC_DICE, S_DICE_COUNT, NULL, v_count, NULL, a_count},
    {IC_PLUS, S_DICE_MOD, NULL, v_mod, NULL, a_mod},
    {IC_DICE_D20, S_DICE_MODE, NULL, v_mode, NULL, a_mode},
    {IC_DICE, S_DICE_STATS, NULL, NULL, NULL, NULL, &scr_dice_stats},
    {IC_STAR, S_DICE_ROLLSTATS, NULL, NULL, NULL, NULL, &scr_dice_rolls},
    {IC_WALK, S_DICE_SHAKE, NULL, v_shake, s_shake},
    {IC_HOURGLASS, S_DICE_OFF, NULL, v_doff, NULL, a_doff},
    {IC_REFRESH, S_DICE_RESET, NULL, NULL, s_reset},
#ifdef AMULET_DICE
    {IC_COG, S_APP_SETTINGS, NULL, NULL, NULL, NULL, &scr_settings},
#endif
};
static menu_t opt_menu = {S_APP_DICE, opt_items, sizeof(opt_items) / sizeof(opt_items[0]), 0};

static void open_options(void)
{
    commit();
    opt_menu.sel = 0;
    ui_push(&scr_menu, &opt_menu);
}

/* ---------------- main screen ---------------- */

static void enter(lv_obj_t *root, void *arg)
{
    many_shown = false;
    stats_load();
    hist_load();
    for (int i = 0; i < TRAIL_N; i++) trail_l[i] = NULL;
    g_set.dice = dice_clamp(g_set.dice);
    fix_type();   // a die we do not draw (saved by hand, damaged settings): back to d20
    // the battery on the top of the rim, its percentage under it
    bat_arc = lv_arc_create(root);
    lv_obj_set_size(bat_arc, SCR_W - 8, SCR_H - 8);
    lv_obj_center(bat_arc);
    lv_arc_set_bg_angles(bat_arc, 246, 294);
    lv_arc_set_range(bat_arc, 0, 100);
    lv_obj_remove_style(bat_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(bat_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(bat_arc, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_width(bat_arc, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(bat_arc, C_FAINT, LV_PART_MAIN);
    bat_l = ui_label(root, &font_xs, C_DIM, "");
    lv_obj_align(bat_l, LV_ALIGN_TOP_MID, 0, 16);
    bat_shown = -2;
    expr_l = ui_label(root, &font_m, ui_accent(), "");
    lv_obj_align(expr_l, LV_ALIGN_TOP_MID, 0, 40);
    mode_l = ui_label(root, &font_s, C_DIM, "");
    ui_one_line(mode_l, 250);
    lv_obj_set_style_text_align(mode_l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(mode_l, LV_ALIGN_TOP_MID, 0, 80);

    die = lv_obj_create(root);
    lv_obj_remove_style_all(die);
    lv_obj_set_size(die, DIE_R * 2 + 1, DIE_R * 2 + 26);
    lv_obj_align(die, LV_ALIGN_CENTER, 0, -6);
    lv_obj_remove_flag(die, LV_OBJ_FLAG_SCROLLABLE);
    outline = lv_line_create(die);
    inner = lv_line_create(die);
    for (int k = 0; k < 2; k++) {
        lv_obj_t *l = k ? inner : outline;
        lv_obj_set_style_line_width(l, k ? 2 : 4, 0);
        lv_obj_set_style_line_rounded(l, true, 0);
        lv_obj_set_style_line_opa(l, k ? LV_OPA_50 : LV_OPA_COVER, 0);
    }
    num_l = ui_label(root, &font_xl, C_TEXT, "");
    lv_obj_align(num_l, LV_ALIGN_CENTER, 0, -4);
    hope_l = ui_label(root, &font_l, C_HOPE, "-");
    lv_obj_align(hope_l, LV_ALIGN_CENTER, -160, -16);
    fear_l = ui_label(root, &font_l, C_FEAR, "-");
    lv_obj_align(fear_l, LV_ALIGN_CENTER, 160, -16);
    hope_cap = ui_label(root, &font_s, C_HOPE, T(S_DH_HOPE));
    lv_obj_align(hope_cap, LV_ALIGN_CENTER, -160, 24);
    fear_cap = ui_label(root, &font_s, C_FEAR, T(S_DH_FEAR));
    lv_obj_align(fear_cap, LV_ALIGN_CENTER, 160, 24);
    break_l = ui_label(root, &font_s, C_DIM, "");
    ui_one_line(break_l, 250);
    lv_obj_align(break_l, LV_ALIGN_CENTER, 0, 112);

    // die types along the lower edge, from 7 to 5 o'clock
    for (int i = 0; i < N_TYPES; i++) {
        char b[8];
        snprintf(b, sizeof(b), "d%d", types[i]);
        type_l[i] = ui_label(root, &font_s, C_DIM, b);
        float a = (138 - i * 16) * 0.0174533f;
        lv_obj_align(type_l[i], LV_ALIGN_CENTER, (int)(196 * cosf(a)), (int)(196 * sinf(a)));
    }
    // the last results on the left arc, from 10 o'clock down to 9
    for (int i = 0; i < TRAIL_N; i++) {
        trail_l[i] = ui_label(root, &font_s, C_DIM, "");
        float a = (220 - i * 18) * 0.0174533f;
        lv_obj_align(trail_l[i], LV_ALIGN_CENTER, (int)(192 * cosf(a)), (int)(192 * sinf(a)));
    }
    battery_show();
    shake_t = lv_timer_create(shake_cb, 40, NULL);
    if (have_last && !memcmp(&last_spec, &g_set.dice, sizeof(dice_spec_t))) { shape(); header(); show_result(); trail_show(); }
    else changed();
    if (roll_on_enter) { roll_on_enter = false; roll(); }
}

static void leave(void)
{
    if (anim_t) { lv_timer_delete(anim_t); anim_t = NULL; show_result(); }
    if (shake_t) { lv_timer_delete(shake_t); shake_t = NULL; }
    commit();
    settings_flush();
    stats_save();
    hist_save();
}

static void tick(void)
{
    uint32_t now = lv_tick_get();
    // the roll counts once no third tap can take it back
    if (pending_commit && !anim_t && now - burst.t > TAPS_GAP_MS) commit();
    if (hist_dirty_at && now - hist_dirty_at > 4000) { hist_save(); stats_save(); }
    battery_show();
}

static void set_type(int i)
{
    if (dh()) g_set.dice.mode = DICE_NORMAL;   // picking a die leaves Daggerheart
    g_set.dice.sides = types[(i + N_TYPES) % N_TYPES];
    if (g_set.dice.sides != 20 && g_set.dice.mode) g_set.dice.mode = DICE_NORMAL;   // adv/dis: a d20 thing
    changed();
}

static void set_mode(int d)
{
    g_set.dice.mode = (g_set.dice.mode + d + DICE_MODES) % DICE_MODES;
    if ((g_set.dice.mode == DICE_ADV || g_set.dice.mode == DICE_DIS) && g_set.dice.sides != 20) g_set.dice.sides = 20;
    changed();
}

// bezel: how many dice; in Daggerheart (always two d12) the modifier instead
static void step_count(int d)
{
    if (dh()) {
        int m = g_set.dice.mod + d;
        g_set.dice.mod = m < -20 ? -20 : m > 30 ? 30 : m;
    } else {
        int c = g_set.dice.count + d;
        if (c < 1 || c > DICE_MAX) return;
        g_set.dice.count = c;
    }
    changed();
}

static bool hit(lv_obj_t *o, int x, int y, int m)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    return x >= a.x1 - m && x <= a.x2 + m && y >= a.y1 - m && y <= a.y2 + m;
}

static bool event(ev_t e, int x, int y)
{
    if (e == EV_TAP) {   // three quick taps: the options
        if (tap_burst_add(&burst, lv_tick_get(), x, y) == 1) burst_spec = g_set.dice;
        else if (burst.n >= 3) {
            burst.n = 0;
            undo_taps();
            open_options();
            return true;
        }
    }
#ifdef AMULET_DICE
    // the only screen of the dice firmware: BOOT opens the options (held: nothing to go back to)
    if (e == EV_BOOT_CLICK) { if (anim_t) return true; open_options(); return true; }
    if (e == EV_BOOT_LONG) return true;
#endif
    if (anim_t && e != EV_BOOT_CLICK && e != EV_BOOT_LONG) return true;   // let the die land
    switch (e) {
    case EV_TAP:
        for (int i = 0; i < TRAIL_N; i++)   // the last results: the history
            if (trail_l[i] && lv_label_get_text(trail_l[i])[0] && hit(trail_l[i], x, y, 16)) {
                commit();
                ui_push(&scr_dice_hist, NULL);
                return true;
            }
        for (int i = 0; i < N_TYPES; i++) {   // tap on a die type
            lv_area_t a;
            lv_obj_get_coords(type_l[i], &a);
            if (x >= a.x1 - 14 && x <= a.x2 + 14 && y >= a.y1 - 14 && y <= a.y2 + 14) { set_type(i); return true; }
        }
        roll();
        return true;
    // swipe right: the next die type (the row runs left to right); BOOT leaves the app
    case EV_SWIPE_RIGHT: set_type(dh() ? type_index() : type_index() + 1); return true;
    case EV_SWIPE_LEFT: set_type(dh() ? type_index() : type_index() - 1); return true;
    case EV_DIAL_CW: step_count(1); return true;
    case EV_DIAL_CCW: step_count(-1); return true;
    case EV_SWIPE_UP: set_mode(1); return true;
    case EV_SWIPE_DOWN: set_mode(-1); return true;
    case EV_LONG_PRESS: open_options(); return true;
    default: return false;
    }
}

#ifdef AMULET_DICE
const screen_t scr_dice = {"dice", enter, leave, event, tick, SCR_NO_STATUS | SCR_GAME | SCR_NO_PULL};
#else
const screen_t scr_dice = {"dice", enter, leave, event, tick, SCR_NO_STATUS | SCR_GAME};
#endif

/* ---------------- saved rolls: a named list ---------------- */

static menu_item_t fav_items[DSAVED_MAX + 1];
static menu_t fav_menu = {S_DICE_FAVS, fav_items, 0, 0};
static int one_i;   // the saved roll open in scr_dice_one
static menu_t one_menu;

static void fav_value(char *b, int n)
{
    int i = fav_menu.sel - 1;
    if (i < 0 || i >= saved.n) { v_cur(b, n); return; }
    char e[24];
    dice_format(&saved.e[i].spec, e, sizeof(e));
    snprintf(b, n, "%s%s", e, mode_tags[saved.e[i].spec.mode % DICE_MODES]);
}

static void fav_add(void) { s_save(); }
static void fav_open(void)
{
    one_i = fav_menu.sel - 1;
    one_menu.sel = 0;
    ui_push(&scr_dice_one, NULL);
}

static void fav_enter(lv_obj_t *root, void *arg)
{
    saved_load();
    int n = 0;
    fav_items[n++] = (menu_item_t){.icon = IC_PLUS, .str = S_DICE_SAVE_NEW, .value = fav_value, .select = fav_add};
    for (int i = 0; i < saved.n; i++)
        fav_items[n++] = (menu_item_t){.icon = IC_STAR, .str = -1, .text = saved.e[i].name, .value = fav_value, .select = fav_open};
    fav_menu.count = n;
    if (fav_menu.sel >= n) fav_menu.sel = n - 1;
    if (fav_menu.sel < 0) fav_menu.sel = 0;
    scr_menu.enter(root, &fav_menu);
}
static void fav_leave(void) { scr_menu.leave(); }
static bool fav_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void fav_tick(void) { scr_menu.tick(); }
const screen_t scr_dice_favs = {"dice-favs", fav_enter, fav_leave, fav_event, fav_tick, 0};

// back to the dice, whatever is open on top of them
static void to_dice(void)
{
    for (int k = 0; k < 8 && ui_current() != &scr_dice; k++) ui_pop();
}

static void one_roll(void)
{
    if (one_i >= saved.n) return;
    g_set.dice = dice_clamp(saved.e[one_i].spec);
    fix_type();
    have_last = false;
    settings_mark();
    roll_on_enter = true;
    to_dice();
}
static void one_value(char *b, int n)
{
    if (one_i >= saved.n) { b[0] = 0; return; }
    char e[24];
    dice_format(&saved.e[one_i].spec, e, sizeof(e));
    snprintf(b, n, "%s  \xC2\xB7  %s%s", saved.e[one_i].name, e, mode_tags[saved.e[one_i].spec.mode % DICE_MODES]);
}
static void one_rename(void) { ask_name(one_i); }
static void one_replace(void)
{
    if (one_i >= saved.n) return;
    saved.e[one_i].spec = dice_clamp(g_set.dice);
    saved_save();
    ui_toast(T(S_DICE_UPDATED));
}
static void one_move(int d)
{
    int j = dsaved_move(&saved, one_i, d);
    if (j == one_i) return;
    one_i = j;
    fav_menu.sel = j + 1;
    saved_save();
}
static void one_up(void) { one_move(-1); }
static void one_down(void) { one_move(1); }
static void one_delete(void)
{
    dsaved_del(&saved, one_i);
    saved_save();
    ui_toast(T(S_DELETED));
    ui_pop();
}

static const menu_item_t one_items[] = {
    {IC_DICE_D20, S_DICE_ROLL_IT, NULL, one_value, one_roll},
    {IC_KEYBOARD, S_RENAME, NULL, NULL, one_rename},
    {IC_SAVE, S_DICE_REPLACE, NULL, v_cur, one_replace, .confirm = true},
    {IC_LEFT, S_MOVE_UP, NULL, NULL, one_up},
    {IC_RIGHT, S_MOVE_DOWN, NULL, NULL, one_down},
    {IC_TRASH, S_ACT_DELETE, NULL, NULL, one_delete, .confirm = true},
};
static menu_t one_menu = {S_DICE_FAVS, one_items, sizeof(one_items) / sizeof(one_items[0]), 0};

static void one_enter(lv_obj_t *root, void *arg)
{
    if (one_i >= saved.n) one_i = saved.n ? saved.n - 1 : 0;
    scr_menu.enter(root, &one_menu);
}
static void one_leave(void) { scr_menu.leave(); }
static bool one_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void one_tick(void) { scr_menu.tick(); }
const screen_t scr_dice_one = {"dice-saved", one_enter, one_leave, one_event, one_tick, 0};

/* ---------------- history ---------------- */

static menu_item_t h_items[DHIST_MAX];
static char h_text[DHIST_MAX][24];
static menu_t h_menu = {S_DICE_HISTORY, h_items, 0, 0};

static void h_value(char *b, int n)
{
    const dice_hist_entry_t *h = &hist.e[h_menu.sel];
    char d[64];
    if (h->res.dh != DH_NONE) {
        snprintf(b, n, "%s  \xC2\xB7  %d + %d", T(h->res.dh == DH_CRIT ? S_DH_CRIT : h->res.dh == DH_HOPE ? S_DH_WITH_HOPE : S_DH_WITH_FEAR),
                 h->res.hope, h->res.fear);
        return;
    }
    dice_breakdown(&h->res, d, sizeof(d));
    char nat[64];
    nat_text(&h->res, nat, sizeof(nat));
    snprintf(b, n, "%s%s%s", nat, nat[0] && h->res.n > 1 ? "  \xC2\xB7  " : "", h->res.n > 1 ? d : "");
}

static void h_enter(lv_obj_t *root, void *arg)
{
    hist_load();
    for (int i = 0; i < hist.n; i++) {
        char b[16];
        dice_format(&hist.e[i].spec, b, sizeof(b));
        snprintf(h_text[i], sizeof(h_text[i]), "%d  \xC2\xB7  %s%s", hist.e[i].res.total, b, mode_tags[hist.e[i].spec.mode % DICE_MODES]);
        h_items[i] = (menu_item_t){.icon = i ? IC_HISTORY : IC_DICE_D20, .str = -1, .text = h_text[i], .value = h_value};
    }
    h_menu.count = hist.n;
    h_menu.sel = 0;
    if (!hist.n) {
        lv_obj_t *l = ui_label(root, &font_m, C_DIM, T(S_DICE_NO_HISTORY));
        lv_obj_center(l);
        return;
    }
    scr_menu.enter(root, &h_menu);
}
static void h_leave(void) { if (h_menu.count) scr_menu.leave(); }
static bool h_event(ev_t e, int x, int y) { return h_menu.count && scr_menu.event(e, x, y); }
static void h_tick(void) { if (h_menu.count) scr_menu.tick(); }
const screen_t scr_dice_hist = {"dice-history", h_enter, h_leave, h_event, h_tick, 0};

/* ---------------- ability scores: 4d6 drop the lowest, six times ---------------- */

static int scores[6];
static bool scores_done;
static lv_obj_t *sc_num[6], *sc_mod[6], *sc_total;

static void stats_roll(void)
{
    dice_spec_t s = {4, 6, 0, DICE_NORMAL, 1};
    for (int i = 0; i < 6; i++) {
        dice_result_t r;
        dice_roll(&s, rng, NULL, &r);
        stats_log(&s, &r);
        scores[i] = r.total;
    }
    scores_done = true;
}

static void stats_show(void)
{
    int sum = 0;
    for (int i = 0; i < 6; i++) {
        char b[12];
        snprintf(b, sizeof(b), "%d", scores[i]);
        lv_label_set_text(sc_num[i], b);
        snprintf(b, sizeof(b), "%+d", dice_ability_mod(scores[i]));
        lv_label_set_text(sc_mod[i], b);
        lv_obj_set_style_text_color(sc_num[i], scores[i] >= 16 ? C_GOLD : scores[i] <= 7 ? C_WARN : C_TEXT, 0);
        sum += scores[i];
    }
    char b[48];
    snprintf(b, sizeof(b), T(S_DICE_TOTAL), sum);
    lv_label_set_text(sc_total, b);
}

static void stats_enter(lv_obj_t *root, void *arg)
{
    if (!scores_done) stats_roll();
    lv_obj_t *t = ui_label(root, &font_s, ui_accent(), T(S_DICE_STATS));
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -34);
    sc_total = ui_label(root, &font_m, C_TEXT, "");
    lv_obj_align(sc_total, LV_ALIGN_CENTER, 0, 2);
    lv_obj_t *h = ui_label(root, &font_s, C_DIM, T(S_DICE_REROLL));
    lv_obj_align(h, LV_ALIGN_CENTER, 0, 38);
    for (int i = 0; i < 6; i++) {
        lv_obj_t *d = ui_circle(root, 96, C_CARD);
        lv_obj_set_style_border_color(d, ui_accent_dark(), 0);
        lv_obj_set_style_border_width(d, 2, 0);
        float a = (-90 + i * 60) * 0.0174533f;
        lv_obj_align(d, LV_ALIGN_CENTER, (int)(160 * cosf(a)), (int)(160 * sinf(a)));
        sc_num[i] = ui_label(d, &font_l, C_TEXT, "");
        lv_obj_align(sc_num[i], LV_ALIGN_CENTER, 0, -10);
        sc_mod[i] = ui_label(d, &font_s, C_DIM, "");
        lv_obj_align(sc_mod[i], LV_ALIGN_CENTER, 0, 26);
    }
    stats_show();
}

static bool stats_event(ev_t e, int x, int y)
{
    if (e == EV_TAP || e == EV_DIAL_CW || e == EV_DIAL_CCW) { stats_roll(); stats_show(); return true; }
    return false;
}

const screen_t scr_dice_stats = {"dice-stats", stats_enter, NULL, stats_event, NULL, SCR_NO_STATUS};

/* ---------------- roll statistics: are the dice fair? ---------------- */

static menu_item_t rs_items[DSTAT_TYPES + 2];
static char rs_text[DSTAT_TYPES][24];
static menu_t rs_menu = {S_DICE_ROLLSTATS, rs_items, 0, 0};
static int rs_sides[DSTAT_TYPES + 2];   // the die of each item (0: not a die)

static void rs_luck(char *b, int n)
{
    uint32_t c = dstat_count(&stats, 0);
    if (!c) { snprintf(b, n, "%s", T(S_DICE_NO_ROLLS)); return; }
    snprintf(b, n, T(S_DICE_LUCK_V), dstat_luck(&stats), (unsigned)c);
}

static void rs_mean(char *b, int n)
{
    int k = rs_sides[rs_menu.sel];
    snprintf(b, n, T(S_DICE_MEAN_V), dstat_mean(&stats, k), (k + 1) / 2.0);
}

static void rs_reset(void)
{
    memset(&stats, 0, sizeof(stats));
    stats_unsaved = 0;
    settings_blob_save("dstats", &stats, sizeof(stats));
    ui_toast(T(S_DELETED));
    ui_pop();
}

static void rs_enter(lv_obj_t *root, void *arg)
{
    stats_load();
    stats_save();
    int n = 0;
    rs_items[n] = (menu_item_t){.icon = IC_STAR, .str = S_DICE_LUCK, .value = rs_luck};
    rs_sides[n++] = 0;
    for (int t = 0; t < DSTAT_TYPES; t++) {
        int k = dstat_sides[t];
        uint32_t c = dstat_count(&stats, k);
        if (!c) continue;
        double p = dstat_fair_p(&stats, k);
        snprintf(rs_text[t], sizeof(rs_text[t]), T(S_DICE_TYPE_N), k, (unsigned)c);
        rs_items[n] = (menu_item_t){.icon = p < 0 ? IC_DICE : p < 0.01 ? IC_WARN : IC_CHECK, .str = -1,
                                    .text = rs_text[t], .value = rs_mean, .open = &scr_dice_faces,
                                    .arg = (void *)(intptr_t)k};
        rs_sides[n++] = k;
    }
    if (n > 1) {
        rs_items[n] = (menu_item_t){.icon = IC_TRASH, .str = S_DICE_STATS_RESET, .select = rs_reset, .confirm = true};
        rs_sides[n++] = 0;
    }
    rs_menu.count = n;
    if (rs_menu.sel >= n) rs_menu.sel = 0;
    scr_menu.enter(root, &rs_menu);
}
static void rs_leave(void) { scr_menu.leave(); }
static bool rs_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void rs_tick(void) { scr_menu.tick(); }
const screen_t scr_dice_rolls = {"dice-rolls", rs_enter, rs_leave, rs_event, rs_tick, 0};

// one die: how often each face came up, against the expected line
#define BARS_W 330
#define BARS_H 150
static void faces_enter(lv_obj_t *root, void *arg)
{
    int k = (int)(intptr_t)arg;
    if (dstat_type(k) < 0) return;
    uint32_t c = dstat_count(&stats, k), f[100] = {0}, top = 1;
    int o = 0, t = dstat_type(k);
    for (int i = 0; i < t; i++) o += dstat_sides[i];
    for (int v = 0; v < k; v++) { f[v] = stats.face[o + v]; if (f[v] > top) top = f[v]; }
    double e = c / (double)k;
    if (e > top) top = (uint32_t)ceil(e);
    char b[64];
    snprintf(b, sizeof(b), T(S_DICE_TYPE_N), k, (unsigned)c);
    lv_obj_t *l = ui_label(root, &font_m, ui_accent(), b);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 62);
    snprintf(b, sizeof(b), T(S_DICE_MEAN_V), dstat_mean(&stats, k), (k + 1) / 2.0);
    l = ui_label(root, &font_s, C_TEXT, b);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 106);
    // the bars, bottom-aligned in a box in the middle
    int gap = k <= 20 ? 4 : 1, bw = (BARS_W - gap * (k - 1)) / k;
    int x0 = SCR_C - (bw * k + gap * (k - 1)) / 2, y1 = SCR_C + 80;
    for (int v = 0; v < k; v++) {
        int h = (int)lround((double)f[v] * BARS_H / top);
        lv_obj_t *r = lv_obj_create(root);
        lv_obj_remove_style_all(r);
        lv_obj_set_style_bg_color(r, ui_accent(), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_size(r, bw, h < 2 ? 2 : h);
        lv_obj_set_pos(r, x0 + v * (bw + gap), y1 - (h < 2 ? 2 : h));
    }
    // the expected count of every face
    lv_obj_t *line = lv_obj_create(root);
    lv_obj_remove_style_all(line);
    lv_obj_set_style_bg_color(line, C_TEXT, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    int ye = y1 - (int)lround(e * BARS_H / top);
    lv_obj_set_size(line, bw * k + gap * (k - 1) + 16, 2);
    lv_obj_set_pos(line, x0 - 8, ye);
    // the faces at the ends, and the verdict
    snprintf(b, sizeof(b), "1");
    l = ui_label(root, &font_xs, C_DIM, b);
    lv_obj_set_pos(l, x0, y1 + 6);
    snprintf(b, sizeof(b), "%d", k);
    l = ui_label(root, &font_xs, C_DIM, b);
    lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -(SCR_W - (x0 + bw * k + gap * (k - 1))), y1 + 6);
    double p = dstat_fair_p(&stats, k);
    l = ui_label(root, &font_s, p < 0 ? C_DIM : p < 0.01 ? C_WARN : ui_accent(),
                 T(p < 0 ? S_DICE_FEW : p < 0.01 ? S_DICE_UNFAIR : S_DICE_FAIR));
    lv_obj_set_width(l, 300);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y1 + 34);
}

static bool faces_event(ev_t e, int x, int y)
{
    if (e == EV_TAP) { ui_pop(); return true; }
    return false;
}

const screen_t scr_dice_faces = {"dice-faces", faces_enter, NULL, faces_event, NULL, SCR_NO_STATUS};
