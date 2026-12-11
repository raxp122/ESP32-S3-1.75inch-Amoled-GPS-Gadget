// gps.c - see gps.h
#include "gps.h"
#include "board.h"
#include "power.h"
#include <math.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "gps";

#define IMU_MS   40
#define NMEA_MAX 8192

static volatile gps_state_t state = GPS_OFF;
static volatile bool want;
static SemaphoreHandle_t mtx;
static nmea_t parser;
static heading_t head;
static char text[NMEA_MAX];
static volatile int64_t last_course_us;
static volatile uint32_t n_reads, n_empty, n_err, last_err;   // diagnostics for the details page
static volatile int last_code;
static char last_rmc[48], last_gsv[48], last_ack[48];   // raw sentences for the details page
static int last_cmd_err;                    // the last command written to the module (0 = sent)
static volatile int users;                  // gps_start() calls not yet stopped
static volatile bool detecting;             // gps_detect() has the module
static volatile int found = HW_FOUND_UNKNOWN;   // what the probes said in this run
static void (*listener)(const gps_info_t *);   // told every new reading (the trail recorder)
static esp_timer_handle_t standby_timer;    // the end of the standby: back into reset
#define STANDBY_MIN 30                      // the GNSS sleeps this long, remembering the sky
static int64_t stop_us;                     // when the receiver was last told to stop
static volatile uint32_t n_wakes, n_resets; // start commands sent, module resets (diagnostics)
#define QUIET_US  6000000                   // no new RMC this long: the receiver is not running
#define WAKE_GAP_US 1500000                 // a stop needs this long before a start is taken

static void cmd(const char *body)
{
    char c[64];
    nmea_build(body, c, sizeof(c));
    last_cmd_err = board_gps_write(c, (int)strlen(c));
    ESP_LOGI(TAG, "%.*s -> %d", (int)strlen(c) - 2, c, last_cmd_err);
}

// the sky is remembered for a while: after that the module goes back into reset (no current)
static void standby_end(void *arg) { if (state == GPS_OFF) board_gps_enable(false); }

// a hot start helps only with the right time: the RTC / NTP time goes to the module
static void inject_time(void)
{
    if (!power_time_valid()) return;
    time_t now = time(NULL);
    struct tm u;
    gmtime_r(&now, &u);
    char b[48];
    snprintf(b, sizeof(b), "PAIR590,%04d,%02d,%02d,%02d,%02d,%02d", u.tm_year + 1900, u.tm_mon + 1, u.tm_mday,
             u.tm_hour, u.tm_min, u.tm_sec);
    cmd(b);
}

// the last "$..RMC" / "$..GSV" of a chunk of text, cut to fit
static void keep(const char *t, int n, const char *type, char *out, size_t size)
{
    for (int i = n - 6; i >= 0; i--) {
        if (t[i] != '$' || strncmp(t + i + 3, type, 3)) continue;
        size_t k = 0;
        while (i + (int)k < n && t[i + k] != '\r' && t[i + k] != '\n' && k < size - 1) { out[k] = t[i + k]; k++; }
        out[k] = 0;
        return;
    }
}

void gps_raw(char *rmc, char *gsv, int n)
{
    strlcpy(rmc, last_rmc, n);
    strlcpy(gsv, last_gsv, n);
}

void gps_cmd_state(char *ack, int n, int *err)
{
    strlcpy(ack, last_ack, n);
    *err = last_cmd_err;
}

void gps_stats(uint32_t *reads, uint32_t *empty, uint32_t *errors, int *last, int *code)
{
    *reads = n_reads; *empty = n_empty; *errors = n_err; *last = (int)last_err; *code = last_code;
}   // the last GPS course that corrected the heading

heading_quality_t gps_heading_quality(void)
{
    if (!head.known) return HEADING_UNKNOWN;
    return esp_timer_get_time() - last_course_us > HEADING_STALE_S * 1000000LL ? HEADING_STALE : HEADING_GOOD;
}

gps_state_t gps_state(void) { return state; }

void gps_get(gps_info_t *info, float *heading)
{
    if (!mtx) { memset(info, 0, sizeof(*info)); *heading = -1; return; }
    xSemaphoreTake(mtx, portMAX_DELAY);
    *info = parser.info;
    *heading = head.known ? head.yaw : -1;
    xSemaphoreGive(mtx);
}

