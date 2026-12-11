// sim_main.c - renders the real AmuletOS screens on the PC (fake hardware in stubs.c) and
// writes out/<scene>.ppm plus out/layout-report.md (text that leaves the circle).
// Run with tools/sim/run.sh after one `idf.py build` (it needs build/config/sdkconfig.h).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "timers.h"
#include "ota.h"
#include "settings.h"
#include "wifi_mgr.h"

extern int64_t sim_now_us;
extern float sim_volts;
extern bool sim_packs;
extern int sim_gps;
extern int sim_battery, sim_charging, sim_boot_held, sim_pwr_held, sim_media, sim_ota_progress;
extern bool sim_sd;
extern wifi_state_t sim_wifi;
extern ota_state_t sim_ota;
extern ev_handler_t sim_handler;

static uint16_t *fb;
static FILE *report;
static int problems;
static char scene[64];

static uint32_t tick(void) { return (uint32_t)(sim_now_us / 1000); }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    for (int y = a->y1; y <= a->y2; y++)
        memcpy(&fb[y * SCR_W + a->x1], px + (y * SCR_W + a->x1) * 2, (a->x2 - a->x1 + 1) * 2);
    lv_display_flush_ready(d);
}

static void run(int ms)
{
    for (int t = 0; t < ms; t += 5) {
        sim_now_us += 5000;
        lv_timer_handler();
    }
}

static void ev(ev_t e, int x, int y)
{
    sim_handler(e, x, y);
    run(350);
}

// home ring: the order of main/apps/home.c
enum { A_PENDANT, A_GALLERY, A_UPLOAD, A_DICE, A_CLOCK, A_SETTINGS, A_INFO, A_CALENDAR, A_TAROT, A_TRAIL, A_TIMER, A_MORSE, A_COUNT };
static int home_sel;
extern int64_t sim_now_us, sim_touch_down_us, sim_touch_last_us;
static void run(int ms);
// a sign on the Morse key: the finger down for ms, then up and a gap
static void key(int ms, int gap)
{
    sim_touch_down_us = sim_now_us;
    sim_handler(EV_TOUCH_DOWN, SCR_C, SCR_C);
    run(ms);
    sim_touch_last_us = sim_now_us - 6000;
    sim_handler(EV_TOUCH_UP, SCR_C, SCR_C);
    run(gap);
}
static void open_app(int a)
{
    ev(EV_BOOT_LONG, 0, 0);   // home (from pendant mode: back to the menus first)
    ev(EV_BOOT_LONG, 0, 0);
    int to = home_app_pos(a);   // the ring is alphabetical
    while (home_sel != to) { ev(EV_DIAL_CW, 400, 200); home_sel = (home_sel + 1) % A_COUNT; }
    ev(EV_TAP, SCR_C, SCR_C);
}

// labels whose text pokes out of the round screen
static void check_obj(lv_obj_t *o)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(o, &lv_label_class) && lv_obj_get_style_opa(o, 0) > 10) {
        const char *t = lv_label_get_text(o);
        if (t && t[0]) {
            lv_area_t a;
            lv_obj_get_coords(o, &a);
            const lv_font_t *f = lv_obj_get_style_text_font(o, 0);
            lv_point_t sz;
            lv_text_get_size(&sz, t, f, lv_obj_get_style_text_letter_space(o, 0), lv_obj_get_style_text_line_space(o, 0),
                             lv_area_get_width(&a), LV_TEXT_FLAG_NONE);
            int cx = (a.x1 + a.x2) / 2;
            int x1 = cx - sz.x / 2, x2 = cx + sz.x / 2, y1 = a.y1, y2 = a.y1 + sz.y;
            // glyph boxes have some empty space: allow a few pixels
            int px[4] = {x1, x2, x1, x2}, py[4] = {y1 + 4, y1 + 4, y2 - 4, y2 - 4};
            for (int i = 0; i < 4; i++) {
                float d = hypotf(px[i] - SCR_C, py[i] - SCR_C);
                if (d > SCR_C + 1) {
                    fprintf(report, "- **%s**: \"%.40s\" esce dal cerchio di %.0f px\n", scene, t, d - SCR_C);
                    problems++;
                    break;
                }
            }
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) check_obj(lv_obj_get_child(o, i));
}

