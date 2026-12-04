// timers.h - the countdown timers (logic in core.c): the list, the named ones kept in the NVS,
// the ring. Checked from the UI tick (every 200 ms, once a second with the screen locked),
// which keeps going in light sleep: no timer of its own.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "core.h"

extern tmr_t g_tmr[TMR_MAX];

void     timers_init(void);           // the saved timers, idle
void     timers_save(void);           // after a saved timer was added, renamed or removed
int64_t  timers_now(void);            // ms on the clock of the timers
pomo_cfg_t timers_pomo(void);         // from the settings
// running timers past their end ring: the first ringing one, -1 when none; *fresh = it just started
int      timers_check(bool *fresh);
void     timers_ring(void);           // the ringtone, for the ring length of the settings
void     timers_quiet(void);          // the ringtone off (the timers stay as they are)
int      timers_volume(void);         // 0..10
int      timers_ring_s(void);
int      timers_ring_len_count(void);
