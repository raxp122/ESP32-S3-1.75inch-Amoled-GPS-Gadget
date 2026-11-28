// map.c - GPS position on offline maps (-G board).
//
// Map tiles live on the microSD as /amulet/maps/<z>/<x>/<y>.jpg (256 px, Web Mercator, made by
// tools/maps/make_map.py from OpenStreetMap data, dark neon style). The map is north up; the
// position is a dot in the middle, with an arrow once the direction is known (GPS course while
// walking, gyroscope in between: gps.c). Without tiles for the area a dim grid is drawn.
//
// Bezel: zoom. Tap: details (coordinates, speed, satellites...). BOOT leaves (the GPS goes back
// to sleep).
#include "ui.h"
#include "core.h"
#include "gps.h"
#include "media.h"
#include "power.h"
#include "sd.h"
#include "settings.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MAPS_DIR
#define MAPS_DIR  SD_MOUNT "/amulet/maps"   // the simulator points it elsewhere
#endif
#define TILE      256
#define REDRAW_PX 40        // the view is drawn again when the position moves this far from its centre
#define C_GRID    lv_color_hex(0x1A1A24)
#define ARROW_BOX 64

static uint16_t *view, *tile;               // never freed: the image points at view
static lv_image_dsc_t view_dsc;
static lv_obj_t *img, *dot, *arrow, *top_l, *bottom_l, *msg_icon, *msg_title, *msg_text, *credit_l;
static lv_point_precise_t arrow_pts[4];
static int zoom = 15, zmin = 12, zmax = 16;
static double view_x = -1e9, view_y = -1e9;  // global pixels of the drawn view's centre
static int view_z = -1;
static bool any_tile;
static uint32_t zoom_until;

static void read_info(void)
{
    FILE *f = fopen(MAPS_DIR "/info.txt", "r");
    if (!f) return;
    char line[96];
    while (fgets(line, sizeof(line), f)) {
        int v;
        if (sscanf(line, "minzoom=%d", &v) == 1 && v >= 1 && v <= 19) zmin = v;
        if (sscanf(line, "maxzoom=%d", &v) == 1 && v >= 1 && v <= 19) zmax = v;
    }
    fclose(f);
    if (zmax < zmin) zmax = zmin;
    if (zoom < zmin) zoom = zmin;
    if (zoom > zmax) zoom = zmax;
}

static void fill(uint16_t c) { for (int i = 0; i < SCR_W * SCR_H; i++) view[i] = c; }

static bool draw_tile(int z, int tx, int ty, int ox, int oy)
{
    int n = 1 << z;
    if (ty < 0 || ty >= n) return false;
    tx = ((tx % n) + n) % n;
    char p[80];
    snprintf(p, sizeof(p), MAPS_DIR "/%d/%d/%d.jpg", z, tx, ty);
    int len = 0;
    uint8_t *j = media_read_file(p, &len, 256 * 1024);
    bool ok = j && media_decode(j, len, tile, TILE, TILE);
    free(j);
    if (!ok) return false;
    for (int y = 0; y < TILE; y++) {   // copy the visible part
        int sy = oy + y;
        if (sy < 0 || sy >= SCR_H) continue;
        int x0 = ox < 0 ? -ox : 0, x1 = ox + TILE > SCR_W ? SCR_W - ox : TILE;
        if (x1 > x0) memcpy(view + sy * SCR_W + ox + x0, tile + y * TILE + x0, (size_t)(x1 - x0) * 2);
    }
    return true;
}

// the view centred on (cx, cy) global pixels at zoom z
static void render(double cx, double cy, int z)
{
    power_boost_begin();
    fill(0);
    int left = (int)floor(cx) - SCR_W / 2, top = (int)floor(cy) - SCR_H / 2;
    any_tile = false;
    for (int ty = (int)floor(top / (double)TILE); ty * TILE < top + SCR_H; ty++)
        for (int tx = (int)floor(left / (double)TILE); tx * TILE < left + SCR_W; tx++)
            any_tile |= draw_tile(z, tx, ty, tx * TILE - left, ty * TILE - top);
    if (!any_tile) {   // no map here: a dim grid, so moving still shows
        uint16_t g = (uint16_t)(0x1A >> 3 << 11 | 0x1A >> 2 << 5 | 0x24 >> 3);
        int step = 64;
        for (int y = 0; y < SCR_H; y++) {
            bool row = ((y + top) % step + step) % step == 0;
            for (int x = 0; x < SCR_W; x++)
                if (row || ((x + left) % step + step) % step == 0) view[y * SCR_W + x] = g;
        }
    }
    power_boost_end();
    view_x = cx; view_y = cy; view_z = z;
    lv_obj_invalidate(img);
}

