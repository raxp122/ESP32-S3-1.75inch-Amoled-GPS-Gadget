// main.c - AmuletOS start-up
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "board.h"
#include "display.h"
#include "media.h"
#include "ota.h"
#include "power.h"
#include "sd.h"
#include "settings.h"
#include "audio.h"
#include "timers.h"
#include "trail.h"
#include "diag.h"
#include "hw.h"
#include "report.h"
#include "ui.h"
#include "wifi_mgr.h"

static const char *TAG = "main";

// the RTC keeps UTC: set the system clock from it (NTP corrects it once Wi-Fi is up)
static void time_from_rtc(void)
{
    struct tm utc;
    if (board_rtc_get(&utc) != RTC_OK) { ESP_LOGW(TAG, "RTC time not valid"); return; }
    setenv("TZ", "UTC0", 1);
    tzset();
    time_t t = mktime(&utc);
    struct timeval tv = {.tv_sec = t};
    settimeofday(&tv, NULL);
}

void app_main(void)
{
    diag_boot();          // what happened before this start (crash, hang)
    board_init();
    settings_load();
    time_from_rtc();
    board_gps_enable(false);   // -G: the Map app switches the GPS on while it is open
    power_init();         // charger for the battery in use, frequency scaling, light sleep
    audio_init();         // speaker amplifier off until a sound plays
#ifndef AMULET_DICE
    timers_init();        // the saved (named) timers
#endif
    sd_mount();
    report_save_boot();   // after a crash: its record and log to the microSD
    trail_init();         // also clears the vector maps of earlier versions
#ifndef AMULET_DICE
    media_scan();
#endif

    display_init(g_set.rotation);
    display_lock();
    ui_init();            // also sets the time zone
    display_unlock();
    display_start_task();
    diag_start_watch();   // a stuck LVGL task: restart with a record instead of a frozen screen
    vTaskDelay(pdMS_TO_TICKS(120));   // light up after the first frame
    ui_apply_brightness();

    wifi_mgr_init();
    ota_mark_valid();     // we got here: the firmware works, no rollback
    ota_auto_start();
#ifndef AMULET_DICE
    hw_init();            // is there a GPS? (checked in the background)
#endif
    ESP_LOGI(TAG, "AmuletOS %s ready", ota_current());
}
