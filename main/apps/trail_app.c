// trail_app.c - Trail: record the walk and go back along it, save places and walk to them.
//
// No maps: the GPS (-G board) gives the position and the gyroscope with the GPS course the
// direction (gps.c). While a trail is recorded (trail.c, also with the app closed) a point is
// kept every 30 s; "Retrace your steps" then shows the walked line around the pendant and a
// dot on the rim that points to the next point back, with the distance left. A saved place
// (a parked car...) is shown as a compass: the rose turns with the walker and a needle points
// to the place, as the crow flies.
// The direction is known after a few steps with the screen forward; until then the view is
// north up and a line asks to walk.
#include "ui.h"
#include "board.h"
#include "core.h"
#include "gps.h"
#include "keyboard.h"
#include "ota.h"
#include "power.h"
#include "sd.h"
#include "settings.h"
#include "trail.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define VIEW_PTS  240        // points of the drawn line (a long trail is thinned)
#define RIM_R     196        // the direction dot on the rim
#define ARRIVE_M  15         // a place counts as reached this close
#define ROSE_R    186        // the compass rose of a place: letters and ticks
#define NEEDLE_R0 96         // the needle to the place, from here...
#define NEEDLE_R1 152        // ...to its tip

/* ---------------- drawing helpers ---------------- */

// metres east / north of (lat0, lon0) (fine for a walk)
static void to_m(double lat0, double lon0, double lat, double lon, double *e, double *n)
{
    *e = (lon - lon0) * cos(lat0 * M_PI / 180) * 111320.0;
    *n = (lat - lat0) * 110574.0;
}

// on screen around (cx, cy): rot = the compass direction at the top, scale in px per metre
static lv_point_precise_t to_px(double e, double n, float rot, double scale, int cx, int cy)
{
    double a = rot * M_PI / 180, c = cos(a), s = sin(a);
    double x = (e * c - n * s) * scale, y = -(e * s + n * c) * scale;
    if (x > 3000) x = 3000;
    if (x < -3000) x = -3000;
    if (y > 3000) y = 3000;
    if (y < -3000) y = -3000;
    return (lv_point_precise_t){cx + x, cy + y};
}

// the track as a line: at most VIEW_PTS points (always the last one)
static int track_line(lv_point_precise_t *out, const geo_pt_t *p, int n, double lat0, double lon0, float rot,
                      double scale, int cx, int cy)
{
    int step = (n + VIEW_PTS - 2) / (VIEW_PTS - 1);
    if (step < 1) step = 1;
    int k = 0;
    for (int i = 0; i < n && k < VIEW_PTS; i += step) {
        double e, no;
        to_m(lat0, lon0, p[i].lat, p[i].lon, &e, &no);
        out[k++] = to_px(e, no, rot, scale, cx, cy);
        if (i + step >= n && i != n - 1 && k < VIEW_PTS) {   // the end of the track
            to_m(lat0, lon0, p[n - 1].lat, p[n - 1].lon, &e, &no);
            out[k++] = to_px(e, no, rot, scale, cx, cy);
        }
    }
    return k;
}

