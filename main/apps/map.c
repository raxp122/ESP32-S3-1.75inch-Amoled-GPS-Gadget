// map.c - GPS position on the vector maps of the microSD (-G board).
//
// The maps (.amv, one per area: Settings › Maps downloads them) are drawn by vmap.c at any zoom
// and turned so the walking direction is at the top (or north, long press switches). The
// position is the dot in the middle; the arrow shows the direction once it is known (GPS
// course while walking, gyroscope in between: gps.c). Its colour and a line at the bottom say
// whether the direction is calibrated or the user should walk a few steps, screen forward.
//
// Bezel: zoom (clockwise in, anticlockwise out). Tap: details. Long press: north up / direction
// up. BOOT leaves (the GPS goes back to sleep). The battery is shown at the top.
#include "ui.h"
#include "board.h"
#include "core.h"
#include "gps.h"
#include "media.h"
#include "power.h"
#include "settings.h"
#include "vmap.h"
#include "ota.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAX_LABELS 8
#define ARROW_BOX  72
#define MOVE_PX    6        // drawn again when the position moves this far on screen
#define TURN_DEG   4        // ... or the map has to turn this much

static uint16_t *view;                      // never freed: the image points at it
static lv_image_dsc_t view_dsc;
static lv_obj_t *img, *dot, *arrow, *north_l, *bat_l, *sats_l, *bottom_l, *calib_l, *credit_l;
static lv_obj_t *msg_icon, *msg_title, *msg_text, *label[MAX_LABELS];
static lv_point_precise_t arrow_pts[5];
static int n_maps;
static bool drawn, have_data;
static double drawn_lat, drawn_lon;
static float drawn_zoom, drawn_rot;
static uint32_t zoom_until;

static float zoom(void)
{
    if (g_set.map_zoom4 < VMAP_ZMIN * 4 || g_set.map_zoom4 > VMAP_ZMAX * 4) g_set.map_zoom4 = 64;
    return g_set.map_zoom4 / 4.0f;
}

