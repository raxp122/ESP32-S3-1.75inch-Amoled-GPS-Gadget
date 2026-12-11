// hw.c - see hw.h
#include "hw.h"
#include "core.h"
#include "gps.h"
#include "settings.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "hw";

typedef struct { uint8_t gps_found; uint8_t pad[3]; } hw_saved_t;
static volatile int gps_found_v = HW_FOUND_UNKNOWN;

int hw_gps_found(void) { return gps_found_v; }

int hw_now(void) { return hw_present(g_set.hw_no_speaker, g_set.hw_gps, gps_found_v); }

static void task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(4000));   // after the start-up rush
    int f = gps_detect();
    if (f != HW_FOUND_UNKNOWN && f != gps_found_v) {
        gps_found_v = f;
        hw_saved_t s = {.gps_found = (uint8_t)f};
        settings_blob_save("hw", &s, sizeof(s));
    }
    ESP_LOGI(TAG, "speaker %s, GPS %s (%s)", g_set.hw_no_speaker ? "no" : "yes",
             f == HW_FOUND_YES ? "found" : f == HW_FOUND_NO ? "not found" : "?",
             g_set.hw_gps == HW_GPS_YES ? "forced on" : g_set.hw_gps == HW_GPS_NO ? "forced off" : "auto");
    vTaskDelete(NULL);
}

void hw_init(void)
{
    hw_saved_t s;
    if (settings_blob_load("hw", &s, sizeof(s)) && s.gps_found <= HW_FOUND_NO) gps_found_v = s.gps_found;
    xTaskCreatePinnedToCore(task, "hw", 4096, NULL, 2, NULL, 0);
}
