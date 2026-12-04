// timers.c - see timers.h
#include "timers.h"
#include "audio.h"
#include "settings.h"
#include <string.h>
#include "esp_timer.h"

tmr_t g_tmr[TMR_MAX];

// what the NVS keeps of a saved timer
typedef struct {
    char     name[TMR_NAME];
    uint32_t total_s;
    uint8_t  kind, pad[3];
} saved_t;

static const uint16_t ring_secs[] = {60, 30, 120, 300};

int timers_ring_len_count(void) { return sizeof(ring_secs) / sizeof(ring_secs[0]); }
int timers_ring_s(void) { return ring_secs[g_set.ring_len % timers_ring_len_count()]; }
int timers_volume(void) { return g_set.sound_quiet > 10 ? 0 : 10 - g_set.sound_quiet; }
int64_t timers_now(void) { return esp_timer_get_time() / 1000; }

pomo_cfg_t timers_pomo(void)
{
    return (pomo_cfg_t){g_set.pomo_work ? g_set.pomo_work : 25, g_set.pomo_short ? g_set.pomo_short : 5,
                        g_set.pomo_long ? g_set.pomo_long : 15, 4};
}

void timers_init(void)
{
    saved_t s[TMR_MAX];
    memset(g_tmr, 0, sizeof(g_tmr));
    if (!settings_blob_load("timers", s, sizeof(s))) return;
    for (int i = 0; i < TMR_MAX; i++) {
        if (!s[i].name[0] || !s[i].total_s) continue;
        tmr_t *t = &g_tmr[i];
        memcpy(t->name, s[i].name, TMR_NAME);
        t->name[TMR_NAME - 1] = 0;
        t->total_s = s[i].total_s > TMR_MAX_S ? TMR_MAX_S : s[i].total_s;
        t->kind = s[i].kind == TMR_POMO ? TMR_POMO : TMR_PLAIN;
        t->saved = 1;
        t->state = TMR_IDLE;
    }
}

void timers_save(void)
{
    saved_t s[TMR_MAX];
    memset(s, 0, sizeof(s));
    int n = 0;
    for (int i = 0; i < TMR_MAX; i++) {
        const tmr_t *t = &g_tmr[i];
        if (t->state == TMR_FREE || !t->saved) continue;
        memcpy(s[i].name, t->name, TMR_NAME);
        // a pomodoro keeps its first phase; a plain timer the time it was set to
        s[i].total_s = t->kind == TMR_POMO ? 25 * 60 : t->total_s;
        s[i].kind = t->kind;
        n++;
    }
    settings_blob_save("timers", s, n ? sizeof(s) : 0);
}

int timers_check(bool *fresh)
{
    int k = tmr_expire(g_tmr, TMR_MAX, timers_now());
    if (fresh) *fresh = k > 0;
    return tmr_first(g_tmr, TMR_MAX, TMR_RINGING);
}

void timers_ring(void) { audio_ring(g_set.sound_tone % ringtone_count(), timers_volume(), timers_ring_s()); }
void timers_quiet(void) { audio_stop(); }
