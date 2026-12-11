// report.c - see report.h
#include "report.h"
#include "board.h"
#include "core.h"
#include "diag.h"
#include "gps.h"
#include "hw.h"
#include "media.h"
#include "ota.h"
#include "power.h"
#include "sd.h"
#include "settings.h"
#include "ui.h"
#include "wifi_mgr.h"
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_clk_tree.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_private/esp_clk.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "report";

static void outf(report_out_t out, void *ctx, const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (n > 0) out(b, n < (int)sizeof(b) ? (size_t)n : sizeof(b) - 1, ctx);
}

static const char *reset_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "voltage drop";
    case ESP_RST_SDIO: return "sdio";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    default: return "other";
    }
}

static void header(report_out_t out, void *ctx)
{
    const esp_app_desc_t *d = esp_app_get_description();
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    int64_t up = esp_timer_get_time() / 1000000;
    esp_reset_reason_t r = esp_reset_reason();
    outf(out, ctx, "AmuletOS %s (built %s %s, ESP-IDF %s)\n", ota_current(), d->date, d->time, esp_get_idf_version());
    outf(out, ctx, "chip ESP32-S3 rev %d.%d, %d cores, PSRAM %u KB\n", chip.revision / 100, chip.revision % 100,
         chip.cores, (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024));
    outf(out, ctx, "uptime %lldh %02lldm %02llds, reset: %s (%d)", up / 3600, (up / 60) % 60, up % 60, reset_name(r), (int)r);
    if (r == ESP_RST_POWERON && ui_last_off()) outf(out, ctx, ", switched off before by %d", ui_last_off());
    outf(out, ctx, "\n");
}

static void last_restart(report_out_t out, void *ctx)
{
    char *b = heap_caps_malloc(2048, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!b) return;
    diag_last(b, 2048);
    outf(out, ctx, "\n== Last restart ==\n");
    if (b[0]) {
        out(b, strlen(b), ctx);
        out("\n", 1, ctx);
    } else {
        outf(out, ctx, "nothing recorded (power on, or a normal restart)\n");
    }
    heap_caps_free(b);
}

