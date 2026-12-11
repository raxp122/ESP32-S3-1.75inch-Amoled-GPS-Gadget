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
#include "web.h"
#include "report.h"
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

static void v_report(char *b, int n)
{
    char names[REPORT_KEEP][16];
    int k = report_saved(names, REPORT_KEEP);
    if (k) snprintf(b, n, T(S_REPORT_SAVED), k);
    else snprintf(b, n, "%s", T(S_REPORT_OPEN));
}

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
    // a tap: the bug report page (the whole record, logs and state, on the phone)
    {IC_CHIP, S_INFO_RESTART, NULL, v_restart, NULL, NULL, &scr_upload, (void *)WEB_DIAG},
    {IC_WARN, S_REPORT, NULL, v_report, NULL, NULL, &scr_upload, (void *)WEB_DIAG},
};
static menu_t info_menu = {S_APP_INFO, items, sizeof(items) / sizeof(items[0]), 0};

MENU_SCREEN(scr_info, "info", &info_menu);
