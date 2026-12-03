// trail.c - see trail.h
#include "trail.h"
#include "gps.h"
#include "power.h"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "trail";

#define TRACK_FILE  TRAIL_DIR "/track.txt"
#define PLACES_FILE TRAIL_DIR "/places.txt"
#define OLD_MAPS    SD_MOUNT "/amulet/maps"   // vector maps of earlier versions

static geo_pt_t *pts;              // PSRAM, TRAIL_MAX
static volatile int n_pts;         // written by the GPS task, read by the UI
static bool loaded;
static volatile bool recording;
static int64_t last_add_us, started_us;
static place_t places[PLACES_MAX];
static int n_places;
static bool places_loaded;

static uint32_t now_unix(void) { return power_time_valid() ? (uint32_t)time(NULL) : 0; }

void trail_init(void)
{
    // the vector maps are gone: their files (tens of MB each) leave the card
    DIR *d = opendir(OLD_MAPS);
    if (!d) return;
    struct dirent *e;
    char p[300];
    int n = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof(p), OLD_MAPS "/%s", e->d_name);
        if (remove(p) == 0) n++;
    }
    closedir(d);
    rmdir(OLD_MAPS);
    ESP_LOGI(TAG, "old maps removed (%d files)", n);
}

static void load_track(void)
{
    if (loaded) return;
    if (!pts) pts = heap_caps_malloc(TRAIL_MAX * sizeof(geo_pt_t), MALLOC_CAP_SPIRAM);
    if (!pts) return;
    loaded = true;
    int n = 0;
    FILE *f = fopen(TRACK_FILE, "r");
    char line[96];
    while (f && n < TRAIL_MAX && fgets(line, sizeof(line), f))
        if (geo_pt_parse(line, &pts[n], NULL, 0)) n++;
    if (f) fclose(f);
    n_pts = n;
}

int trail_count(void) { load_track(); return n_pts; }
const geo_pt_t *trail_points(void) { load_track(); return pts; }
bool trail_recording(void) { return recording; }
uint32_t trail_started_s(void) { return recording ? (uint32_t)((esp_timer_get_time() - started_us) / 1000000) : 0; }

// from the GPS task, about once a second
static void on_fix(const gps_info_t *g)
{
    if (!recording || !pts || !g->fix || g->hdop > 5) return;   // over ~25 m off: wait for better
    int n = n_pts;
    if (n >= TRAIL_MAX) return;
    int64_t now = esp_timer_get_time();
    uint32_t now_s = (uint32_t)(now / 1000000);
    // the last point, timed by the monotonic clock (the real clock may be unset); right after
    // a start only the distance from the saved track counts
    geo_pt_t last = n ? pts[n - 1] : (geo_pt_t){0};
    last.t = last_add_us ? (uint32_t)(last_add_us / 1000000) : now_s - TRAIL_EVERY_S;
    if (!trail_should_add(n ? &last : NULL, g->lat, g->lon, now_s, TRAIL_EVERY_S, TRAIL_MIN_M)) {
        if (!last_add_us) last_add_us = now;   // standing at the old end: the 30 s start now
        return;
    }
    geo_pt_t p = {g->lat, g->lon, now_unix()};
    char line[96];
    geo_pt_format(&p, NULL, line, sizeof(line));
    power_hold(true);   // the card is written from this task: no light sleep meanwhile
    mkdir(TRAIL_DIR, 0775);
    FILE *f = fopen(TRACK_FILE, "a");
    if (f) { fputs(line, f); fclose(f); }
    power_hold(false);
    pts[n] = p;
    n_pts = n + 1;   // after the point is in place: the UI reads up to n_pts
    last_add_us = now;
}

bool trail_start(bool fresh)
{
    load_track();
    if (!pts) return false;
    if (fresh) {
        if (recording) trail_stop();
        n_pts = 0;
        remove(TRACK_FILE);
    }
    if (recording) return true;
    last_add_us = 0;
    started_us = esp_timer_get_time();
    recording = true;
    gps_set_listener(on_fix);
    gps_start();
    ESP_LOGI(TAG, "recording (%d points so far)", n_pts);
    return true;
}

void trail_stop(void)
{
    if (!recording) return;
    recording = false;
    gps_stop();
    ESP_LOGI(TAG, "stopped, %d points", n_pts);
}

void trail_clear(void)
{
    trail_stop();
    n_pts = 0;
    loaded = pts != NULL;
    remove(TRACK_FILE);
}

/* ---------------- places ---------------- */

static void load_places(void)
{
    if (places_loaded) return;
    places_loaded = true;
    n_places = 0;
    FILE *f = fopen(PLACES_FILE, "r");
    char line[128];
    while (f && n_places < PLACES_MAX && fgets(line, sizeof(line), f)) {
        place_t *p = &places[n_places];
        if (geo_pt_parse(line, &p->p, p->name, sizeof(p->name))) n_places++;
    }
    if (f) fclose(f);
}

static void save_places(void)
{
    mkdir(TRAIL_DIR, 0775);
    FILE *f = fopen(PLACES_FILE ".tmp", "w");
    if (!f) return;
    char line[128];
    for (int i = 0; i < n_places; i++) {
        geo_pt_format(&places[i].p, places[i].name, line, sizeof(line));
        fputs(line, f);
    }
    if (fclose(f) == 0) {
        remove(PLACES_FILE);
        rename(PLACES_FILE ".tmp", PLACES_FILE);
    }
}

int places_count(void) { load_places(); return n_places; }
const place_t *place_get(int i) { load_places(); return i >= 0 && i < n_places ? &places[i] : NULL; }

static void clean_name(char *name)
{
    for (char *c = name; *c; c++) if (*c == ',' || *c == '\n' || *c == '\r') *c = ' ';
}

void place_rename(int i, const char *name)
{
    load_places();
    if (i < 0 || i >= n_places || !name[0]) return;
    strlcpy(places[i].name, name, sizeof(places[i].name));
    clean_name(places[i].name);
    save_places();
}

bool place_add(const char *name, double lat, double lon)
{
    load_places();
    if (n_places >= PLACES_MAX) return false;
    place_t *p = &places[n_places++];
    p->p = (geo_pt_t){lat, lon, now_unix()};
    strlcpy(p->name, name, sizeof(p->name));
    clean_name(p->name);
    save_places();
    return true;
}

void place_delete(int i)
{
    load_places();
    if (i < 0 || i >= n_places) return;
    memmove(&places[i], &places[i + 1], (n_places - i - 1) * sizeof(place_t));
    n_places--;
    save_places();
}
