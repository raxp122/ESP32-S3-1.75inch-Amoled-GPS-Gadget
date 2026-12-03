// trail.h - the walked track and the saved places (Trail app), on the microSD.
//
// While recording, a point is added every TRAIL_EVERY_S seconds (when the pendant has moved
// TRAIL_MIN_M) from the GPS task, also with the app closed and the screen off; the track is
// appended to TRAIL_DIR/track.txt as it grows, so a restart keeps it. Places (a parked car...)
// live in TRAIL_DIR/places.txt. Line formats: core.h (geo_pt_format).
#pragma once
#include <stdbool.h>
#include "core.h"
#include "sd.h"

#ifndef TRAIL_DIR
#define TRAIL_DIR SD_MOUNT "/amulet/trail"   // the simulator points it elsewhere
#endif
#define TRAIL_MAX  4000    // 33 h at one point every 30 s
#define PLACES_MAX 24

typedef struct { geo_pt_t p; char name[PLACE_NAME]; } place_t;

void trail_init(void);                 // after the card is mounted (also clears the old maps)

// recording (holds the GPS on); fresh: a new track, else it goes on from the saved one
bool trail_start(bool fresh);
void trail_stop(void);
bool trail_recording(void);
void trail_clear(void);
int  trail_count(void);
const geo_pt_t *trail_points(void);    // trail_count() of them, oldest first
uint32_t trail_started_s(void);        // seconds since this recording started (0: not recording)

int  places_count(void);
const place_t *place_get(int i);
bool place_add(const char *name, double lat, double lon);
void place_delete(int i);
void place_rename(int i, const char *name);   // an empty name keeps the old one
