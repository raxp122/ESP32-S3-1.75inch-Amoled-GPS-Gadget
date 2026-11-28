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

void        gps_start(void);
void        gps_stop(void);
gps_state_t gps_state(void);
// a copy of the latest data; heading < 0 while the direction is not known yet
void        gps_get(gps_info_t *info, float *heading);