// no NTP yet: the satellites know the time
static void set_clock(const gps_info_t *g)
{
    if (power_time_valid() || !g->date_ok || !g->time_ok || g->year < 2025) return;
    struct tm t = {.tm_year = g->year - 1900, .tm_mon = g->mon - 1, .tm_mday = g->day,
                   .tm_hour = g->hh, .tm_min = g->mm, .tm_sec = g->ss};
    int32_t days = date_to_days((date_t){(int16_t)g->year, g->mon, g->day});
    struct timeval tv = {.tv_sec = (time_t)days * 86400 + g->hh * 3600 + g->mm * 60 + g->ss};
    settimeofday(&tv, NULL);
    board_rtc_write(&t);
    ESP_LOGI(TAG, "clock set from the GPS");
}

// the receiver on (it may be sleeping from the last time), then the time for a quicker start
static void wake(void)
{
    // told to stop moments ago (the app left and opened again): the module is still shutting
    // down and a start sent now is lost, leaving it silent
    int64_t since = esp_timer_get_time() - stop_us;
    if (stop_us && since < WAKE_GAP_US) vTaskDelay(pdMS_TO_TICKS((WAKE_GAP_US - since) / 1000 + 1));
    cmd("PAIR002");
    n_wakes++;
    vTaskDelay(pdMS_TO_TICKS(150));
    inject_time();
}

static bool probe(void)
{
    for (int i = 0; i < 10 && want; i++) {   // the module needs a moment after reset
        vTaskDelay(pdMS_TO_TICKS(100));
        if (board_gps_probe()) return true;
    }
    return false;
}

uint32_t gps_wakes(uint32_t *resets)
{
    if (resets) *resets = n_resets;
    return n_wakes;
}

static void task(void *arg)
{
    board_gps_enable(true);
    board_imu_gyro(true);
    bool found_now = probe();
    if (found_now) found = HW_FOUND_YES;
    else if (want) found = HW_FOUND_NO;   // not when the app closed before the module could answer
    if (!found_now) {
        ESP_LOGW(TAG, "LC76G not answering (not a -G board?)");
        state = GPS_ABSENT;
    } else {
        state = GPS_RUNNING;
        wake();
    }
    int64_t last_imu = esp_timer_get_time(), last_nmea = 0, still_since = 0;
    int64_t alive_us = esp_timer_get_time();   // the last time a new RMC came
    int quiet_tries = 0;
    char seen_rmc[sizeof(last_rmc)] = "";
    uint32_t seen = 0;
    while (want) {
        int64_t now = esp_timer_get_time();
        vec3_t a, g;
        if (board_imu_read(&a, &g)) {
            float dt = (now - last_imu) / 1e6f;
            if (dt > 0.2f) dt = 0.2f;
            float ac[3] = {a.x, a.y, a.z}, gy[3] = {g.x, g.y, g.z};
            float rate = heading_rate(gy, ac);
            float mag = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
            // still (no turn, no jolt) for a second: the gyroscope reading is all drift
            if (fabsf(rate) < 3 && fabsf(mag - 1) < 0.05f) { if (!still_since) still_since = now; }
            else still_since = 0;
            xSemaphoreTake(mtx, portMAX_DELAY);
            heading_gyro(&head, rate, dt);
            if (still_since && now - still_since > 1000000 && parser.info.speed_kmh < 1) heading_still(&head, rate, dt);
            xSemaphoreGive(mtx);
        }
        last_imu = now;
        if (found_now && now - last_nmea > 1000000) {
            last_nmea = now;
            int n = board_gps_read(text, sizeof(text));   // ~200 ms, the gyroscope waits meanwhile
            n_reads++;
            if (n == 0) n_empty++;
            if (n < 0) {
                n_err++;
                last_err = (uint32_t)-n;
                last_code = board_gps_last_error();
                ESP_LOGW(TAG, "I2C step %d failed: %s", -n, esp_err_to_name(last_code));
            }
            if (n > 0) {
                xSemaphoreTake(mtx, portMAX_DELAY);
                nmea_feed(&parser, text, n);
                keep(text, n, "RMC", last_rmc, sizeof(last_rmc));
                keep(text, n, "GSV", last_gsv, sizeof(last_gsv));
                for (int i = n - 8; i >= 0; i--)   // the module's answer to a command
                    if (!strncmp(text + i, "$PAIR001", 8)) {
                        int k = 0;
                        while (i + k < n && text[i + k] != '\r' && text[i + k] != '\n' && k < (int)sizeof(last_ack) - 1) { last_ack[k] = text[i + k]; k++; }
                        last_ack[k] = 0;
                        break;
                    }
                gps_info_t gi = parser.info;
                if (gi.sentences != seen && gi.fix && gi.course_ok && gi.speed_kmh >= HEADING_MIN_KMH) {
                    heading_course(&head, gi.course, gi.speed_kmh);
                    last_course_us = esp_timer_get_time();
                }
                seen = gi.sentences;
                xSemaphoreGive(mtx);
                set_clock(&gi);
                if (listener) listener(&gi);
            }
            // a running receiver sends an RMC every second, with or without a fix (its clock
            // moves on): silence means the start was lost; ask again, then reset the module
            if (strcmp(last_rmc, seen_rmc)) {
                strlcpy(seen_rmc, last_rmc, sizeof(seen_rmc));
                alive_us = esp_timer_get_time();
                quiet_tries = 0;
            } else if (esp_timer_get_time() - alive_us > QUIET_US && want) {
                if (++quiet_tries > 2) {
                    ESP_LOGW(TAG, "no NMEA: resetting the module");
                    n_resets++;
                    quiet_tries = 0;
                    board_gps_enable(false);
                    vTaskDelay(pdMS_TO_TICKS(300));
                    board_gps_enable(true);
                    probe();
                } else {
                    ESP_LOGW(TAG, "no NMEA: start again");
                }
                wake();
                alive_us = esp_timer_get_time();
            }
            last_imu = esp_timer_get_time();   // the read time is not a turn
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(IMU_MS));
    }
    board_imu_gyro(false);
    if (found_now) {
        // the receiver off but the module powered: it keeps the satellites for a quick start
        cmd("PAIR003");
        stop_us = esp_timer_get_time();
        if (!standby_timer) {
            esp_timer_create_args_t a = {.callback = standby_end, .name = "gps-standby"};
            esp_timer_create(&a, &standby_timer);
        }
        if (standby_timer) {
            esp_timer_stop(standby_timer);
            esp_timer_start_once(standby_timer, STANDBY_MIN * 60 * 1000000LL);
        } else {
            board_gps_enable(false);
        }
    } else {
        board_gps_enable(false);
    }
    state = GPS_OFF;
    vTaskDelete(NULL);
}

