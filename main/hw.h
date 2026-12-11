// hw.h - the optional hardware of this pendant: speaker and GPS (see core.h).
//
// The speaker cannot be detected: Settings > System > Hardware says whether it is wired. The
// GPS is checked once a few seconds after the start (its answer is kept in the NVS, so the
// next start already knows), or forced by the same menu. Apps that need something missing
// leave the home ring; the others stay and simply do without.
#pragma once
#include <stdbool.h>

void hw_init(void);          // after the settings: starts the GPS check in the background
int  hw_now(void);           // HW_* bits of what is there now
int  hw_gps_found(void);     // HW_FOUND_*: the last detection (this run or saved)