static lv_obj_t *pill(lv_obj_t *root, const lv_font_t *f, lv_color_t c, int y)
{
    lv_obj_t *l = ui_label(root, f, c, "");
    lv_obj_set_style_bg_color(l, C_BG, 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_70, 0);   // background only: no extra layer
    lv_obj_set_style_pad_hor(l, 10, 0);
    lv_obj_set_style_pad_ver(l, 3, 0);
    lv_obj_set_style_radius(l, 12, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static void set_arrow(float deg, lv_color_t col)
{
    static const float shape[5][2] = {{0, -32}, {18, -8}, {0, -16}, {-18, -8}, {0, -32}};
    float a = deg * (float)M_PI / 180, c = cosf(a), s = sinf(a);
    for (int i = 0; i < 5; i++)
        arrow_pts[i] = (lv_point_precise_t){ARROW_BOX / 2 + shape[i][0] * c - shape[i][1] * s,
                                            ARROW_BOX / 2 + shape[i][0] * s + shape[i][1] * c};
    lv_line_set_points(arrow, arrow_pts, 5);
    lv_obj_set_style_line_color(arrow, col, 0);
}

static void show_map(bool on)
{
    lv_obj_update_flag(img, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_update_flag(dot, LV_OBJ_FLAG_HIDDEN, !on);
    if (!on) {
        lv_obj_add_flag(arrow, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(north_l, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(credit_l, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(calib_l, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < MAX_LABELS; i++) lv_obj_add_flag(label[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_update_flag(msg_icon, LV_OBJ_FLAG_HIDDEN, on);
    lv_obj_update_flag(msg_title, LV_OBJ_FLAG_HIDDEN, on);
    lv_obj_update_flag(msg_text, LV_OBJ_FLAG_HIDDEN, on);
}

static void draw(double lat, double lon, float rot)
{
    vmap_label_t labels[MAX_LABELS];
    int n = 0;
    power_boost_begin();
    have_data = vmap_render(view, SCR_W, SCR_H, lat, lon, zoom(), rot, labels, MAX_LABELS, &n);
    power_boost_end();
    lv_obj_invalidate(img);
    for (int i = 0; i < MAX_LABELS; i++) {
        lv_obj_update_flag(label[i], LV_OBJ_FLAG_HIDDEN, i >= n);
        if (i >= n) continue;
        ui_set_text(label[i], labels[i].text);
        lv_obj_align(label[i], LV_ALIGN_CENTER, labels[i].x - SCR_C, labels[i].y - SCR_C - 12);
    }
    drawn = true;
    drawn_lat = lat; drawn_lon = lon; drawn_zoom = zoom(); drawn_rot = rot;
}

static void update(void)
{
    gps_info_t g;
    float heading;
    gps_get(&g, &heading);
    char b[128];
    ui_battery_icon(b, sizeof(b));
    ui_set_text(bat_l, b);
    gps_state_t st = gps_state();
    if (st != GPS_RUNNING || !g.fix) {
        show_map(false);
        ui_set_text(sats_l, "");
        ui_set_text(bottom_l, "");
        if (st == GPS_ABSENT) {
            ui_set_text(msg_title, T(S_GPS_NONE));
            ui_set_text(msg_text, "");
        } else {
            ui_set_text(msg_title, T(S_GPS_SEARCH));
            if (g.sentences) snprintf(b, sizeof(b), T(S_GPS_IN_VIEW), g.sats_view);
            else snprintf(b, sizeof(b), "%s", T(S_GPS_STARTING));
            ui_set_text(msg_text, b);
        }
        return;
    }
    show_map(true);
    heading_quality_t q = gps_heading_quality();
    bool up = !g_set.map_north_up && heading >= 0;   // direction up once it is known
    float rot = up ? heading : 0;
    // draw again only when it shows: moved, turned or zoomed
    double mx, my, dx, dy;
    map_project(g.lat, g.lon, 20, &mx, &my);
    map_project(drawn_lat, drawn_lon, 20, &dx, &dy);
    double moved = hypot(mx - dx, my - dy) / pow(2, 20 - zoom());
    if (!drawn || moved > MOVE_PX || fabsf(wrap180(rot - drawn_rot)) > TURN_DEG || drawn_zoom != zoom())
        draw(g.lat, g.lon, rot);
    // the arrow: up in direction-up mode, else turned by the heading
    lv_obj_update_flag(arrow, LV_OBJ_FLAG_HIDDEN, heading < 0);
    if (heading >= 0) set_arrow(up ? wrap180(heading - drawn_rot) : heading, q == HEADING_GOOD ? ui_accent() : C_DIM);
    // north on the rim when the map is turned
    lv_obj_update_flag(north_l, LV_OBJ_FLAG_HIDDEN, !up);
    if (up) {
        float a = (-drawn_rot - 90) * (float)M_PI / 180;
        lv_obj_align(north_l, LV_ALIGN_CENTER, (int)(196 * cosf(a)), (int)(196 * sinf(a)));
    }
    // the direction: calibrated, to be found, or drifting
    lv_obj_update_flag(calib_l, LV_OBJ_FLAG_HIDDEN, q == HEADING_GOOD);
    if (q != HEADING_GOOD) ui_set_text(calib_l, T(q == HEADING_UNKNOWN ? S_MAP_WALK : S_MAP_RECAL));
    lv_obj_update_flag(credit_l, LV_OBJ_FLAG_HIDDEN, !have_data);
    snprintf(b, sizeof(b), IC_SATELLITE " %d", g.sats_used);
    ui_set_text(sats_l, b);
    if (lv_tick_get() < zoom_until) snprintf(b, sizeof(b), T(S_MAP_ZOOM_F), zoom());
    else if (!have_data) snprintf(b, sizeof(b), "%s", T(n_maps ? S_MAP_NO_TILES : S_MAP_NONE));
    else snprintf(b, sizeof(b), "%.1f km/h  \xC2\xB7  \xC2\xB1%d m", g.speed_kmh, (int)lroundf(g.hdop * 5));
    ui_set_text(bottom_l, b);
}

static void enter(lv_obj_t *root, void *arg)
{
    if (!view) view = media_frame_alloc(SCR_W, SCR_H);
    if (!view) { ui_toast(T(S_ERR_MEMORY)); return; }
    view_dsc = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = SCR_W, .h = SCR_H, .stride = SCR_W * 2},
        .data_size = SCR_W * SCR_H * 2,
        .data = (const uint8_t *)view,
    };
    n_maps = vmap_load();
    drawn = false;
    img = lv_image_create(root);
    lv_image_set_src(img, &view_dsc);
    lv_obj_set_pos(img, 0, 0);
    for (int i = 0; i < MAX_LABELS; i++) {
        label[i] = ui_label(root, &font_xs, lv_color_hex(0xB8B8D0), "");
        lv_obj_add_flag(label[i], LV_OBJ_FLAG_HIDDEN);
    }
    arrow = lv_line_create(root);
    lv_obj_set_size(arrow, ARROW_BOX, ARROW_BOX);
    lv_obj_align(arrow, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_line_width(arrow, 5, 0);
    lv_obj_set_style_line_rounded(arrow, true, 0);
    dot = ui_circle(root, 18, ui_accent());
    lv_obj_set_style_border_color(dot, C_TEXT, 0);
    lv_obj_set_style_border_width(dot, 3, 0);
    lv_obj_center(dot);
    north_l = ui_label(root, &font_s, C_WARN, "N");
    bat_l = pill(root, &font_s, C_DIM, -196);   // font_s: it has the battery icons
    sats_l = pill(root, &font_s, C_TEXT, -160);
    calib_l = pill(root, &font_xs, ui_accent(), 128);
    lv_obj_set_width(calib_l, 300);
    lv_label_set_long_mode(calib_l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(calib_l, LV_TEXT_ALIGN_CENTER, 0);
    bottom_l = pill(root, &font_xs, C_TEXT, 172);
    credit_l = ui_label(root, &font_xs, C_FAINT, "\xC2\xA9 OpenStreetMap");
    lv_obj_align(credit_l, LV_ALIGN_CENTER, 0, 200);
    msg_icon = ui_label(root, &font_icon, ui_accent(), IC_SATELLITE);
    lv_obj_align(msg_icon, LV_ALIGN_CENTER, 0, -90);
    msg_title = ui_label(root, &font_m, C_TEXT, "");
    lv_obj_align(msg_title, LV_ALIGN_CENTER, 0, -10);
    msg_text = ui_label(root, &font_s, C_DIM, "");
    lv_obj_set_width(msg_text, 340);
    lv_label_set_long_mode(msg_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(msg_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(msg_text, LV_ALIGN_CENTER, 0, 50);
    gps_start();
    update();
}

static void leave(void)
{
    if (ui_closing()) { gps_stop(); vmap_unload(); }   // the details page on top keeps them
    settings_mark();
}

static bool event(ev_t e, int x, int y)
{
    if (e == EV_DIAL_CW || e == EV_DIAL_CCW) {   // clockwise: closer
        int z = g_set.map_zoom4 + (e == EV_DIAL_CW ? 1 : -1);
        if (z >= VMAP_ZMIN * 4 && z <= VMAP_ZMAX * 4) g_set.map_zoom4 = (uint8_t)z;
        zoom_until = lv_tick_get() + 1500;
        update();
        return true;
    }
    if (e == EV_LONG_PRESS) {
        g_set.map_north_up = !g_set.map_north_up;
        ui_toast(T(g_set.map_north_up ? S_MAP_NORTH_UP : S_MAP_DIR_UP));
        update();
        return true;
    }
    if (e == EV_TAP) { ui_push(&scr_gps_info, NULL); return true; }
    return false;
}

const screen_t scr_map = {"map", enter, leave, event, update, SCR_NO_STATUS};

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
static void v_sats(char *b, int n) { refresh(); snprintf(b, n, "%d / %d  \xC2\xB7  %d dB-Hz", gi.sats_used, gi.sats_view, gi.snr_max); }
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
static menu_t info_menu = {S_APP_MAP, info_items, 13, 0};
MENU_SCREEN(scr_gps_info, "gps-info", &info_menu);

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
    snprintf(t, sizeof(t),
             "AmuletOS %s GPS\nstate %d reads %u empty %u err %u last #%d code 0x%x len %u\n"
             "fix %d sats %d/%d snr %d hdop %.1f msgs %u bad %u\nheading %.0f q %d\ncmd %d %s\n%s\n%s",
             ota_current(), (int)gps_state(), (unsigned)r, (unsigned)e, (unsigned)err, last, (unsigned)code,
             (unsigned)board_gps_last_len(), g.fix, g.sats_used, g.sats_view, g.snr_max, g.hdop, (unsigned)g.sentences,
             (unsigned)g.bad, h, (int)gps_heading_quality(), cerr, ack, rmc, gsv);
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
