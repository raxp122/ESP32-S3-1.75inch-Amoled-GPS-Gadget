// diag.h - what happened before this start, for Info › Last restart.
//
// Kept in RTC memory (survives a crash or a reset, not a power off):
//  - the screen open and what the LVGL task was doing (a "phase");
//  - after a crash: the task, the exception and the first return addresses (decoded with the
//    amulet.elf of the release: xtensa-esp32s3-elf-addr2line -pfiaCe amulet.elf ADDR...);
//  - a hang: the LVGL task stopped for DIAG_HANG_S seconds (a deadlock nobody else catches)
//    is recorded with its phase and the pendant restarts instead of staying frozen.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DIAG_HANG_S 45

void diag_boot(void);                 // before anything else: takes the record of the last run
void diag_start_watch(void);          // the hang check (after the LVGL task is up)
void diag_screen(const char *name);
void diag_phase(const char *phase);   // a short literal: "timers", "flush", "i2c"...
void diag_event(const char *name);    // the last input event (a literal)
#define DIAG_SCREEN_OFF 1
#define DIAG_AUDIO      2
void diag_flag(uint8_t bit, bool on);  // context bits, shown as "fl" in the record
void diag_beat(void);                 // the LVGL loop is alive
// the record of the last run as text ("" when there was nothing to tell)
void diag_last(char *buf, size_t n);
const char *diag_last_screen(void);
bool diag_last_hang(void);            // the last restart was the hang check
bool diag_last_abnormal(void);        // a crash, a hang, a watchdog or a voltage drop
// the log lines of the run before (NULL after a power on) and a copy of this run's lines
const char *diag_prev_log(size_t *len);
size_t diag_log_copy(char *out, size_t n);