static void place_marker(double gx, double gy, float heading)
{
    int x = (int)lround(gx - view_x) + SCR_C, y = (int)lround(gy - view_y) + SCR_C;
    lv_obj_set_pos(dot, x - 9, y - 9);
    if (heading < 0) { lv_obj_add_flag(arrow, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(arrow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(arrow, x - ARROW_BOX / 2, y - ARROW_BOX / 2);
    // a chevron pointing the way, drawn by its corner points (no LVGL transforms)
    static const float shape[4][2] = {{0, -30}, {17, -8}, {0, -15}, {-17, -8}};
    float a = heading * (float)M_PI / 180, c = cosf(a), s = sinf(a);
    for (int i = 0; i < 4; i++)
        arrow_pts[i] = (lv_point_precise_t){ARROW_BOX / 2 + shape[i][0] * c - shape[i][1] * s,
                                            ARROW_BOX / 2 + shape[i][0] * s + shape[i][1] * c};
    static lv_point_precise_t closed[5];
    for (int i = 0; i < 4; i++) closed[i] = arrow_pts[i];
    closed[4] = arrow_pts[0];
    lv_line_set_points(arrow, closed, 5);
}

static void set_mode(bool map)
{
    lv_obj_update_flag(img, LV_OBJ_FLAG_HIDDEN, !map);
    lv_obj_update_flag(dot, LV_OBJ_FLAG_HIDDEN, !map);
    if (!map) lv_obj_add_flag(arrow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_flag(msg_icon, LV_OBJ_FLAG_HIDDEN, map);
    lv_obj_update_flag(msg_title, LV_OBJ_FLAG_HIDDEN, map);
    lv_obj_update_flag(msg_text, LV_OBJ_FLAG_HIDDEN, map);
}

static void update(void)
{
    gps_info_t g;
    float heading;
    gps_get(&g, &heading);
    char b[96];
    gps_state_t st = gps_state();
    if (st == GPS_ABSENT || st != GPS_RUNNING || !g.fix) {
        set_mode(false);
        lv_obj_add_flag(credit_l, LV_OBJ_FLAG_HIDDEN);
        if (st == GPS_ABSENT) {
            ui_set_text(msg_title, T(S_GPS_NONE));
            ui_set_text(msg_text, "");
        } else {
            ui_set_text(msg_title, T(S_GPS_SEARCH));
            snprintf(b, sizeof(b), T(S_GPS_IN_VIEW), g.sats_view);
            if (!g.sentences) snprintf(b, sizeof(b), "%s", T(S_GPS_STARTING));
            ui_set_text(msg_text, b);
        }
        ui_set_text(top_l, "");
        ui_set_text(bottom_l, "");
        return;
    }
    set_mode(true);
    double gx, gy;
    map_project(g.lat, g.lon, zoom, &gx, &gy);
    if (view_z != zoom || fabs(gx - view_x) > REDRAW_PX || fabs(gy - view_y) > REDRAW_PX) render(gx, gy, zoom);
    place_marker(gx, gy, heading);
    lv_obj_update_flag(credit_l, LV_OBJ_FLAG_HIDDEN, !any_tile);
    snprintf(b, sizeof(b), IC_SATELLITE " %d", g.sats_used);
    ui_set_text(top_l, b);
    if (lv_tick_get() < zoom_until) snprintf(b, sizeof(b), T(S_MAP_ZOOM), zoom);
    else if (!any_tile) snprintf(b, sizeof(b), "%s", T(S_MAP_NO_TILES));
    else snprintf(b, sizeof(b), "%.1f km/h  \xC2\xB7  \xC2\xB1%d m", g.speed_kmh, (int)lroundf(g.hdop * 5));
    ui_set_text(bottom_l, b);
}

static lv_obj_t *pill(lv_obj_t *root, const lv_font_t *f, int y)
{
    lv_obj_t *l = ui_label(root, f, C_TEXT, "");
    lv_obj_set_style_bg_color(l, C_BG, 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_70, 0);   // background opacity only: no extra layer
    lv_obj_set_style_pad_hor(l, 10, 0);
    lv_obj_set_style_pad_ver(l, 3, 0);
    lv_obj_set_style_radius(l, 12, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static void enter(lv_obj_t *root, void *arg)
{
    if (!view) { view = media_frame_alloc(SCR_W, SCR_H); }
    if (!tile) tile = media_frame_alloc(TILE, TILE);
    if (!view || !tile) { ui_toast(T(S_ERR_MEMORY)); return; }
    view_dsc = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = SCR_W, .h = SCR_H, .stride = SCR_W * 2},
        .data_size = SCR_W * SCR_H * 2,
        .data = (const uint8_t *)view,
    };
    read_info();
    view_z = -1;
    img = lv_image_create(root);
    lv_image_set_src(img, &view_dsc);
    lv_obj_set_pos(img, 0, 0);
    arrow = lv_line_create(root);
    lv_obj_set_size(arrow, ARROW_BOX, ARROW_BOX);
    lv_obj_set_style_line_width(arrow, 4, 0);
    lv_obj_set_style_line_color(arrow, ui_accent(), 0);
    lv_obj_set_style_line_rounded(arrow, true, 0);
    dot = ui_circle(root, 18, ui_accent());
    lv_obj_set_style_border_color(dot, C_TEXT, 0);
    lv_obj_set_style_border_width(dot, 3, 0);
    top_l = pill(root, &font_s, -180);
    bottom_l = pill(root, &font_xs, 176);
    credit_l = ui_label(root, &font_xs, C_DIM, "\xC2\xA9 OpenStreetMap");
    lv_obj_align(credit_l, LV_ALIGN_CENTER, 0, 204);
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
    if (ui_closing()) gps_stop();   // the details page on top keeps it running
}

static bool event(ev_t e, int x, int y)
{
    if (e == EV_DIAL_CW || e == EV_DIAL_CCW) {
        int z = zoom + (e == EV_DIAL_CW ? 1 : -1);
        if (z >= zmin && z <= zmax) zoom = z;
        zoom_until = lv_tick_get() + 1500;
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
static void v_head(char *b, int n) { refresh(); if (gh >= 0) snprintf(b, n, "%d\xC2\xB0", (int)lroundf(gh) % 360); else snprintf(b, n, "-"); }
static void v_sats(char *b, int n) { refresh(); snprintf(b, n, "%d / %d", gi.sats_used, gi.sats_view); }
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
};
static menu_t info_menu = {S_APP_MAP, info_items, 9, 0};
MENU_SCREEN(scr_gps_info, "gps-info", &info_menu);
