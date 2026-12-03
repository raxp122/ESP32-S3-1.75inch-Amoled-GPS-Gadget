// diag.c - see diag.h
#include "diag.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_debug_helpers.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_private/panic_internal.h"
#include "xtensa_context.h"
#include "esp_cpu_utils.h"

static const char *TAG = "diag";

#define MAGIC 0xD1A6C0DEu
#define N_PC 6
typedef struct {
    uint32_t magic;
    char screen[20], phase[12];
    uint8_t panicked, hang;
    char task[12], reason[24];
    uint32_t pc[N_PC];
} rec_t;

static RTC_NOINIT_ATTR rec_t rec;   // this run
static rec_t last;                  // the run before
static bool last_ok;
static volatile uint32_t beats;

void diag_boot(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    last_ok = rec.magic == MAGIC && r != ESP_RST_POWERON;
    if (last_ok) {
        last = rec;
        last.screen[sizeof(last.screen) - 1] = last.phase[sizeof(last.phase) - 1] = 0;
        last.task[sizeof(last.task) - 1] = last.reason[sizeof(last.reason) - 1] = 0;
        ESP_LOGW(TAG, "last run: screen %s phase %s task %s %s pc %08lx %08lx %08lx", last.screen, last.phase,
                 last.task, last.reason, (unsigned long)last.pc[0], (unsigned long)last.pc[1], (unsigned long)last.pc[2]);
    }
    memset(&rec, 0, sizeof(rec));
    rec.magic = MAGIC;
}

void diag_screen(const char *name) { snprintf(rec.screen, sizeof(rec.screen), "%s", name ? name : ""); }

void diag_phase(const char *phase)
{
    // a literal: copied by hand (no snprintf on every LVGL loop)
    size_t i = 0;
    for (; phase[i] && i < sizeof(rec.phase) - 1; i++) rec.phase[i] = phase[i];
    rec.phase[i] = 0;
}

void diag_beat(void) { beats++; }

// every 15 s (an esp_timer: it runs while the LVGL task is stuck; slow, so the chip sleeps)
static void watch_cb(void *arg)
{
    static uint32_t seen;
    static int still;
    if (beats != seen) { seen = beats; still = 0; return; }
    if (++still * 15 < DIAG_HANG_S) return;
    rec.hang = 1;
    ESP_EARLY_LOGE(TAG, "LVGL task stuck in %s: restarting", rec.phase);
    esp_restart();
}

void diag_start_watch(void)
{
    esp_timer_handle_t t;
    esp_timer_create_args_t a = {.callback = watch_cb, .name = "diag"};
    if (esp_timer_create(&a, &t) == ESP_OK) esp_timer_start_periodic(t, 15 * 1000000LL);
}

// the panic handler of ESP-IDF, wrapped (-Wl,--wrap=esp_panic_handler): the record first
void __real_esp_panic_handler(panic_info_t *info);
void __wrap_esp_panic_handler(panic_info_t *info)
{
    rec.panicked = 1;
    TaskHandle_t h = xTaskGetCurrentTaskHandleForCore(info->core);
    const char *tn = h ? pcTaskGetName(h) : NULL;
    for (size_t i = 0; i < sizeof(rec.task) - 1; i++) { rec.task[i] = tn ? tn[i] : 0; if (!rec.task[i]) break; }
    const char *rs = info->reason ? info->reason : "";
    for (size_t i = 0; i < sizeof(rec.reason) - 1; i++) { rec.reason[i] = rs[i]; if (!rs[i]) break; }
    const XtExcFrame *f = info->frame;
    if (f) {
        esp_backtrace_frame_t bt = {.pc = f->pc, .sp = f->a1, .next_pc = f->a0, .exc_frame = (void *)f};
        rec.pc[0] = esp_cpu_process_stack_pc(bt.pc);
        for (int i = 1; i < N_PC && bt.next_pc; i++) {
            if (!esp_backtrace_get_next_frame(&bt)) break;
            rec.pc[i] = esp_cpu_process_stack_pc(bt.pc);
        }
    }
    __real_esp_panic_handler(info);
}

const char *diag_last_screen(void) { return last_ok ? last.screen : ""; }
bool diag_last_hang(void) { return last_ok && last.hang; }

void diag_last(char *b, size_t n)
{
    b[0] = 0;
    if (!last_ok) return;
    size_t o = snprintf(b, n, "%s %s", last.screen, last.phase);
    if (last.panicked && o < n) {
        o += snprintf(b + o, n - o, " | %s %s", last.task, last.reason);
        for (int i = 0; i < N_PC && last.pc[i] && o < n; i++) o += snprintf(b + o, n - o, " %08lx", (unsigned long)last.pc[i]);
    }
}
