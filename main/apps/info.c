// info.c - battery, storage, network and firmware, as a read-only round menu
#include "ui.h"
#include "board.h"
#include "power.h"
#include "media.h"
#include "ota.h"
#include "packs.h"
#include "esp_system.h"
#include "diag.h"
#include <string.h>
#include <ctype.h>
#include "sd.h"
#include "settings.h"
#include "wifi_mgr.h"
#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"

static void v_battery(char *b, int n)
{
    int p = power_battery_percent();
    float v = board_battery_volts();
    if (p < 0) snprintf(b, n, "%s", T(S_NO_BATTERY));
    else snprintf(b, n, "%s%d%%  ·  %.2f V%s", power_battery_estimated() ? "~" : "", p, v,
                  power_charging() ? "  " IC_BOLT : "");
}
static void v_power(char *b, int n) { snprintf(b, n, "%s", T(board_usb_power() ? S_POWER_USB : S_POWER_BATTERY)); }
static void v_sd(char *b, int n)
{
    uint64_t t = 0, f = 0;
    if (!sd_space(&t, &f)) { snprintf(b, n, "%s", T(S_NO_SD)); return; }
    snprintf(b, n, T(S_SD_FREE), f / 1e9, t / 1e9);
}
static void v_media(char *b, int n) { snprintf(b, n, T(S_N_MEDIA), media_count()); }
static void v_version(char *b, int n) { snprintf(b, n, "%s", ota_current()); }
static void v_wifi(char *b, int n)
{
    if (wifi_mgr_state() == WIFI_CONNECTED) snprintf(b, n, "%s  ·  %d dBm", g_set.wifi_ssid, wifi_mgr_rssi());
    else snprintf(b, n, "%s", T(wifi_mgr_state() == WIFI_OFF ? S_OFF : S_NOT_CONNECTED));
}
static void v_ip(char *b, int n) { snprintf(b, n, "%s", wifi_mgr_ip()[0] ? wifi_mgr_ip() : "-"); }
static void v_mem(char *b, int n)
{
    snprintf(b, n, "%u KB  ·  PSRAM %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
static void v_uptime(char *b, int n)
{
    int64_t s = esp_timer_get_time() / 1000000;
    snprintf(b, n, "%lldh %02lldm", s / 3600, (s / 60) % 60);
}

static void v_restart(char *b, int n)
{
    esp_reset_reason_t r = esp_reset_reason();
    char why[48];
    switch (r) {
    case ESP_RST_POWERON: snprintf(why, sizeof(why), "%s", T(S_RST_POWERON)); break;
    case ESP_RST_SW: case ESP_RST_DEEPSLEEP:   // the hang check restarts too
        snprintf(why, sizeof(why), "%s", T(diag_last_hang() ? S_RST_WATCHDOG : S_RST_RESTART));
        break;
    case ESP_RST_PANIC: snprintf(why, sizeof(why), "%s", T(S_RST_CRASH)); break;
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: snprintf(why, sizeof(why), "%s", T(S_RST_WATCHDOG)); break;
    case ESP_RST_BROWNOUT: snprintf(why, sizeof(why), "%s", T(S_RST_BROWNOUT)); break;
    default: snprintf(why, sizeof(why), T(S_RST_OTHER), (int)r); break;
    }
    // switched off by the pendant itself: why
    int off = ui_last_off();
    if (r == ESP_RST_POWERON && off)
        snprintf(why, sizeof(why), "%s", T(off == OFF_BATTERY ? S_RST_OFF_BATTERY : off == OFF_MENU ? S_RST_OFF_MENU : S_RST_OFF_BUTTON));
    int p, h;
    if (r != ESP_RST_POWERON && packs_crumb(&p, &h)) snprintf(b, n, T(S_RST_DURING_DL), why, p, h);
    else if (r != ESP_RST_POWERON && (r != ESP_RST_SW || diag_last_hang()) && diag_last_screen()[0])
        snprintf(b, n, "%s \xC2\xB7 %s", why, diag_last_screen());
    else snprintf(b, n, "%s", why);
}

// the record of the last restart as QR codes: links to a page of the web installer that shows
// the record as copyable text (a bare record full of digits makes the iPhone camera offer a phone
// call). The record is in the fragment, which the browser never sends to the server: '+' is a
// space, '!' a new line, the rest percent-encoded. A long record is split over several codes
// ("k~N~id~" before the data; tap for the next one): the page keeps the parts and joins them.
#define QR_PART 250     // encoded characters per code: dense codes do not scan from this screen
#define QR_MAXP 6
static char q_raw[1400];
static int q_start[QR_MAXP + 1], q_parts, q_cur;
static unsigned q_id;
static lv_obj_t *q_qr, *q_lbl;

static bool q_plain(unsigned char ch) { return isalnum(ch) || strchr("-._~:/,;=()*@", ch); }
static int q_enc_len(unsigned char ch) { return ch == ' ' || ch == '\n' || q_plain(ch) ? 1 : 3; }

static void q_show(int k)
{
    static char t[QR_PART + 160];
    q_cur = k;
    int n = snprintf(t, sizeof(t), "%s#", CRASH_PAGE_URL);
    if (q_parts > 1) n += snprintf(t + n, sizeof(t) - n, "%d~%d~%04x~", k + 1, q_parts, q_id & 0xFFFF);
    for (int i = q_start[k]; i < q_start[k + 1] && n < (int)sizeof(t) - 4; i++) {
        unsigned char ch = (unsigned char)q_raw[i];
        if (ch == ' ') t[n++] = '+';
        else if (ch == '\n') t[n++] = '!';
        else if (q_plain(ch)) t[n++] = ch;
        else n += snprintf(t + n, 4, "%%%02X", ch);
    }
    t[n] = 0;
    lv_qrcode_update(q_qr, t, strlen(t));
    if (q_parts > 1) {
        char l[32];
        snprintf(l, sizeof(l), "%d / %d", k + 1, q_parts);
        lv_label_set_text(q_lbl, l);
    }
}

static void q_enter(lv_obj_t *root, void *arg)
{
    char d[1100], why[96];
    diag_last(d, sizeof(d));
    v_restart(why, sizeof(why));
    snprintf(q_raw, sizeof(q_raw), "AmuletOS %s restart %d\n%s\n%s", ota_current(), (int)esp_reset_reason(), why,
             d[0] ? d : "-");
    // the parts: split between characters (never inside a UTF-8 sequence), preferring new lines
    q_id = 2166136261u;
    for (const char *c = q_raw; *c; c++) q_id = (q_id ^ (unsigned char)*c) * 16777619u;
    int len = strlen(q_raw);
    q_parts = 0;
    q_start[0] = 0;
    int i = 0;
    while (i < len && q_parts < QR_MAXP) {
        int e = 0, j = i, last_nl = -1;
        for (; j < len; j++) {
            unsigned char ch = (unsigned char)q_raw[j];
            if ((ch & 0xC0) != 0x80 && e + 4 > QR_PART) break;
            e += q_enc_len(ch);
            if (ch == '\n') last_nl = j + 1;
        }
        if (j < len && last_nl > i + QR_PART / 3) j = last_nl;
        if (q_parts == QR_MAXP - 1) j = len;   // never lose the end: the last code takes the rest
        q_start[++q_parts] = j;
        i = j;
    }
    lv_obj_t *box = lv_obj_create(root);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 320, 320);
    lv_obj_set_style_bg_color(box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_center(box);
    q_qr = lv_qrcode_create(box);
    lv_qrcode_set_size(q_qr, 296);
    lv_qrcode_set_dark_color(q_qr, lv_color_black());
    lv_qrcode_set_light_color(q_qr, lv_color_white());
    lv_obj_center(q_qr);
    q_lbl = ui_label(root, &font_s, C_DIM, "");
    lv_obj_align(q_lbl, LV_ALIGN_CENTER, 0, 186);
    q_show(0);
}

static bool q_event(ev_t e, int x, int y)
{
    if (e != EV_TAP) return false;
    if (q_cur + 1 < q_parts) q_show(q_cur + 1);
    else ui_pop();
    return true;
}

static const screen_t scr_diag_qr = {"diag-qr", q_enter, NULL, q_event, NULL, SCR_NO_STATUS};

static const menu_item_t items[] = {
    {IC_BAT_FULL, S_INFO_BATTERY, NULL, v_battery},
    {IC_BOLT, S_INFO_POWER, NULL, v_power},
    {IC_SD, S_INFO_SD, NULL, v_sd},
    {IC_IMAGE, S_APP_GALLERY, NULL, v_media},
    {IC_WIFI, S_WIFI, NULL, v_wifi},
    {IC_GLOBE, S_INFO_IP, NULL, v_ip},
    {IC_GEM, S_INFO_VERSION, NULL, v_version},
    {IC_CHIP, S_INFO_MEMORY, NULL, v_mem},
    {IC_HOURGLASS, S_INFO_UPTIME, NULL, v_uptime},
    {IC_CHIP, S_INFO_RESTART, NULL, v_restart, NULL, NULL, &scr_diag_qr},
};
static menu_t info_menu = {S_APP_INFO, items, sizeof(items) / sizeof(items[0]), 0};

MENU_SCREEN(scr_info, "info", &info_menu);
