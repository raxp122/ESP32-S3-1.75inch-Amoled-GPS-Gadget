// vmap.h - draws the vector maps (.amv in /amulet/maps, format in core.h) into an RGB565 frame.
//
// Any zoom (fractional), any rotation: the map is drawn by this code line by line, no LVGL
// transforms. Black background and thin lit lines: the AMOLED lights only what is drawn.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sd.h"

#ifndef MAPS_DIR
#define MAPS_DIR SD_MOUNT "/amulet/maps"   // the simulator points it elsewhere
#endif

#define VMAP_ZMIN 6.0f
#define VMAP_ZMAX 19.0f

typedef struct { char text[40]; int x, y; } vmap_label_t;

int  vmap_load(void);                 // (re)reads the .amv files: how many
void vmap_unload(void);
bool vmap_covers(double lat, double lon);
// draws the area around (lat, lon) at zoom with the map turned by rot degrees (the direction
// that ends up at the top of the screen); street names for the caller to place. false if no
// map has data here (a dim grid is drawn then).
bool vmap_render(uint16_t *buf, int w, int h, double lat, double lon, float zoom, float rot,
                 vmap_label_t *labels, int max_labels, int *n_labels);
