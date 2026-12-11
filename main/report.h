// report.h - the bug report: everything the pendant knows about itself, as plain text.
//
// Served by the pendant's own web page (web.c, Info > Bug report) so nothing has to fit in a QR
// code: version, the record of the last restart (diag.c), the state now (memory, tasks and their
// stacks, battery, Wi-Fi, GPS, storage, settings) and the log lines of this run and of the run
// before. After a crash, a hang or a voltage drop the report of the run before is also written
// to the microSD (REPORT_DIR, the last REPORT_KEEP), so it is not lost at the next restart.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define REPORT_DIR  "/sdcard/amulet/.diag"
#define REPORT_KEEP 10

typedef void (*report_out_t)(const char *s, size_t n, void *ctx);

void report_live(report_out_t out, void *ctx);     // the full report of now
void report_save_boot(void);                       // after the microSD is mounted
// the saved reports, newest first ("r012.txt"); returns how many
int  report_saved(char names[][16], int max);
