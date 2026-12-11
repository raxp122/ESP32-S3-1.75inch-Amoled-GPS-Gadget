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
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "core.h"
#include <stdarg.h>
#include "esp_private/panic_internal.h"
#include "xtensa_context.h"
#include "esp_cpu_utils.h"
#include "esp_private/panic_reason.h"
#include "soc/extmem_reg.h"
#include "soc/soc.h"

static const char *TAG = "diag";

#define MAGIC 0xD1A6C0E2u   // a new layout: a new magic (the old record is not read)
#define N_PC 16
#define N_OPC 6
#define N_SCR 3
// tasks whose stack is watched (the smallest free stack seen, every 15 s and at the crash)
static const char *const stk_names[] = {"lvgl", "audio", "esp_timer", "gps", "player", "tiT", "wifi", "ota", "packs"};
#define N_STK (sizeof(stk_names) / sizeof(stk_names[0]))
typedef struct {
    uint32_t magic;
    char screen[20], phase[12];
    uint8_t panicked, hang;
    char task[12], reason[24];
    uint32_t pc[N_PC];
    uint8_t cache_err;               // the cache error interrupt: details below
    uint32_t ilg, mmu_vaddr, mmu_content, acs0, acs1;
    // the raw exception: cause, address, the core that reported it, and where the other core was
    uint32_t exccause, excvaddr, frame_pc;
    int8_t   core, frame_core;
    uint32_t other_pc[N_OPC];
    char other_task[12];
    // registers of the frame, the task that crashed: its TCB, saved top of stack, stack start
    // and free stack (a stack overflow or a broken TCB shows here)
    uint32_t a0, sp, a2, a3, ps, tcb, tos, stk_start, stk_free;
    // context: when, the last input, the screens before, flags, memory and the stacks
    uint32_t up_ms, ev_ms, scr_ms;
    char ev[12];
    char prev[N_SCR][16];
    uint8_t flags;
    uint32_t heap, heap_min, heap_big, psram;
    uint16_t stk[N_STK];
} rec_t;

extern void *g_exc_frames[portNUM_PROCESSORS];   // panic_handler.c: the frame of each core

static RTC_NOINIT_ATTR rec_t rec;   // this run
static rec_t last;                  // the run before
static bool last_ok;
static volatile uint32_t beats;

// the log lines of this run, in PSRAM kept over a restart (EXT_RAM_NOINIT_ATTR): after a crash
// the next start reads them back for the report
#define LOG_SIZE (48 * 1024)
static EXT_RAM_NOINIT_ATTR struct { logring_t r; char buf[LOG_SIZE]; } lr;
static portMUX_TYPE lr_mux = portMUX_INITIALIZER_UNLOCKED;
static char *prev_log;              // the lines of the run before (PSRAM), when it did not power off
static size_t prev_len;

static int log_hook(const char *fmt, va_list ap)
{
    char line[256];
    va_list c;
    va_copy(c, ap);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    if (n > 0) {
        size_t k = n < (int)sizeof(line) ? (size_t)n : sizeof(line) - 1;
        portENTER_CRITICAL_SAFE(&lr_mux);
        logring_add(&lr.r, lr.buf, line, k);
        portEXIT_CRITICAL_SAFE(&lr_mux);
        if (n < (int)sizeof(line)) fputs(line, stdout);
        else n = vprintf(fmt, c);   // too long for the line buffer: the console still gets it all
    }
    va_end(c);
    return n;
}

const char *diag_prev_log(size_t *len)
{
    *len = prev_len;
    return prev_log;
}

size_t diag_log_copy(char *out, size_t n)
{
    // the ring header under the lock, the bytes without it: a line written meanwhile can come
    // out garbled, nothing worse
    logring_t r;
    portENTER_CRITICAL_SAFE(&lr_mux);
    r = lr.r;
    portEXIT_CRITICAL_SAFE(&lr_mux);
    return logring_copy(&r, lr.buf, out, n);
}

void diag_boot(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    last_ok = rec.magic == MAGIC && r != ESP_RST_POWERON;
    if (last_ok) {
        last = rec;
        last.screen[sizeof(last.screen) - 1] = last.phase[sizeof(last.phase) - 1] = 0;
        last.task[sizeof(last.task) - 1] = last.reason[sizeof(last.reason) - 1] = 0;
        last.other_task[sizeof(last.other_task) - 1] = last.ev[sizeof(last.ev) - 1] = 0;
        for (int i = 0; i < N_SCR; i++) last.prev[i][sizeof(last.prev[i]) - 1] = 0;
        ESP_LOGW(TAG, "last run: screen %s phase %s task %s %s pc %08lx %08lx %08lx", last.screen, last.phase,
                 last.task, last.reason, (unsigned long)last.pc[0], (unsigned long)last.pc[1], (unsigned long)last.pc[2]);
    }
    memset(&rec, 0, sizeof(rec));
    rec.magic = MAGIC;
    // the log of the run before: kept unless the board was off (then the memory holds noise)
    if (r != ESP_RST_POWERON && logring_valid(&lr.r, LOG_SIZE)) {
        prev_log = heap_caps_malloc(LOG_SIZE, MALLOC_CAP_SPIRAM);
        if (prev_log) prev_len = logring_copy(&lr.r, lr.buf, prev_log, LOG_SIZE);
    }
    logring_init(&lr.r, LOG_SIZE);
    esp_log_set_vprintf(log_hook);
}