static void state(report_out_t out, void *ctx)
{
    outf(out, ctx, "\n== State ==\n");
    const screen_t *s = ui_current();
    outf(out, ctx, "screen %s%s, cpu %lu MHz, power save %s, usb %s\n", s ? s->name : "-", ui_is_off() ? " (off)" : "",
         (unsigned long)(esp_clk_cpu_freq() / 1000000), g_set.power_save ? "on" : "off",
         board_usb_power() ? "yes" : "no");
    outf(out, ctx, "heap internal %u free, %u min, %u largest; psram %u free, %u min, %u largest\n",
         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
         (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    int p = power_battery_percent();
    outf(out, ctx, "battery %d%%%s %.2f V%s, capacity %d mAh, care %s, off at %d%%\n", p,
         power_battery_estimated() ? " (estimated)" : "", board_battery_volts(), power_charging() ? " charging" : "",
         g_set.battery_mah, g_set.battery_care ? "on" : "off", g_set.battery_off_pct);
    uint64_t tot = 0, fr = 0;
    if (sd_space(&tot, &fr)) outf(out, ctx, "microSD %.2f / %.2f GB free, %d media\n", fr / 1e9, tot / 1e9, media_count());
    else outf(out, ctx, "microSD none\n");
    static const char *ws[] = {"off", "no network", "connecting", "connected"};
    wifi_state_t w = wifi_mgr_state();
    outf(out, ctx, "wifi %s", w <= WIFI_CONNECTED ? ws[w] : "?");
    if (w == WIFI_CONNECTED) outf(out, ctx, ", %d dBm, %s", wifi_mgr_rssi(), wifi_mgr_ip());
    outf(out, ctx, ", hotspot %s, time %s, wifi save %s\n", wifi_mgr_ap_on() ? "on" : "off",
         wifi_mgr_time_synced() ? "synced" : power_time_valid() ? "from rtc" : "unknown", g_set.wifi_save ? "on" : "off");
    static const char *gs[] = {"off", "starting", "running", "absent"};
    gps_state_t g = gps_state();
    uint32_t rd, em, er, resets;
    int last, code;
    gps_stats(&rd, &em, &er, &last, &code);
    uint32_t wakes = gps_wakes(&resets);
    int f = hw_gps_found();
    outf(out, ctx, "gps %s, found %s, setting %s; reads %lu empty %lu errors %lu (step %d, %s), wakes %lu resets %lu\n",
         g <= GPS_ABSENT ? gs[g] : "?", f == HW_FOUND_YES ? "yes" : f == HW_FOUND_NO ? "no" : "?",
         g_set.hw_gps == HW_GPS_YES ? "yes" : g_set.hw_gps == HW_GPS_NO ? "no" : "auto", (unsigned long)rd,
         (unsigned long)em, (unsigned long)er, last, esp_err_to_name(code), (unsigned long)wakes, (unsigned long)resets);
    outf(out, ctx, "speaker %s, volume %d/10\n", g_set.hw_no_speaker ? "no" : "yes", 10 - g_set.sound_quiet);
    const esp_partition_t *run = esp_ota_get_running_partition(), *boot = esp_ota_get_boot_partition();
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (run) esp_ota_get_state_partition(run, &st);
    outf(out, ctx, "ota running %s (state %d), boot %s, update check %s (%d)\n", run ? run->label : "?", (int)st,
         boot ? boot->label : "?", g_set.ota_auto ? "auto" : "manual", (int)ota_state());
    outf(out, ctx, "settings: lang %d, brightness %d/%d, rotation %d, sleep %ds, night %s, slideshow %d filter %d\n",
         g_set.lang, g_set.brightness, g_set.disp_brightness, g_set.rotation * 90, g_set.sleep_s,
         g_set.night_on ? "on" : "off", g_set.disp_slideshow, g_set.disp_filter);
}

static void tasks(report_out_t out, void *ctx)
{
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *t = heap_caps_malloc(n * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!t) return;
    n = uxTaskGetSystemState(t, n, NULL);
    static const char st[] = "XRBSDI";   // running, ready, blocked, suspended, deleted, invalid
    outf(out, ctx, "\n== Tasks (name, state, priority, core (- = any or unknown), smallest free stack in bytes) ==\n");
    for (UBaseType_t i = 0; i < n; i++) {
#if configTASKLIST_INCLUDE_COREID
        int core = t[i].xCoreID;
#else
        int core = -1;
#endif
        outf(out, ctx, "%-16s %c %2u %c %5u\n", t[i].pcTaskName, t[i].eCurrentState < 6 ? st[t[i].eCurrentState] : '?',
             (unsigned)t[i].uxCurrentPriority, core == 0 ? '0' : core == 1 ? '1' : '-',
             (unsigned)t[i].usStackHighWaterMark);
    }
    heap_caps_free(t);
}

static void logs(report_out_t out, void *ctx)
{
    size_t n;
    const char *prev = diag_prev_log(&n);
    if (prev && n) {
        outf(out, ctx, "\n== Log of the run before ==\n");
        out(prev, n, ctx);
    }
    char *b = heap_caps_malloc(48 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!b) return;
    n = diag_log_copy(b, 48 * 1024);
    outf(out, ctx, "\n== Log of this run ==\n");
    out(b, n, ctx);
    heap_caps_free(b);
}

void report_live(report_out_t out, void *ctx)
{
    header(out, ctx);
    last_restart(out, ctx);
    state(out, ctx);
    tasks(out, ctx);
    logs(out, ctx);
}

/* ---------------- saved reports ---------------- */

static int name_index(const char *n)
{
    int k;
    char tail[8];
    if (sscanf(n, "r%d.%3s", &k, tail) == 2 && !strcmp(tail, "txt") && k >= 0) return k;
    return -1;
}

int report_saved(char names[][16], int max)
{
    DIR *d = opendir(REPORT_DIR);
    if (!d) return 0;
    int idx[64], n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 64) {
        int k = name_index(e->d_name);
        if (k >= 0) idx[n++] = k;
    }
    closedir(d);
    for (int i = 1; i < n; i++)   // newest (highest number) first
        for (int j = i; j > 0 && idx[j] > idx[j - 1]; j--) { int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t; }
    if (n > max) n = max;
    for (int i = 0; i < n; i++) snprintf(names[i], 16, "r%03d.txt", idx[i] % 1000);
    return n;
}

static void to_file(const char *s, size_t n, void *ctx) { fwrite(s, 1, n, (FILE *)ctx); }

void report_save_boot(void)
{
    if (!diag_last_abnormal() || !sd_ok()) return;
    mkdir(REPORT_DIR, 0775);
    char names[64][16];
    int n = report_saved(names, 64);
    int next = n ? name_index(names[0]) + 1 : 1;
    for (int i = REPORT_KEEP - 1; i < n; i++) {   // room for the new one
        char p[64];
        snprintf(p, sizeof(p), REPORT_DIR "/%s", names[i]);
        remove(p);
    }
    char path[64];
    snprintf(path, sizeof(path), REPORT_DIR "/r%03d.txt", next % 1000);
    FILE *f = fopen(path, "w");
    if (!f) return;
    // the run before: its record and its log (the state of now says little about it)
    header(to_file, f);
    last_restart(to_file, f);
    size_t len;
    const char *prev = diag_prev_log(&len);
    if (prev && len) {
        fputs("\n== Log of the run before ==\n", f);
        fwrite(prev, 1, len, f);
    }
    fclose(f);
    ESP_LOGW(TAG, "report of the last restart saved: %s", path);
}