static lv_obj_t *line_obj(lv_obj_t *root, lv_color_t c, int w)
{
    lv_obj_t *l = lv_line_create(root);
    lv_obj_set_size(l, SCR_W, SCR_H);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_style_line_color(l, c, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static lv_obj_t *dot_obj(lv_obj_t *root, int d, lv_color_t c)
{
    lv_obj_t *o = ui_circle(root, d, c);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

static void place_dot(lv_obj_t *o, float x, float y)
{
    lv_obj_align(o, LV_ALIGN_CENTER, (int)(x - SCR_C), (int)(y - SCR_C));
    lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// battery and satellites at the top
static void top_line(lv_obj_t *l)
{
    char b[96], bat[64];
    ui_battery_icon(bat, sizeof(bat));
    gps_info_t g;
    float h;
    gps_get(&g, &h);
    if (g.fix) snprintf(b, sizeof(b), "%s   " IC_SATELLITE " %d", bat, g.sats_used);
    else snprintf(b, sizeof(b), "%s", bat);
    ui_set_text(l, b);
}

static lv_obj_t *top_label(lv_obj_t *root)
{
    lv_obj_t *l = ui_label(root, &font_s, C_DIM, "");
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 22);
    return l;
}

// "Looking for satellites" + how many are in view, or no GPS
static void searching_text(lv_obj_t *title, lv_obj_t *sub)
{
    gps_info_t g;
    float h;
    gps_get(&g, &h);
    char b[96];
    if (gps_state() == GPS_ABSENT) { ui_set_text(title, T(S_GPS_NONE)); ui_set_text(sub, ""); return; }
    ui_set_text(title, T(S_GPS_SEARCH));
    if (g.sentences) snprintf(b, sizeof(b), T(S_GPS_IN_VIEW), g.sats_view, g.sats_heard);
    else snprintf(b, sizeof(b), "%s", T(S_GPS_STARTING));
    ui_set_text(sub, b);
}

static void length_str(char *b, int n)
{
    int c = trail_count();
    char d[24];
    fmt_distance(c > 1 ? track_length_m(trail_points(), 0, c - 1) : 0, d, sizeof(d));
    snprintf(b, n, T(S_TR_POINTS), c, d);
}

/* ---------------- recording ---------------- */

static lv_obj_t *r_top, *r_title, *r_big, *r_sub, *r_btn, *r_btn_i, *r_btn_l, *r_line, *r_dot;
static lv_point_precise_t r_pts[VIEW_PTS];
static int r_shown = -1;       // points drawn

static void r_draw(void)
{
    int n = trail_count();
    if (n == r_shown) return;
    r_shown = n;
    const geo_pt_t *p = trail_points();
    if (n < 2) { lv_obj_add_flag(r_line, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(r_dot, LV_OBJ_FLAG_HIDDEN); return; }
    // the whole trail, north up, fitted in the upper part of the screen
    double lat0 = p[0].lat, lon0 = p[0].lon, e0 = 1e9, e1 = -1e9, n0 = 1e9, n1 = -1e9;
    for (int i = 0; i < n; i++) {
        double e, no;
        to_m(lat0, lon0, p[i].lat, p[i].lon, &e, &no);
        if (e < e0) e0 = e;
        if (e > e1) e1 = e;
        if (no < n0) n0 = no;
        if (no > n1) n1 = no;
    }
    double span = fmax(fmax(e1 - e0, n1 - n0), 60);
    double scale = 230 / span;
    double ce = (e0 + e1) / 2, cn = (n0 + n1) / 2;
    int k = track_line(r_pts, p, n, lat0 + cn / 110574.0, lon0 + ce / (cos(lat0 * M_PI / 180) * 111320.0), 0, scale,
                       SCR_C, SCR_C - 20);
    lv_line_set_points(r_line, r_pts, k);
    lv_obj_remove_flag(r_line, LV_OBJ_FLAG_HIDDEN);
    place_dot(r_dot, r_pts[k - 1].x, r_pts[k - 1].y);
}

static void r_update(void)
{
    top_line(r_top);
    bool rec = trail_recording();
    int n = trail_count();
    char b[96];
    gps_info_t g;
    float h;
    gps_get(&g, &h);
    if (rec && !g.fix && n == 0) {
        searching_text(r_big, r_sub);
        lv_obj_set_style_text_font(r_big, &font_m, 0);
    } else {
        lv_obj_set_style_text_font(r_big, &font_l, 0);
        fmt_distance(n > 1 ? track_length_m(trail_points(), 0, n - 1) : 0, b, sizeof(b));
        ui_set_text(r_big, b);
        if (rec) {
            uint32_t s = trail_started_s();
            snprintf(b, sizeof(b), T(S_TR_REC_SUB), n, (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
            ui_set_text(r_sub, n ? b : T(S_TR_EMPTY));
        } else if (n) {
            length_str(b, sizeof(b));
            ui_set_text(r_sub, b);
        } else {
            ui_set_text(r_sub, T(S_TR_EMPTY));
        }
    }
    ui_set_text(r_title, T(rec ? S_TR_REC_TITLE : S_TR_SAVED));
    // the button: stop while recording, then go back along the trail
    lv_obj_update_flag(r_btn, LV_OBJ_FLAG_HIDDEN, !rec && n == 0);
    lv_obj_set_style_bg_color(r_btn, rec ? lv_color_hex(0x3A1612) : ui_accent_dark(), 0);
    lv_obj_set_style_border_color(r_btn, rec ? C_WARN : ui_accent(), 0);
    ui_set_text(r_btn_i, rec ? IC_PAUSE : IC_HISTORY);
    lv_obj_set_style_text_color(r_btn_i, rec ? C_WARN : ui_accent(), 0);
    ui_set_text(r_btn_l, T(rec ? S_TR_STOP : S_TR_BACK));
    r_draw();
}

static void r_enter(lv_obj_t *root, void *arg)
{
    r_shown = -1;
    r_line = line_obj(root, ui_accent_dark(), 4);
    r_dot = dot_obj(root, 14, ui_accent());
    r_top = top_label(root);
    r_title = ui_label(root, &font_s, ui_accent(), "");
    lv_obj_align(r_title, LV_ALIGN_CENTER, 0, -128);
    r_big = ui_label(root, &font_l, C_TEXT, "");
    lv_obj_align(r_big, LV_ALIGN_CENTER, 0, -40);
    r_sub = ui_label(root, &font_s, C_DIM, "");
    lv_obj_set_width(r_sub, 330);
    lv_label_set_long_mode(r_sub, LV_LABEL_LONG_WRAP);
    lv_obj_align(r_sub, LV_ALIGN_CENTER, 0, 14);
    r_btn = ui_circle(root, 150, ui_accent_dark());
    lv_obj_set_style_border_width(r_btn, 2, 0);
    lv_obj_align(r_btn, LV_ALIGN_CENTER, 0, 120);
    r_btn_i = ui_label(r_btn, &font_m, ui_accent(), "");
    lv_obj_align(r_btn_i, LV_ALIGN_CENTER, 0, -22);
    r_btn_l = ui_label(r_btn, &font_xs, C_TEXT, "");
    lv_obj_set_width(r_btn_l, 120);
    lv_label_set_long_mode(r_btn_l, LV_LABEL_LONG_WRAP);
    lv_obj_align(r_btn_l, LV_ALIGN_CENTER, 0, 24);
    r_update();
}

static bool r_event(ev_t e, int x, int y)
{
    if (e != EV_TAP) return false;
    if (y < SCR_C + 40) return true;   // the button is at the bottom
    if (trail_recording()) {
        trail_stop();
        r_update();
    } else if (trail_count()) {
        ui_push(&scr_trail_guide, (void *)(intptr_t)-1);
    }
    return true;
}

const screen_t scr_trail_rec = {"trail-rec", r_enter, NULL, r_event, r_update, SCR_NO_STATUS};

/* ---------------- guide: back along the trail, or to a place ---------------- */

static int g_mode;              // -1: back along the trail, else the place
static int g_target;            // the trail point to walk to (-1: back at the start)
static bool g_started, g_arrived, g_told;
static lv_obj_t *g_line, *g_me, *g_tdot, *g_rim, *g_north, *g_hint, *g_big, *g_sub, *g_icon;
// a place is shown as a compass: the rose turning with the walker, a needle to the place
static lv_obj_t *g_card[4], *g_tick[8], *g_needle;
static lv_point_precise_t g_needle_pts[5];
static int g_layout = -1;       // 0: searching / arrived, 1: the trail, 2: the compass
static lv_point_precise_t g_pts[VIEW_PTS];
static double g_drawn_lat, g_drawn_lon;
static float g_drawn_rot = 999;

static void at_angle(lv_obj_t *o, float r, float deg)
{
    float a = deg * (float)M_PI / 180;
    lv_obj_align(o, LV_ALIGN_CENTER, (int)lroundf(r * sinf(a)), (int)lroundf(-r * cosf(a)));
}

// the labels move with what is shown: the compass keeps its middle free for the needle
static void g_set_layout(int l)
{
    if (l == g_layout) return;
    g_layout = l;
    bool rose = l == 2;
    for (int i = 0; i < 4; i++) lv_obj_update_flag(g_card[i], LV_OBJ_FLAG_HIDDEN, !rose);
    for (int i = 0; i < 8; i++) lv_obj_update_flag(g_tick[i], LV_OBJ_FLAG_HIDDEN, !rose);
    lv_obj_update_flag(g_needle, LV_OBJ_FLAG_HIDDEN, !rose);
    if (l == 0) {   // the icon, a title and a few lines under it
        lv_obj_align(g_big, LV_ALIGN_CENTER, 0, 30);
        lv_obj_align(g_sub, LV_ALIGN_TOP_MID, 0, SCR_C + 62);
        lv_obj_set_width(g_sub, 320);
        lv_label_set_long_mode(g_sub, LV_LABEL_LONG_WRAP);
    } else if (rose) {
        lv_obj_align(g_sub, LV_ALIGN_CENTER, 0, -54);
        lv_obj_align(g_big, LV_ALIGN_CENTER, 0, 4);
        lv_obj_align(g_hint, LV_ALIGN_CENTER, 0, 62);
        lv_obj_set_width(g_sub, 200);
        lv_label_set_long_mode(g_sub, LV_LABEL_LONG_DOT);
        lv_obj_set_width(g_hint, 240);
    } else {
        lv_obj_align(g_sub, LV_ALIGN_CENTER, 0, 154);
        lv_obj_align(g_big, LV_ALIGN_CENTER, 0, 104);
        lv_obj_align(g_hint, LV_ALIGN_CENTER, 0, -118);
        lv_obj_set_width(g_sub, 300);
        lv_label_set_long_mode(g_sub, LV_LABEL_LONG_DOT);
        lv_obj_set_width(g_hint, 260);
    }
}

// the compass of a place: rot = the direction at the top, bearing = where the place is
static void g_compass(float rot, float bearing, bool good)
{
    for (int i = 0; i < 4; i++) at_angle(g_card[i], ROSE_R, i * 90 - rot);
    for (int i = 0; i < 8; i++) at_angle(g_tick[i], ROSE_R, (i / 2) * 90 + (i % 2 ? 60 : 30) - rot);
    float a = (bearing - rot) * (float)M_PI / 180, sx = sinf(a), cx = -cosf(a);
    float px = cosf(a), py = sinf(a);   // across the needle
    float tx = SCR_C + NEEDLE_R1 * sx, ty = SCR_C + NEEDLE_R1 * cx;
    float bx = SCR_C + (NEEDLE_R1 - 26) * sx, by = SCR_C + (NEEDLE_R1 - 26) * cx;
    g_needle_pts[0] = (lv_point_precise_t){SCR_C + NEEDLE_R0 * sx, SCR_C + NEEDLE_R0 * cx};
    g_needle_pts[1] = (lv_point_precise_t){tx, ty};
    g_needle_pts[2] = (lv_point_precise_t){bx + 20 * px, by + 20 * py};
    g_needle_pts[3] = (lv_point_precise_t){tx, ty};
    g_needle_pts[4] = (lv_point_precise_t){bx - 20 * px, by - 20 * py};
    lv_line_set_points(g_needle, g_needle_pts, 5);
    lv_obj_set_style_line_color(g_needle, good ? ui_accent() : C_DIM, 0);
}

static void g_update(void)
{
    gps_info_t g;
    float heading;
    gps_get(&g, &heading);
    bool place = g_mode >= 0;
    const place_t *pl = place ? place_get(g_mode) : NULL;
    if (place && !pl) { ui_pop(); return; }
    int n = trail_count();
    const geo_pt_t *p = trail_points();
    if (!place && n == 0) { ui_pop(); return; }   // the trail was deleted meanwhile
    if (!g.fix) {
        g_set_layout(0);
        lv_obj_add_flag(g_line, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_tdot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_rim, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_north, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_me, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
        ui_set_text(g_icon, IC_SATELLITE);
        lv_obj_set_style_text_font(g_big, &font_m, 0);
        searching_text(g_big, g_sub);
        return;
    }
    // where to: the next trail point back, or the place
    double tlat, tlon, left;
    if (place) {
        tlat = pl->p.lat;
        tlon = pl->p.lon;
        left = geo_distance_m(g.lat, g.lon, tlat, tlon);
        if (left < ARRIVE_M) g_arrived = true;
    } else {
        if (!g_started) { g_target = geo_nearest(p, n, g.lat, g.lon); g_started = true; }
        if (g_target >= 0) g_target = backtrack_next(p, n, g_target, g.lat, g.lon, TRAIL_REACH_M);
        if (g_target < 0) { g_arrived = true; g_target = 0; }
        tlat = p[g_target].lat;
        tlon = p[g_target].lon;
        left = geo_distance_m(g.lat, g.lon, tlat, tlon) + track_length_m(p, 0, g_target);
    }
    if (g_arrived) {
        g_set_layout(0);
        if (!g_told) { g_told = true; ui_toast(T(S_TR_ARRIVED)); }
        lv_obj_add_flag(g_line, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_tdot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_rim, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_north, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_me, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
        ui_set_text(g_icon, IC_CHECK);
        lv_obj_set_style_text_font(g_big, &font_m, 0);
        ui_set_text(g_big, T(S_TR_ARRIVED));
        ui_set_text(g_sub, place ? pl->name : T(S_TR_START));
        return;
    }
    lv_obj_add_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
    // direction up once known, north up until then
    heading_quality_t q = gps_heading_quality();
    bool up = heading >= 0 && q != HEADING_UNKNOWN;
    float rot = up ? heading : 0;
    char b[48];
    if (place) {
        g_set_layout(2);
        g_compass(rot, (float)geo_bearing_deg(g.lat, g.lon, tlat, tlon), q == HEADING_GOOD);
        lv_obj_update_flag(g_hint, LV_OBJ_FLAG_HIDDEN, q == HEADING_GOOD);
        if (q != HEADING_GOOD) ui_set_text(g_hint, T(q == HEADING_UNKNOWN ? S_MAP_WALK : S_MAP_RECAL));
        lv_obj_set_style_text_font(g_big, &font_l, 0);
        fmt_distance(left, b, sizeof(b));
        ui_set_text(g_big, b);
        ui_set_text(g_sub, pl->name);
        return;
    }
    g_set_layout(1);
    lv_obj_remove_flag(g_me, LV_OBJ_FLAG_HIDDEN);
    double d = geo_distance_m(g.lat, g.lon, tlat, tlon);
    // the dot on the rim: where to walk
    float rel = wrap180((float)geo_bearing_deg(g.lat, g.lon, tlat, tlon) - rot) * (float)M_PI / 180;
    lv_obj_set_style_bg_color(g_rim, q == HEADING_GOOD ? ui_accent() : C_DIM, 0);
    lv_obj_align(g_rim, LV_ALIGN_CENTER, (int)(RIM_R * sinf(rel)), (int)(-RIM_R * cosf(rel)));
    lv_obj_remove_flag(g_rim, LV_OBJ_FLAG_HIDDEN);
    float na = -rot * (float)M_PI / 180;
    lv_obj_align(g_north, LV_ALIGN_CENTER, (int)(RIM_R * sinf(na)), (int)(-RIM_R * cosf(na)));
    lv_obj_remove_flag(g_north, LV_OBJ_FLAG_HIDDEN);
    // the line and the target, scaled so the target sits about halfway to the rim
    double scale = 110 / fmax(d, 30);
    double e, no;
    to_m(g.lat, g.lon, tlat, tlon, &e, &no);
    lv_point_precise_t t = to_px(e, no, rot, scale, SCR_C, SCR_C);
    place_dot(g_tdot, t.x, t.y);
    bool redraw = g_drawn_rot > 900 || fabsf(wrap180(rot - g_drawn_rot)) > 3 ||
                  geo_distance_m(g.lat, g.lon, g_drawn_lat, g_drawn_lon) * scale > 3;
    if (!place && n > 1 && redraw) {
        int k = track_line(g_pts, p, n, g.lat, g.lon, rot, scale, SCR_C, SCR_C);
        lv_line_set_points(g_line, g_pts, k);
        lv_obj_remove_flag(g_line, LV_OBJ_FLAG_HIDDEN);
        g_drawn_lat = g.lat;
        g_drawn_lon = g.lon;
        g_drawn_rot = rot;
    }
    lv_obj_update_flag(g_hint, LV_OBJ_FLAG_HIDDEN, q == HEADING_GOOD);
    if (q != HEADING_GOOD) ui_set_text(g_hint, T(q == HEADING_UNKNOWN ? S_MAP_WALK : S_MAP_RECAL));
    lv_obj_set_style_text_font(g_big, &font_l, 0);
    fmt_distance(left, b, sizeof(b));
    ui_set_text(g_big, b);
    ui_set_text(g_sub, T(S_TR_START));
}

static void g_enter(lv_obj_t *root, void *arg)
{
    g_mode = (int)(intptr_t)arg;
    g_started = g_arrived = g_told = false;
    g_drawn_rot = 999;
    g_layout = -1;
    gps_start();
    g_line = line_obj(root, ui_accent_dark(), 6);
    g_tdot = dot_obj(root, 18, C_TEXT);
    lv_obj_set_style_border_color(g_tdot, ui_accent(), 0);
    lv_obj_set_style_border_width(g_tdot, 4, 0);
    lv_obj_set_style_bg_color(g_tdot, C_BG, 0);
    g_me = dot_obj(root, 22, ui_accent());
    lv_obj_set_style_border_color(g_me, C_TEXT, 0);
    lv_obj_set_style_border_width(g_me, 3, 0);
    lv_obj_center(g_me);
    g_rim = dot_obj(root, 30, ui_accent());
    g_north = ui_label(root, &font_s, C_WARN, "N");
    lv_obj_add_flag(g_north, LV_OBJ_FLAG_HIDDEN);
    g_icon = ui_label(root, &font_icon, ui_accent(), IC_SATELLITE);
    lv_obj_align(g_icon, LV_ALIGN_CENTER, 0, -50);
    g_hint = ui_label(root, &font_xs, ui_accent(), "");
    lv_obj_set_width(g_hint, 260);
    lv_label_set_long_mode(g_hint, LV_LABEL_LONG_WRAP);
    lv_obj_align(g_hint, LV_ALIGN_CENTER, 0, -118);
    lv_obj_add_flag(g_hint, LV_OBJ_FLAG_HIDDEN);
    g_big = ui_label(root, &font_l, C_TEXT, "");
    lv_obj_set_style_bg_color(g_big, C_BG, 0);
    lv_obj_set_style_bg_opa(g_big, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(g_big, 12, 0);
    lv_obj_set_style_radius(g_big, 16, 0);
    lv_obj_align(g_big, LV_ALIGN_CENTER, 0, 104);
    g_sub = ui_label(root, &font_s, C_DIM, "");
    lv_obj_set_width(g_sub, 300);
    lv_label_set_long_mode(g_sub, LV_LABEL_LONG_DOT);
    lv_obj_align(g_sub, LV_ALIGN_CENTER, 0, 154);
    for (int i = 0; i < 8; i++) g_tick[i] = dot_obj(root, 8, C_DIM);
    for (int i = 0; i < 4; i++) {
        g_card[i] = ui_label(root, &font_s, i == 0 ? C_WARN : C_TEXT, T(S_CARD_N + i));
        lv_obj_add_flag(g_card[i], LV_OBJ_FLAG_HIDDEN);
    }
    g_needle = line_obj(root, ui_accent(), 12);
    g_update();
}

static void g_leave(void) { gps_stop(); }

const screen_t scr_trail_guide = {"trail-guide", g_enter, g_leave, NULL, g_update, SCR_NO_STATUS};

/* ---------------- save the place where the pendant is ---------------- */

static enum { SV_WAIT, SV_NAMING, SV_DONE } sv_phase;
static bool sv_held;
static int64_t sv_fix_since;
static double sv_lat, sv_lon;
static kb_arg_t sv_kb;
static char sv_default[PLACE_NAME];
static lv_obj_t *sv_title, *sv_sub;

static void sv_named(const char *text, void *user)
{
    if (text) {
        const char *name = text[0] ? text : sv_default;
        ui_toast(T(place_add(name, sv_lat, sv_lon) ? S_TR_PLACE_SAVED : S_TR_FULL));
    }
    sv_phase = SV_DONE;   // the tick closes the page
}

static void sv_tick(void)
{
    if (sv_phase == SV_DONE) { ui_pop(); return; }
    if (sv_phase != SV_WAIT) return;
    gps_info_t g;
    float h;
    gps_get(&g, &h);
    if (!g.fix) { sv_fix_since = 0; searching_text(sv_title, sv_sub); return; }
    int64_t now = lv_tick_get();
    if (!sv_fix_since) sv_fix_since = now;
    // a moment for the position to settle (or good enough already)
    if (g.hdop > 2.5f && now - sv_fix_since < 8000) {
        ui_set_text(sv_title, T(S_GPS_SEARCH));
        char b[48];
        snprintf(b, sizeof(b), "\xC2\xB1%d m", (int)lroundf(g.hdop * 5));
        ui_set_text(sv_sub, b);
        return;
    }
    sv_lat = g.lat;
    sv_lon = g.lon;
    sv_phase = SV_NAMING;
    snprintf(sv_default, sizeof(sv_default), T(S_TR_PLACE_DEFAULT), places_count() + 1);
    sv_kb = (kb_arg_t){.title = T(S_TR_PLACE_NAME), .initial = "", .maxlen = PLACE_NAME - 1, .done = sv_named};
    keyboard_open(&sv_kb);
}

static void sv_enter(lv_obj_t *root, void *arg)
{
    if (!sv_held) { gps_start(); sv_held = true; }
    lv_obj_t *icon = ui_label(root, &font_icon, ui_accent(), IC_SAVE);
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, -80);
    sv_title = ui_label(root, &font_m, C_TEXT, "");
    lv_obj_align(sv_title, LV_ALIGN_CENTER, 0, 0);
    sv_sub = ui_label(root, &font_s, C_DIM, "");
    lv_obj_set_width(sv_sub, 330);
    lv_label_set_long_mode(sv_sub, LV_LABEL_LONG_WRAP);
    lv_obj_align(sv_sub, LV_ALIGN_CENTER, 0, 60);
    if (sv_phase == SV_WAIT) searching_text(sv_title, sv_sub);
}

static void sv_leave(void)
{
    if (ui_closing() && sv_held) { gps_stop(); sv_held = false; }
}

const screen_t scr_trail_save = {"trail-save", sv_enter, sv_leave, NULL, sv_tick, 0};

/* ---------------- one saved place: rename, delete ---------------- */

static int pl_i;
static kb_arg_t pl_kb;

static void pl_named(const char *text, void *user)
{
    if (text && text[0]) { place_rename(pl_i, text); ui_toast(T(S_TR_PLACE_SAVED)); }
}

static void pl_rename(void)
{
    const place_t *p = place_get(pl_i);
    if (!p) return;
    pl_kb = (kb_arg_t){.title = T(S_TR_PLACE_NAME), .initial = p->name, .maxlen = PLACE_NAME - 1, .done = pl_named};
    keyboard_open(&pl_kb);
}

static void pl_delete(void)
{
    place_delete(pl_i);
    ui_toast(T(S_DELETED));
    ui_pop();
}

static void pl_value(char *b, int n)
{
    const place_t *p = place_get(pl_i);
    snprintf(b, n, "%s", p ? p->name : "");
}

static const menu_item_t pl_items[] = {
    {IC_KEYBOARD, S_TR_RENAME, NULL, pl_value, pl_rename},
    {IC_TRASH, S_ACT_DELETE, NULL, NULL, pl_delete, .confirm = true},
};
static menu_t pl_menu = {S_TR_MANAGE, pl_items, 2, 0};

static void pl_enter(lv_obj_t *r, void *a)
{
    if (pl_i != (int)(intptr_t)a) pl_menu.sel = 0;
    pl_i = (int)(intptr_t)a;
    if (!place_get(pl_i)) { ui_pop(); return; }
    scr_menu.enter(r, &pl_menu);
}
static void pl_leave(void) { scr_menu.leave(); }
static bool pl_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void pl_tick(void) { scr_menu.tick(); }
const screen_t scr_trail_place = {"trail-place", pl_enter, pl_leave, pl_event, pl_tick, 0};

/* ---------------- manage saved places / delete the trail ---------------- */

static menu_item_t del_items[PLACES_MAX + 1];
static menu_t del_menu = {S_TR_MANAGE, del_items, 0, 0};

static void del_value(char *b, int n)
{
    const place_t *p = place_get(del_menu.sel);
    if (p && p->p.t) {
        time_t t = p->p.t;
        struct tm lt;
        localtime_r(&t, &lt);
        snprintf(b, n, "%02d/%02d  %02d:%02d", lt.tm_mday, lt.tm_mon + 1, lt.tm_hour, lt.tm_min);
    } else if (!p) {
        length_str(b, n);
    } else {
        b[0] = 0;
    }
}

static void del_build(void);
static void del_select(void)   // the trail (a place opens its own page)
{
    trail_clear();
    ui_toast(T(S_DELETED));
    del_build();
    if (!del_menu.count) ui_pop();
    else ui_rebuild();
}

static void del_build(void)
{
    int n = 0, np = places_count();
    for (int i = 0; i < np; i++)
        del_items[n++] = (menu_item_t){.icon = IC_PIN, .str = -1, .text = place_get(i)->name, .value = del_value,
                                       .open = &scr_trail_place, .arg = (void *)(intptr_t)i};
    if (trail_count() && !trail_recording())
        del_items[n++] = (menu_item_t){.icon = IC_WALK, .str = S_TR_CLEAR, .value = del_value, .select = del_select,
                                       .confirm = true};
    del_menu.count = n;
    if (del_menu.sel >= n) del_menu.sel = n ? n - 1 : 0;
}

static void del_enter(lv_obj_t *r, void *a)
{
    del_build();
    if (!del_menu.count) { ui_pop(); return; }   // the last place was deleted from its page
    scr_menu.enter(r, &del_menu);
}
static void del_leave(void) { scr_menu.leave(); }
static bool del_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void del_tick(void) { scr_menu.tick(); }
const screen_t scr_trail_del = {"trail-del", del_enter, del_leave, del_event, del_tick, 0};

/* ---------------- the app: a round menu ---------------- */

#define FIRST_PLACE_MAX 4
static menu_item_t items[FIRST_PLACE_MAX + PLACES_MAX + 3];
static menu_t menu = {S_APP_TRAIL, items, 0, 0};
static int first_place;          // index of the first place in the menu
static bool shown_rec, shown_track;

static void v_track(char *b, int n) { length_str(b, n); }

static void v_place(char *b, int n)
{
    const place_t *p = place_get(menu.sel - first_place);
    if (!p) { b[0] = 0; return; }
    gps_info_t g;
    float h;
    gps_get(&g, &h);
    if (g.fix) { fmt_distance(geo_distance_m(g.lat, g.lon, p->p.lat, p->p.lon), b, n); return; }
    if (!p->p.t) { b[0] = 0; return; }
    time_t t = p->p.t;
    struct tm lt;
    localtime_r(&t, &lt);
    snprintf(b, n, "%02d/%02d  %02d:%02d", lt.tm_mday, lt.tm_mon + 1, lt.tm_hour, lt.tm_min);
}

static bool need_sd(void)
{
    if (sd_ok()) return true;
    ui_toast(T(S_TR_NO_SD));
    return false;
}

static void s_record(void)
{
    if (!need_sd()) return;
    if (!trail_start(true)) { ui_toast(T(S_ERR_MEMORY)); return; }
    ui_push(&scr_trail_rec, NULL);
}

static void s_continue(void)
{
    if (!need_sd()) return;
    if (!trail_start(false)) { ui_toast(T(S_ERR_MEMORY)); return; }
    ui_push(&scr_trail_rec, NULL);
}

static void s_save(void)
{
    if (!need_sd()) return;
    if (places_count() >= PLACES_MAX) { ui_toast(T(S_TR_FULL)); return; }
    sv_phase = SV_WAIT;
    sv_fix_since = 0;
    ui_push(&scr_trail_save, NULL);
}

static void s_place(void) { ui_push(&scr_trail_guide, (void *)(intptr_t)(menu.sel - first_place)); }

static void build(void)
{
    int n = 0;
    bool rec = trail_recording(), track = trail_count() > 0;
    shown_rec = rec;
    shown_track = track;
    if (rec) {
        items[n++] = (menu_item_t){.icon = IC_WALK, .str = S_TR_RECORDING, .value = v_track, .open = &scr_trail_rec};
    } else if (track) {
        items[n++] = (menu_item_t){.icon = IC_HISTORY, .str = S_TR_BACK_SHORT, .value = v_track, .open = &scr_trail_guide,
                                   .arg = (void *)(intptr_t)-1};
        items[n++] = (menu_item_t){.icon = IC_WALK, .str = S_TR_CONTINUE, .select = s_continue};
        items[n++] = (menu_item_t){.icon = IC_PLUS, .str = S_TR_NEW, .select = s_record, .confirm = true};
    } else {
        items[n++] = (menu_item_t){.icon = IC_WALK, .str = S_TR_RECORD, .select = s_record};
    }
    items[n++] = (menu_item_t){.icon = IC_SAVE, .str = S_TR_SAVE, .select = s_save};
    first_place = n;
    for (int i = 0; i < places_count(); i++)
        items[n++] = (menu_item_t){.icon = IC_PIN, .str = -1, .text = place_get(i)->name, .value = v_place, .select = s_place};
    if (places_count() || (track && !rec)) items[n++] = (menu_item_t){.icon = IC_TRASH, .str = S_TR_MANAGE, .open = &scr_trail_del};
    items[n++] = (menu_item_t){.icon = IC_SATELLITE, .str = S_TR_DETAILS, .open = &scr_gps_info};
    menu.count = n;
    if (menu.sel >= n) menu.sel = 0;
}

static void m_enter(lv_obj_t *root, void *arg) { build(); scr_menu.enter(root, &menu); }
static void m_leave(void) { scr_menu.leave(); }
static bool m_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void m_tick(void)
{
    // recording started / stopped elsewhere, or the first point arrived
    if (shown_rec != trail_recording() || shown_track != (trail_count() > 0)) { ui_rebuild(); return; }
    scr_menu.tick();
}

const screen_t scr_trail = {"trail", m_enter, m_leave, m_event, m_tick, 0};

/* ---------------- details ---------------- */

static gps_info_t gi;
static float gh;
static void refresh(void) { gps_get(&gi, &gh); }
static void v_lat(char *b, int n) { refresh(); if (gi.fix) snprintf(b, n, "%.6f", gi.lat); else snprintf(b, n, "-"); }
static void v_lon(char *b, int n) { refresh(); if (gi.fix) snprintf(b, n, "%.6f", gi.lon); else snprintf(b, n, "-"); }
static void v_alt(char *b, int n) { refresh(); if (gi.fix) snprintf(b, n, "%d m", (int)lroundf(gi.alt_m)); else snprintf(b, n, "-"); }
static void v_speed(char *b, int n) { refresh(); snprintf(b, n, "%.1f km/h", gi.speed_kmh); }
static void v_head(char *b, int n)
{
    refresh();
    if (gh < 0) { snprintf(b, n, "%s", T(S_MAP_WALK_SHORT)); return; }
    snprintf(b, n, "%d\xC2\xB0  \xC2\xB7  %s", (int)lroundf(gh) % 360, T(gps_heading_quality() == HEADING_GOOD ? S_MAP_CALIBRATED : S_MAP_STALE));
}
// used / heard / in view, and the strongest signal
static void v_sats(char *b, int n)
{
    refresh();
    snprintf(b, n, "%d / %d / %d  \xC2\xB7  %d dB-Hz", gi.sats_used, gi.sats_heard, gi.sats_view, gi.snr_max);
}
static void v_acc(char *b, int n)
{
    refresh();
    if (gi.fix) snprintf(b, n, "\xC2\xB1%d m  \xC2\xB7  HDOP %.1f", (int)lroundf(gi.hdop * 5), gi.hdop);
    else snprintf(b, n, "-");
}
static void v_utc(char *b, int n)
{
    refresh();
    if (gi.time_ok) snprintf(b, n, "%02d:%02d:%02d", gi.hh, gi.mm, gi.ss);
    else snprintf(b, n, "-");
}
static void v_msgs(char *b, int n) { refresh(); snprintf(b, n, "%u  (%u %s)", (unsigned)gi.sentences, (unsigned)gi.bad, T(S_GPS_BAD)); }
static void v_rmc(char *b, int n) { char r[48], g[48]; gps_raw(r, g, sizeof(r)); snprintf(b, n, "%s", r[0] ? r : "-"); }
static void v_gsv(char *b, int n) { char r[48], g[48]; gps_raw(r, g, sizeof(r)); snprintf(b, n, "%s", g[0] ? g : "-"); }
static void v_link(char *b, int n)
{
    uint32_t r, e, err;
    int last, code;
    gps_stats(&r, &e, &err, &last, &code);
    const char *st = gps_state() == GPS_ABSENT ? "absent" : gps_state() == GPS_RUNNING ? "on" : "...";
    // the failing step and how: t = timeout (the module held the bus), n = refused (NACK)
    const char *how = !err ? "" : code == 0x107 ? "t" : code == -1 || code == 0x103 || code == 0x108 ? "n" : "?";
    snprintf(b, n, "%s  %u/%u/%u  #%d%s  %uB", st, (unsigned)r, (unsigned)e, (unsigned)err, last, how, (unsigned)board_gps_last_len());
}

static const menu_item_t info_items[] = {
    {IC_PIN, S_GPS_LAT, NULL, v_lat},
    {IC_PIN, S_GPS_LON, NULL, v_lon},
    {IC_WALK, S_GPS_SPEED, NULL, v_speed},
    {IC_ROTATE, S_GPS_HEADING, NULL, v_head},
    {IC_SATELLITE, S_GPS_SATS, NULL, v_sats},
    {IC_EYE, S_GPS_ACC, NULL, v_acc},
    {IC_SUN, S_GPS_ALT, NULL, v_alt},
    {IC_CLOCK, S_GPS_UTC, NULL, v_utc},
    {IC_CHIP, S_GPS_MSGS, NULL, v_msgs},
    {IC_CHIP, S_GPS_LINK, NULL, v_link},
    {IC_CHIP, -1, "RMC", v_rmc},
    {IC_CHIP, -1, "GSV", v_gsv},
    {IC_QR, S_GPS_QR, NULL, NULL, NULL, NULL, &scr_gps_qr},
};
static menu_t info_menu = {S_TR_DETAILS, info_items, 13, 0};
static bool d_held;   // the GPS on while the details (and their QR page) are open
static void d_enter(lv_obj_t *r, void *a)
{
    if (!d_held) { gps_start(); d_held = true; }
    scr_menu.enter(r, &info_menu);
}
static void d_leave(void)
{
    scr_menu.leave();
    if (ui_closing() && d_held) { gps_stop(); d_held = false; }
}
static bool d_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void d_tick(void) { scr_menu.tick(); }
const screen_t scr_gps_info = {"gps-info", d_enter, d_leave, d_event, d_tick, 0};

/* ---------------- diagnostics as a QR code (to copy into a message) ---------------- */

static void q_enter(lv_obj_t *root, void *arg)
{
    static char t[600];
    gps_info_t g;
    float h;
    gps_get(&g, &h);
    uint32_t r, e, err;
    int last, code, cerr;
    gps_stats(&r, &e, &err, &last, &code);
    char rmc[48], gsv[48], ack[48];
    gps_raw(rmc, gsv, sizeof(rmc));
    gps_cmd_state(ack, sizeof(ack), &cerr);
    uint32_t resets, wakes = gps_wakes(&resets);
    snprintf(t, sizeof(t),
             "AmuletOS %s GPS\nstate %d reads %u empty %u err %u last #%d code 0x%x len %u\n"
             "fix %d sats %d/%d/%d snr %d hdop %.1f msgs %u bad %u\nheading %.0f q %d\ncmd %d %s wake %u reset %u\n%s\n%s",
             ota_current(), (int)gps_state(), (unsigned)r, (unsigned)e, (unsigned)err, last, (unsigned)code,
             (unsigned)board_gps_last_len(), g.fix, g.sats_used, g.sats_heard, g.sats_view, g.snr_max, g.hdop,
             (unsigned)g.sentences, (unsigned)g.bad, h, (int)gps_heading_quality(), cerr, ack, (unsigned)wakes,
             (unsigned)resets, rmc, gsv);
    lv_obj_t *box = lv_obj_create(root);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 300, 300);
    lv_obj_set_style_bg_color(box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_center(box);
    lv_obj_t *qr = lv_qrcode_create(box);
    lv_qrcode_set_size(qr, 270);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_obj_center(qr);
    lv_qrcode_update(qr, t, strlen(t));
}

static bool q_event(ev_t e, int x, int y)
{
    if (e == EV_TAP) { ui_pop(); return true; }
    return false;
}

const screen_t scr_gps_qr = {"gps-qr", q_enter, NULL, q_event, NULL, SCR_NO_STATUS};