bool diag_last_abnormal(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    return (last_ok && (last.panicked || last.hang)) || r == ESP_RST_PANIC || r == ESP_RST_INT_WDT ||
           r == ESP_RST_TASK_WDT || r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
}

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void copy(char *d, size_t n, const char *s)
{
    size_t i = 0;
    for (; s && s[i] && i < n - 1; i++) d[i] = s[i];
    d[i] = 0;
}

// free memory and the smallest free stack of the watched tasks (not from the panic handler:
// the heap takes locks)
static void sample(void)
{
    rec.heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    rec.heap_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    rec.heap_big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    rec.psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    for (size_t i = 0; i < N_STK; i++) {
        TaskHandle_t h = xTaskGetHandle(stk_names[i]);
        if (!h) continue;
        UBaseType_t f = uxTaskGetStackHighWaterMark(h);
        if (f > 0xFFFF) f = 0xFFFF;
        if (!rec.stk[i] || f < rec.stk[i]) rec.stk[i] = (uint16_t)f;
    }
}

void diag_screen(const char *name)
{
    if (rec.screen[0] && strcmp(rec.screen, name ? name : "")) {
        for (int i = N_SCR - 1; i > 0; i--) memcpy(rec.prev[i], rec.prev[i - 1], sizeof(rec.prev[i]));
        copy(rec.prev[0], sizeof(rec.prev[0]), rec.screen);
    }
    copy(rec.screen, sizeof(rec.screen), name);
    rec.scr_ms = now_ms();
    ESP_LOGI(TAG, "screen %s", rec.screen);
    sample();
}

void diag_event(const char *name)
{
    copy(rec.ev, sizeof(rec.ev), name);
    rec.ev_ms = now_ms();
}

void diag_flag(uint8_t bit, bool on)
{
    if (on) rec.flags |= bit;
    else rec.flags &= ~bit;
}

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
    sample();
    if (beats != seen) { seen = beats; still = 0; return; }
    if (++still * 15 < DIAG_HANG_S) return;
    rec.hang = 1;
    rec.up_ms = now_ms();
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
    // the first panic only (a fault in here would come back with a different story), and
    // nothing that can assert: the addresses first, then the details
    if (!rec.panicked) {
        rec.panicked = 1;
        const XtExcFrame *f = info->frame;
        rec.core = (int8_t)info->core;
        rec.frame_core = f == g_exc_frames[0] ? 0 : f == g_exc_frames[1] ? 1 : -1;
        if (f) {
            rec.exccause = f->exccause;
            rec.excvaddr = f->excvaddr;
            rec.frame_pc = f->pc;
            rec.a0 = f->a0;
            rec.sp = f->a1;
            rec.a2 = f->a2;
            rec.a3 = f->a3;
            rec.ps = f->ps;
            esp_backtrace_frame_t bt = {.pc = f->pc, .sp = f->a1, .next_pc = f->a0, .exc_frame = (void *)f};
            rec.pc[0] = esp_cpu_process_stack_pc(bt.pc);
            for (int i = 1; i < N_PC && bt.next_pc; i++) {
                if (!esp_backtrace_get_next_frame(&bt)) break;
                rec.pc[i] = esp_cpu_process_stack_pc(bt.pc);
            }
            // the cache error: which access went wrong (illegal: no CPU to blame, e.g. an
            // unmapped address or a write to flash-mapped memory)
            if (info->pseudo_excause && f->exccause == PANIC_RSN_CACHEERR) {
                rec.cache_err = 1;
                rec.ilg = REG_READ(EXTMEM_CACHE_ILG_INT_ST_REG);
                rec.mmu_vaddr = REG_READ(EXTMEM_CACHE_MMU_FAULT_VADDR_REG);
                rec.mmu_content = REG_READ(EXTMEM_CACHE_MMU_FAULT_CONTENT_REG);
                rec.acs0 = REG_READ(EXTMEM_CORE0_ACS_CACHE_INT_ST_REG);
                rec.acs1 = REG_READ(EXTMEM_CORE1_ACS_CACHE_INT_ST_REG);
            }
        }
        // the other core (a cache error cannot tell which one made the bad access)
        for (int c = 0; c < portNUM_PROCESSORS; c++) {
            const XtExcFrame *o = g_exc_frames[c];
            if (!o || o == f) continue;
            esp_backtrace_frame_t bt = {.pc = o->pc, .sp = o->a1, .next_pc = o->a0, .exc_frame = (void *)o};
            rec.other_pc[0] = esp_cpu_process_stack_pc(bt.pc);
            TaskHandle_t oh = xTaskGetCurrentTaskHandleForCore(c);
            copy(rec.other_task, sizeof(rec.other_task), oh ? pcTaskGetName(oh) : "?");
            for (int i = 1; i < N_OPC && bt.next_pc; i++) {
                if (!esp_backtrace_get_next_frame(&bt)) break;
                rec.other_pc[i] = esp_cpu_process_stack_pc(bt.pc);
            }
        }
        rec.up_ms = now_ms();
        const char *rs = info->reason ? info->reason : "";
        for (size_t i = 0; i < sizeof(rec.reason) - 1; i++) { rec.reason[i] = rs[i]; if (!rs[i]) break; }
        if (info->core >= 0 && info->core < portNUM_PROCESSORS) {
            TaskHandle_t h = xTaskGetCurrentTaskHandleForCore(info->core);
            rec.tcb = (uint32_t)h;
            // only read through a TCB that looks like internal RAM: it may be the broken thing
            if (h && esp_ptr_internal(h) && esp_ptr_internal((uint8_t *)h + 64)) {
                copy(rec.task, sizeof(rec.task), pcTaskGetName(h));
                rec.tos = *(volatile uint32_t *)h;
                rec.stk_start = (uint32_t)pxTaskGetStackStart(h);
                if (esp_ptr_byte_accessible((void *)rec.stk_start)) rec.stk_free = uxTaskGetStackHighWaterMark(h);
            } else {
                memcpy(rec.task, "?", 2);
            }
        } else {
            memcpy(rec.task, "?", 2);
        }
    }
    __real_esp_panic_handler(info);
}

