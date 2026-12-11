// gps.h - the GNSS of the -G board and the heading, while an app needs them.
//
// gps_start() takes the LC76G out of reset and turns the gyroscope on; a task reads the NMEA
// once a second and the gyroscope 25 times a second (heading between GPS readings, see
// heading_t in core.h). gps_stop() puts both back to sleep. Without a valid clock the GPS time
// sets it (and the RTC).
#pragma once
#include <stdbool.h>
#include "core.h"

typedef enum { GPS_OFF, GPS_STARTING, GPS_RUNNING, GPS_ABSENT } gps_state_t;

// counted: the GPS stays on until every gps_start() has had its gps_stop() (an app and the
// trail recorder in the background can both hold it)
void        gps_start(void);
void        gps_stop(void);
// called from the GPS task after every reading (about once a second)
void        gps_set_listener(void (*cb)(const gps_info_t *info));
// is there a GPS? HW_FOUND_* (core.h): what this run has seen. gps_detect() wakes the module
// for a moment to ask it (about a second; nothing done while an app has the GPS on)
int         gps_found(void);
int         gps_detect(void);
gps_state_t gps_state(void);
// start commands sent to the receiver since gps_start(), and module resets (diagnostics)
uint32_t    gps_wakes(uint32_t *resets);
// how far the direction can be trusted
typedef enum { HEADING_UNKNOWN, HEADING_STALE, HEADING_GOOD } heading_quality_t;
#define HEADING_STALE_S 60   // no GPS course for this long while turning: walk again to recalibrate

// a copy of the latest data; heading < 0 while the direction is not known yet
void        gps_get(gps_info_t *info, float *heading);
heading_quality_t gps_heading_quality(void);
// how the reads of the module go: reads, empty ones (nothing waiting), I2C errors, the last
// failed step (see board_gps_read)
// code: esp_err_t of the last failure (timeout: the module held the bus, fail: it refused)
void        gps_stats(uint32_t *reads, uint32_t *empty, uint32_t *errors, int *last, int *code);
// the last RMC and GSV sentences as they came (diagnostics)
void        gps_raw(char *rmc, char *gsv, int n);
// the module's last "$PAIR001" answer and the result of writing the last command (0 = sent)
void        gps_cmd_state(char *ack, int n, int *err);