void gps_start(void)
{
    if (!mtx) mtx = xSemaphoreCreateMutex();
    if (__atomic_fetch_add(&users, 1, __ATOMIC_SEQ_CST) > 0) return;   // already on for someone else
    // a previous stop still finishing, or the start-up check holding the module
    while (state != GPS_OFF || __atomic_load_n(&detecting, __ATOMIC_SEQ_CST)) vTaskDelay(pdMS_TO_TICKS(20));
    n_reads = n_empty = n_err = last_err = n_wakes = n_resets = 0;
    last_rmc[0] = last_gsv[0] = last_ack[0] = 0;
    if (standby_timer) esp_timer_stop(standby_timer);
    xSemaphoreTake(mtx, portMAX_DELAY);
    nmea_init(&parser);
    heading_init(&head);
    xSemaphoreGive(mtx);
    want = true;
    state = GPS_STARTING;
    if (xTaskCreatePinnedToCore(task, "gps", 6144, NULL, 3, NULL, 0) != pdPASS) { want = false; state = GPS_OFF; }
}

void gps_stop(void)
{
    if (users > 0 && __atomic_sub_fetch(&users, 1, __ATOMIC_SEQ_CST) == 0) want = false;
}

int gps_found(void) { return found; }

int gps_detect(void)
{
    if (found != HW_FOUND_UNKNOWN) return found;
    // the module only while nobody else has it: "detecting" first, then the check, so that a
    // gps_start() either is seen here or waits for the end
    __atomic_store_n(&detecting, true, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&users, __ATOMIC_SEQ_CST) == 0 && state == GPS_OFF) {
        board_gps_enable(true);
        bool ok = false;
        for (int i = 0; i < 10 && !ok; i++) {   // it needs a moment after reset
            vTaskDelay(pdMS_TO_TICKS(100));
            ok = board_gps_probe();
        }
        board_gps_enable(false);
        found = ok ? HW_FOUND_YES : HW_FOUND_NO;
        ESP_LOGI(TAG, "LC76G %s", ok ? "found" : "not found");
    }
    __atomic_store_n(&detecting, false, __ATOMIC_SEQ_CST);
    return found;
}

void gps_set_listener(void (*cb)(const gps_info_t *info)) { listener = cb; }