static void shot(const char *name)
{
    run(400);
    lv_refr_now(NULL);
    snprintf(scene, sizeof(scene), "%s", name);
    check_obj(lv_screen_active());
    check_obj(lv_layer_top());
    char p[128];
    snprintf(p, sizeof(p), "out/%s.ppm", name);
    FILE *f = fopen(p, "wb");
    fprintf(f, "P6\n%d %d\n255\n", SCR_W, SCR_H);
    for (int i = 0; i < SCR_W * SCR_H; i++) {
        uint16_t c = fb[i];
        unsigned char rgb[3] = {(c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("  %s\n", name);
}

// the dice firmware: the dice are the first and only screen; BOOT opens the options
static void dice_firmware(void)
{
    shot("D1_dice_firmware_start");
    if (ui_current() != &scr_dice) printf("FAIL: the dice firmware does not start on the dice\n");
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("D2_dice_firmware_roll");
    ev(EV_BOOT_CLICK, 0, 0);
    if (ui_current() != &scr_menu) printf("FAIL: BOOT did not open the dice options\n");
    for (int i = 0; i < 11; i++) ev(EV_DIAL_CW, 400, 200);   // Settings, the last item
    shot("D3_dice_firmware_options_settings");
    ev(EV_TAP, SCR_C, SCR_C);
    shot("D4_dice_firmware_settings");
    ev(EV_BOOT_LONG, 0, 0);
    if (ui_current() != &scr_dice) printf("FAIL: BOOT held did not go back to the dice\n");
    sim_battery = 15;
    sim_volts = 3.6f;
    run(8000);
    shot("D5_dice_firmware_low_battery");
    sim_battery = 78;
    sim_volts = 3.95f;
}

int main(int argc, char **argv)
{
    g_set.brightness = 70;
    g_set.lang = LANG_IT;
    g_set.wifi_on = 1;
    g_set.ota_auto = 1;
    g_set.disp_brightness = 70;
    g_set.disp_interval_s = 30;
    g_set.disp_int_all_s = 10;
    g_set.disp_int_img_s = 60;
    g_set.disp_int_anim_s = 20;
    g_set.motion_wake = 1;
    g_set.night_from_h = 23;
    g_set.night_to_h = 7;
    g_set.disp_slideshow = 1;
    g_set.sleep_s = 0;
    strcpy(g_set.wifi_ssid, "Casa");
    g_set.dice = (dice_spec_t){1, 20, 0, 0, 0};
    g_set.dice_shake = 1;
    g_set.home_loop = 1;
    g_set.battery_mah = 500;
    g_set.home_shortcut = HOME_SHORTCUT_DEFAULT;
#ifdef AMULET_DICE
    report = fopen("out/layout-report-dice.md", "w");
#else
    report = fopen("out/layout-report.md", "w");
#endif
    fprintf(report, "# Layout report\n\nText outside the round screen (466 px circle):\n\n");

    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(SCR_W, SCR_H);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    fb = calloc(SCR_W * SCR_H, 2);
    lv_display_set_buffers(d, calloc(SCR_W * SCR_H, 2), NULL, SCR_W * SCR_H * 2, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    ui_init();
#ifdef AMULET_DICE
    dice_firmware();
    if (!problems) fprintf(report, "Nothing: every text stays inside the circle.\n");
    fclose(report);
    printf("%d layout problems (out/layout-report-dice.md)\n", problems);
    return 0;
#endif
    home_sel = home_app_pos(A_PENDANT);   // the home starts on the pendant

    shot("01_home");
    sim_handler(EV_DIAL_CW, 400, 200);
    run(90);
    shot("02_home_turning");
    run(400);
    g_set.home_loop = 0;
    for (int i = 0; i < A_COUNT; i++) ev(EV_DIAL_CCW, 400, 200);   // stops at the first app
    home_sel = 0;
    shot("02b_home_stop_mode");
    g_set.home_loop = 1;
    open_app(A_GALLERY);
    shot("03_gallery");
    ev(EV_LONG_PRESS, SCR_C, SCR_C);
    shot("04_gallery_actions");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("05_pendant");
    sim_boot_held = 1400;
    shot("06_pendant_exit_ring");
    sim_boot_held = 0;
    ev(EV_BOOT_LONG, 0, 0);
    open_app(A_UPLOAD);
    shot("07_upload");
    sim_wifi = WIFI_NO_NETWORK;
    open_app(A_UPLOAD);
    shot("08_upload_hotspot");
    sim_wifi = WIFI_CONNECTED;
    open_app(A_CLOCK);
    shot("09_clock");
    sim_battery = 0;   // a fuel gauge that has not learned the battery: "~" percentage
    run(5500);
    open_app(A_CLOCK);   // the face redraws once a second of real time: open it again
    shot("09b_clock_battery_estimated");
    sim_battery = 78;
    run(5500);
    open_app(A_SETTINGS);
    shot("10_settings");
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("11_settings_screen");
    ev(EV_TAP, SCR_C, SCR_C);
    shot("12_settings_brightness_edit");
    ev(EV_TAP, SCR_C, SCR_C);
    for (int i = 0; i < 5; i++) ev(EV_DIAL_CW, 400, 200);   // Shortcut at the bottom (long name)
    shot("12b_settings_long_name_dots");
    run(2500);
    shot("12c_settings_long_name_scrolling");
    for (int i = 0; i < 5; i++) ev(EV_DIAL_CCW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    ev(EV_TAP, SCR_C, SCR_C);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CCW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("13_wifi");
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    run(400);
    shot("14_wifi_networks");
    ev(EV_TAP, SCR_C, SCR_C);
    shot("15_keyboard");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("16_wifi_phone");
    ev(EV_BOOT_LONG, 0, 0);
    ev(EV_PULL_DOWN, SCR_C, 30);
    shot("17_quick_panel");
    ev(EV_SWIPE_UP, SCR_C, 300);
    open_app(A_INFO);
    shot("18_info");
    sim_ota = OTA_AVAILABLE;
    open_app(A_SETTINGS);
    for (int i = 0; i < 5; i++) ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);   // updates
    ev(EV_TAP, SCR_C, SCR_C);   // firmware
    shot("19_ota_available");
    sim_ota = OTA_DOWNLOADING;
    sim_ota_progress = 64;
    shot("20_ota_downloading");
    sim_ota = OTA_IDLE;
    ev(EV_BOOT_LONG, 0, 0);
    sim_pwr_held = 3200;
    shot("21_power_off_ring");
    sim_pwr_held = 0;
    run(100);
    sim_media = 0;
    open_app(A_GALLERY);
    shot("22_gallery_empty");
    sim_media = 7;

    // dice
    open_app(A_DICE);
    shot("30_dice_start");
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("31_dice_d20");
    for (int i = 0; i < 9; i++) ev(EV_DIAL_CW, 400, 200);         // 10d20: natural 20s and 1s counted
    for (int k = 0; k < 6; k++) {
        ev(EV_TAP, SCR_C, SCR_C);
        run(900);
    }
    shot("31b_dice_10d20");
    for (int i = 0; i < 9; i++) ev(EV_DIAL_CCW, 400, 200);
    ev(EV_SWIPE_UP, SCR_C, 300);       // advantage
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("32_dice_advantage");
    ev(EV_SWIPE_DOWN, SCR_C, 300);     // normal again
    for (int i = 0; i < 4; i++) ev(EV_SWIPE_LEFT, SCR_C, 200);    // d20 -> d6
    for (int i = 0; i < 7; i++) ev(EV_DIAL_CW, 400, 200);         // 8d6 (fireball)
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("33_dice_fireball");
    shot("33b_dice_trail");             // the last results on the left arc
    ev(EV_LONG_PRESS, SCR_C, SCR_C);
    shot("34_dice_options");
    // the named rolls: save the fireball with a name (the keyboard), open it
    ev(EV_TAP, SCR_C, SCR_C);           // Saved rolls
    shot("34b_dice_saved_empty");
    ev(EV_TAP, SCR_C, SCR_C);           // Save the current roll: the keyboard
    shot("34c_dice_name_keyboard");
    ev(EV_BOOT_CLICK, 0, 0);            // cancelled
    ev(EV_BOOT_CLICK, 0, 0);            // back to the options
    run(300);
    for (int i = 0; i < 6; i++) ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("35_dice_stats");
    ev(EV_BOOT_CLICK, 0, 0);
    for (int i = 0; i < 4; i++) ev(EV_DIAL_CCW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("36_dice_history");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    // three quick taps: the options (and the roll of the first tap is taken back)
    sim_handler(EV_TAP, SCR_C, SCR_C);
    run(150);
    sim_handler(EV_TAP, SCR_C, SCR_C);
    run(150);
    sim_handler(EV_TAP, SCR_C, SCR_C);
    shot("36b_dice_triple_tap");
    if (ui_current() != &scr_menu) printf("FAIL: three taps did not open the dice options\n");
    ev(EV_BOOT_CLICK, 0, 0);
    for (int i = 0; i < 3; i++) ev(EV_SWIPE_UP, SCR_C, 300);      // Daggerheart
    shot("38_dice_daggerheart_start");
    ev(EV_DIAL_CW, 400, 200);                                     // +1
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("39_dice_daggerheart");
    ev(EV_SWIPE_UP, SCR_C, 300);                                  // + d6
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("40_dice_daggerheart_adv");
    ev(EV_SWIPE_RIGHT, SCR_C, 200);                               // back to a normal die
    for (int i = 0; i < 6; i++) ev(EV_SWIPE_RIGHT, SCR_C, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("37_dice_d100");
    for (int i = 0; i < 19; i++) ev(EV_DIAL_CW, 400, 200);        // many dice: every value readable
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("37b_dice_many");
    for (int i = 0; i < 6; i++) ev(EV_SWIPE_LEFT, SCR_C, 200);    // another die, fewer dice
    ev(EV_SWIPE_RIGHT, SCR_C, 200);
    for (int i = 0; i < 8; i++) ev(EV_DIAL_CCW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("37c_dice_many_d100");
    for (int i = 0; i < 40; i++) { ev(EV_TAP, SCR_C, SCR_C); run(900); }   // rolls to count
    ev(EV_LONG_PRESS, SCR_C, SCR_C);
    for (int i = 0; i < 7; i++) ev(EV_DIAL_CW, 400, 200);         // roll statistics
    ev(EV_TAP, SCR_C, SCR_C);
    shot("37d_dice_rollstats");
    ev(EV_DIAL_CW, 400, 200);
    shot("37e_dice_rollstats_d6");
    ev(EV_TAP, SCR_C, SCR_C);
    shot("37f_dice_faces_d6");
    // tapping the last results opens the history
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    for (int i = 0; i < 9; i++) ev(EV_DIAL_CCW, 400, 200);        // 1d6: the layout with the die
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    ev(EV_TAP, SCR_C, SCR_C);
    run(900);
    shot("37g_dice_trail_d6");
    ev(EV_TAP, SCR_C + (int)(192 * cosf(220 * 0.0174533f)), SCR_C + (int)(192 * sinf(220 * 0.0174533f)));
    if (ui_current() != &scr_dice_hist) printf("FAIL: a tap on the last results did not open the history\n");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_LONG_PRESS, SCR_C, SCR_C);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);

    open_app(A_CALENDAR);
    run(400);
    shot("41_calendar");
    for (int i = 0; i < 5; i++) ev(EV_DIAL_CW, 400, 200);   // across the end of the month
    run(400);
    shot("42_calendar_next_month");
    ev(EV_SWIPE_DOWN, SCR_C, 200);                           // the bezel turns the months
    ev(EV_DIAL_CW, 400, 200);
    run(400);
    shot("43_calendar_months");
    ev(EV_TAP, SCR_C, SCR_C);                                // the day page
    shot("44_calendar_day");
    ev(EV_TAP, SCR_C, SCR_C);
    ev(EV_LONG_PRESS, SCR_C, SCR_C);                         // back to today
    ev(EV_BOOT_CLICK, 0, 0);

    // tarot: the pack to download, then the deck, a card, its meaning, a spread of three
    open_app(A_TAROT);
    shot("46_tarot_download");
    sim_packs = true;
    ev(EV_BOOT_CLICK, 0, 0);
    open_app(A_TAROT);
    shot("47_tarot_deck");
    ev(EV_TAP, SCR_C, SCR_C);
    run(400);
    shot("48_tarot_card");
    ev(EV_TAP, SCR_C, SCR_C);
    shot("49_tarot_meaning");
    ev(EV_TAP, SCR_C, SCR_C);
    ev(EV_LONG_PRESS, SCR_C, SCR_C);   // back to the deck
    ev(EV_SWIPE_UP, SCR_C, 300);       // three cards
    ev(EV_TAP, SCR_C, SCR_C);
    run(400);
    shot("50_tarot_spread");
    ev(EV_TAP, SCR_C, 400);           // outside the cards: the reading
    shot("51_tarot_reading");
    ev(EV_TAP, SCR_C, SCR_C);
    ev(EV_BOOT_CLICK, 0, 0);
    g_set.tarot_three = 0;

    // trail: the menu (a saved trail and a place), back along the trail, recording, a place,
    // the GPS details, saving a place (the keyboard), deleting
    sim_gps = 1;
    open_app(A_TRAIL);
    run(300);
    shot("52_trail_menu");
    ev(EV_TAP, SCR_C, SCR_C);          // retrace your steps
    run(300);
    shot("53_trail_back_searching");
    sim_gps = 2;                       // a fix, direction not known yet: north up, "walk"
    run(600);
    shot("54_trail_back_north");
    sim_gps = 3;                       // walking: direction up
    run(600);
    shot("54b_trail_back");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CW, 400, 200);          // continue the trail: recording
    ev(EV_TAP, SCR_C, SCR_C);
    run(600);
    shot("55_trail_recording");
    ev(EV_TAP, SCR_C, 350);            // stop
    run(300);
    shot("55b_trail_stopped");
    ev(EV_BOOT_CLICK, 0, 0);
    run(300);
    for (int i = 0; i < 3; i++) ev(EV_DIAL_CW, 400, 200);   // the parked car
    run(300);
    shot("56_trail_menu_place");
    sim_gps = 2;                       // the compass north up until the direction is known
    ev(EV_TAP, SCR_C, SCR_C);
    run(600);
    shot("56b_trail_place_north");
    sim_gps = 3;
    run(600);
    shot("56c_trail_place");
    ev(EV_BOOT_CLICK, 0, 0);
    for (int i = 0; i < 3; i++) ev(EV_DIAL_CW, 400, 200);   // GPS details, then the QR
    ev(EV_TAP, SCR_C, SCR_C);
    shot("57_gps_details");
    for (int i = 0; i < 12; i++) ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("57b_gps_qr");
    ev(EV_TAP, SCR_C, SCR_C);
    ev(EV_BOOT_CLICK, 0, 0);
    for (int i = 0; i < 3; i++) ev(EV_DIAL_CCW, 400, 200);   // save this place: a fix, then its name
    run(300);
    ev(EV_TAP, SCR_C, SCR_C);
    run(600);
    shot("58_trail_save_name");
    ev(EV_BOOT_CLICK, 0, 0);           // cancelled
    run(600);
    ev(EV_DIAL_CW, 400, 200); ev(EV_DIAL_CW, 400, 200);    // delete saved
    ev(EV_TAP, SCR_C, SCR_C);
    run(300);
    shot("59_trail_manage");
    ev(EV_TAP, SCR_C, SCR_C);          // a place: rename, delete
    run(300);
    shot("59b_trail_place");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    sim_gps = 0;

    // timers: a new one with the bezel, running, a pomodoro, the options, the ring, sounds
    open_app(A_TIMER);
    shot("61_timer_empty");
    ev(EV_TAP, SCR_C, SCR_C);
    for (int i = 0; i < 14; i++) ev(EV_DIAL_CW, 400, 200);
    shot("62_timer_set");
    ev(EV_TAP, SCR_C, SCR_C);
    run(3000);
    shot("63_timer_running");
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_DIAL_CW, 400, 200);
    shot("64_timer_pomodoro_card");
    ev(EV_TAP, SCR_C, SCR_C);
    run(1500);
    shot("64b_timer_pomodoro");
    ev(EV_LONG_PRESS, SCR_C, SCR_C);
    shot("65_timer_options");
    ev(EV_BOOT_CLICK, 0, 0);
    tmr_new(g_tmr, TMR_MAX, 2, TMR_PLAIN, NULL, timers_now());
    strcpy(g_tmr[2].name, "Tè verde");
    g_tmr[2].saved = 1;
    run(3500);
    shot("66_timer_ring");
    ev(EV_TAP, SCR_C + 68, SCR_C + 112);   // done: a saved timer stays in the list
    run(300);
    shot("66b_timer_after_ring");
    for (int i = 0; i < 6; i++) ev(EV_DIAL_CW, 400, 200);
    shot("67_timer_sound_card");
    ev(EV_TAP, SCR_C, SCR_C);
    shot("67b_timer_sound");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_LONG, 0, 0);
    run(300);
    shot("68_home_timer_status");
    for (int i = 0; i < TMR_MAX; i++) { g_tmr[i].saved = 0; tmr_stop(&g_tmr[i]); }

    // Morse: the menu, the listening course (question, answer), the sending course, the free
    // key with "SOS" sent, the table, a text being played
    open_app(A_MORSE);
    shot("69_morse_menu");
    ev(EV_TAP, SCR_C, SCR_C);
    run(2000);
    shot("70_morse_listen");
    ev(EV_TAP, SCR_C - 138, SCR_C + 128);
    shot("71_morse_listen_answer");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    run(300);
    key(80, 80); key(240, 80);
    shot("72_morse_send_keying");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    run(300);
    for (int w = 0; w < 2; w++) {
        const char *sos = "...---...";
        for (int i = 0; sos[i]; i++) key(sos[i] == '-' ? 240 : 80, (i == 2 || i == 5) ? 240 : 80);
        run(600);
    }
    key(240, 80);   // a T on its way
    shot("73_morse_free_key");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_DIAL_CW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("74_morse_table");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CCW, 400, 200);
    ev(EV_TAP, SCR_C, SCR_C);
    shot("75_morse_text_keyboard");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);

    // Info: the last restart, a crash during a download
    ui_push(&scr_info, NULL);
    run(300);
    for (int i = 0; i < 9; i++) ev(EV_DIAL_CW, 400, 200);   // Last restart (the report comes after it)
    run(300);
    shot("60_info_restart");
    ev(EV_TAP, SCR_C, SCR_C);   // the bug report page on the phone
    run(300);
    shot("76_report");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_DIAL_CW, 400, 200);
    run(400);
    shot("77_info_report");
    ev(EV_BOOT_CLICK, 0, 0);

    // Settings > System > Hardware
    ui_push(&scr_settings, NULL);
    run(300);
    for (int i = 0; i < 12; i++) ev(EV_DIAL_CW, 400, 200);   // System, the last one
    ev(EV_TAP, SCR_C, SCR_C);
    run(300);
    ev(EV_DIAL_CW, 400, 200);
    shot("78_settings_hardware");
    ev(EV_TAP, SCR_C, SCR_C);
    run(300);
    ev(EV_DIAL_CW, 400, 200);
    shot("79_hardware_gps");
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);
    ev(EV_BOOT_CLICK, 0, 0);

    // a pendant without speaker and GPS: Timer, Morse and Trail leave the ring
    g_set.hw_no_speaker = 1;
    g_set.hw_gps = HW_GPS_NO;
    ui_home();
    run(500);
    for (int i = 0; i < 4; i++) ev(EV_DIAL_CW, 400, 200);
    run(400);
    shot("80_home_no_speaker_gps");
    if (home_app_count() != A_COUNT - 3) printf("FAIL: %d apps in the ring without speaker and GPS (want %d)\n", home_app_count(), A_COUNT - 3);
    g_set.hw_gps = HW_GPS_AUTO;   // automatic, GPS found: only the sound apps go
    if (home_app_count() != A_COUNT - 2) printf("FAIL: %d apps in the ring without speaker (want %d)\n", home_app_count(), A_COUNT - 2);
    g_set.hw_no_speaker = 0;
    g_set.hw_gps = HW_GPS_AUTO;
    ui_home();
    run(500);

    // battery under the power-off threshold: the 30 s warning
    g_set.battery_off_pct = 20;
    sim_battery = 18;
    sim_volts = 3.62f;
    run(25000);
    shot("45_battery_off");
    sim_charging = 1;   // the charger calls it off
    run(1500);
    sim_charging = 0;
    sim_battery = 78;
    sim_volts = 3.95f;
    g_set.battery_off_pct = 3;
    run(6000);
    ev(EV_BOOT_LONG, 0, 0);

    g_set.lang = LANG_EN;
    g_set.accent = 2;
    ui_rebuild();
    shot("23_home_english_lavender");

    if (!problems) fprintf(report, "Nothing: every text stays inside the circle.\n");
    fclose(report);
    printf("%d layout problems (out/layout-report.md)\n", problems);
    return 0;
}