const char *diag_last_screen(void) { return last_ok ? last.screen : ""; }
bool diag_last_hang(void) { return last_ok && last.hang; }

// the record as lines of text, everything hex unless named (decode the addresses with the
// amulet.elf of the release: xtensa-esp32s3-elf-addr2line -pfiaCe amulet.elf ADDR...)
void diag_last(char *b, size_t n)
{
    b[0] = 0;
    if (!last_ok) return;
    size_t o = 0;
#define P(...) do { if (o < n) o += snprintf(b + o, n - o, __VA_ARGS__); } while (0)
    P("%s %s", last.screen, last.phase);
    for (int i = 0; i < N_SCR && last.prev[i][0]; i++) P(" < %s", last.prev[i]);
    uint32_t up = last.up_ms;
    if (up) P(" | up %lus scr %lus", (unsigned long)(up / 1000), (unsigned long)((up - last.scr_ms) / 1000));
    if (last.ev[0]) P(" ev %s %lums", last.ev, (unsigned long)(up ? up - last.ev_ms : 0));
    P(" fl %x", last.flags);
    if (last.panicked) {
        P("\n%s %s", last.task, last.reason);
        for (int i = 0; i < N_PC && last.pc[i]; i++) P(" %08lx", (unsigned long)last.pc[i]);
        P("\nc%d/%d x%lu pc %08lx va %08lx a0 %08lx sp %08lx a2 %08lx a3 %08lx ps %lx", last.core, last.frame_core,
          (unsigned long)last.exccause, (unsigned long)last.frame_pc, (unsigned long)last.excvaddr,
          (unsigned long)last.a0, (unsigned long)last.sp, (unsigned long)last.a2, (unsigned long)last.a3,
          (unsigned long)last.ps);
        P("\ntcb %08lx tos %08lx stk %08lx free %lu", (unsigned long)last.tcb, (unsigned long)last.tos,
          (unsigned long)last.stk_start, (unsigned long)last.stk_free);
        if (last.other_pc[0]) {
            P("\nother %s", last.other_task);
            for (int i = 0; i < N_OPC && last.other_pc[i]; i++) P(" %08lx", (unsigned long)last.other_pc[i]);
        }
        if (last.cache_err)
            P("\nilg %lx mmu %08lx %lx acs %lx %lx", (unsigned long)last.ilg, (unsigned long)last.mmu_vaddr,
              (unsigned long)last.mmu_content, (unsigned long)last.acs0, (unsigned long)last.acs1);
    }
    P("\nheap %lu min %lu big %lu ps %lu", (unsigned long)last.heap, (unsigned long)last.heap_min,
      (unsigned long)last.heap_big, (unsigned long)last.psram);
    P("\nstk");
    for (size_t i = 0; i < N_STK; i++)
        if (last.stk[i]) P(" %s %u", stk_names[i], last.stk[i]);
#undef P
    if (o >= n) o = n - 1;
    b[o] = 0;
}
