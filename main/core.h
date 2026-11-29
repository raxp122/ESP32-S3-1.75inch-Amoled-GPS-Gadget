// core.h - pure logic without hardware or ESP-IDF, covered by the native tests in tests/.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- media files ----
 * On the microSD, folder /amulet:
 *   <name>.jpg          still image, 466x466 JPEG (already cropped to the circle by the uploader)
 *   <name>.amj          animation (GIF or video converted by the uploader), see below
 *   .thumb/<name>.jpg   240x240 preview for the gallery
 *
 * AMJ ("Amulet Motion JPEG"), little-endian:
 *   0   "AMJ1"
 *   4   u16 width, u16 height
 *   8   u32 frame count
 *   12  u32 reserved (0)
 *   16  frame index: count x { u32 offset, u32 size, u32 delay_ms }
 *   ... JPEG frames (offsets are from the start of the file)
 */
typedef enum { MEDIA_NONE = 0, MEDIA_IMAGE, MEDIA_ANIM } media_kind_t;

#define AMJ_HEADER     16
#define AMJ_ENTRY      12
#define AMJ_MAX_FRAMES 4000
#define MEDIA_NAME_MAX 40     // without extension

typedef struct { uint32_t offset, size, delay_ms; } amj_frame_t;
typedef struct { uint16_t width, height; uint32_t frames; } amj_info_t;

media_kind_t media_kind(const char *filename);            // from the extension (case-insensitive)
// header check: false if not AMJ, if the count is out of range or the index does not fit in file_size
bool amj_parse_header(const uint8_t *buf, size_t len, uint32_t file_size, amj_info_t *out);
// entry i of the index (buf points at the index, i.e. file offset AMJ_HEADER)
bool amj_entry(const uint8_t *index, uint32_t i, uint32_t file_size, amj_frame_t *out);

// Turns any name into a safe FAT file name base: [A-Za-z0-9_-], at most MEDIA_NAME_MAX chars.
// Returns false (and an empty name) if nothing usable is left.
bool media_safe_name(const char *in, char *out, size_t n);

/* ---- misc ---- */
// "0.1.7", "v0.1.7-3-gabc": > 0 if a is newer than b
int  version_compare(const char *a, const char *b);
// night window [from, to) in hours, wrapping over midnight (23 -> 7). from == to: never.
bool night_active(int hour, int from_h, int to_h);
// URL query parameter (decoded): false if missing
bool query_param(const char *query, const char *key, char *out, size_t n);
// LiPo charge (0-100) estimated from the voltage at rest; 0 for 0 V (no battery)
int  battery_percent_from_volts(float v);
// The percentage to show: the PMU fuel gauge, unless it is missing (-1) or far from the voltage
// estimate (a new battery the gauge has not learned yet, e.g. 0 % at 4.09 V): then the estimate.
// *estimated (in/out, may be NULL): in, whether the last pick was the estimate (the gauge must
// then come within 15 points to take over again); out, whether this one is.
int  battery_percent_pick(int gauge, float volts, bool charging, bool *estimated);
// next index of a shuffled slideshow (never the current one when count > 1)
int  shuffle_next(int cur, int count, uint32_t *seed);

// what pendant mode plays: everything, still images only, animations (GIF / video) only
enum { MEDIA_FILTER_ALL = 0, MEDIA_FILTER_IMAGES, MEDIA_FILTER_ANIM, MEDIA_FILTERS };
bool media_filter_ok(int kind, int filter);
int  media_filter_count(const uint8_t *kinds, int n, int filter);
// the media to start with: `start` if it passes the filter, else the next one that does; -1 if none
int  media_pick_first(const uint8_t *kinds, int n, int start, int filter);
// the media after `cur` among those that pass the filter (in order, or shuffled: never cur
// itself when there is another one); -1 if none passes
int  media_pick_next(const uint8_t *kinds, int n, int cur, int filter, bool shuffle, uint32_t *seed);

/* ---- calendar ----
 * Gregorian dates, years 1900-2199. Weekday 0 = Monday ... 6 = Sunday. */
typedef struct { int16_t y; uint8_t m, d; } date_t;   // m 1-12, d 1-31

bool    date_leap(int y);
int     date_days_in_month(int y, int m);
int     date_weekday(date_t d);
int     date_yday(date_t d);                  // 1 = 1 January
int     date_iso_week(date_t d);              // 1-53
int32_t date_to_days(date_t d);               // days since 1970-01-01
date_t  date_from_days(int32_t days);
date_t  date_add_days(date_t d, int n);
date_t  date_add_months(date_t d, int n);     // the day is clamped (31 Jan + 1 = 28/29 Feb)
date_t  date_add_years(date_t d, int n);      // 29 Feb -> 28 Feb
date_t  date_clamp(date_t d);                 // into the supported range, valid day
date_t  date_easter(int y);
// Italian national non-working day (Sundays are not counted here)
bool    date_holiday_it(date_t d);
date_t  date_next_holiday_it(date_t d);       // the first one after d

/* ---- asset packs ----
 * The files of an app that live on the microSD (images, texts), built by the CI and attached to
 * every release as <app>.amp; the pendant downloads one and unpacks it into /amulet/apps/<app>/.
 *   "AMP1"
 *   entries: u16 name length, name (relative path), u32 size, data      (little-endian)
 *   end:     u16 0
 * Names: [a-z0-9_.-] and "/" between parts, no "..", no leading "/" or ".", at most 63 chars. */
#define PACK_NAME_MAX 63

bool pack_name_ok(const char *name);

typedef struct {
    bool (*open)(void *ctx, const char *name, uint32_t size);   // a new file starts
    bool (*write)(void *ctx, const uint8_t *data, size_t n);    // its bytes, in pieces
    bool (*close)(void *ctx);                                   // it is complete
} pack_cb_t;

typedef struct {
    int      st;                    // parser state
    uint8_t  hdr[4];
    int      hn;                    // bytes of hdr[] filled
    char     name[PACK_NAME_MAX + 1];
    uint16_t nlen;
    uint32_t left;                  // bytes of the current file still to come
    uint32_t files;                 // completed files
    bool     done;                  // the end marker was read
} pack_reader_t;

void pack_reader_init(pack_reader_t *r);
// feeds the next bytes of the pack (any split); false on a malformed pack or a callback failure
bool pack_feed(pack_reader_t *r, const uint8_t *buf, size_t n, const pack_cb_t *cb, void *ctx);

/* ---- GPS ----
 * NMEA from the LC76G of the -G board: position, altitude, speed, course, satellites, UTC. */
typedef struct {
    bool     fix;                 // valid position (RMC status A or GGA quality > 0)
    double   lat, lon;            // degrees, south / west negative
    float    alt_m, hdop;
    float    speed_kmh;           // RMC
    float    course;              // degrees from north, clockwise (RMC); valid when course_ok
    bool     course_ok;
    uint8_t  sats_used, sats_view;   // view: all constellations, from the GSV of the last second
    uint8_t  snr_max;             // the strongest satellite of the last second, dB-Hz (0: none heard)
    bool     time_ok, date_ok;
    uint8_t  hh, mm, ss, day, mon;
    uint16_t year;
    uint32_t sentences, bad;      // valid sentences, bad checksums
} gps_info_t;

typedef struct { gps_info_t info; char buf[120]; uint8_t n; bool in_line; uint16_t acc_view; uint8_t acc_snr; } nmea_t;

void   nmea_init(nmea_t *p);
void   nmea_feed(nmea_t *p, const char *data, size_t len);   // any chunks, noise in between is skipped
bool   nmea_checksum_ok(const char *sentence);               // "$....*HH"
// "$" body "*HH\r\n" into out: a command for the module (e.g. body "PAIR002")
void   nmea_build(const char *body, char *out, size_t n);
double nmea_coord(const char *value, const char *hemi);      // "4807.038","N" -> 48.1173

/* Heading without a magnetometer: the gyroscope turn rate around the vertical (from gravity)
 * keeps the direction between GPS readings; while walking the GPS course pulls it back and
 * also learns the gyroscope drift (bias) and, from the first turns, which way the gyroscope
 * turns (sign). Standing still, the drift is learned from the gyroscope alone. */
typedef struct {
    float yaw;           // degrees from north, clockwise
    float bias;          // gyroscope drift around the vertical, deg/s
    float sign;          // +1 / -1: gyroscope direction relative to the compass
    bool  known;         // the first course has set the direction
    float since_course;  // gyroscope turn since the last course (for the sign check)
    float last_course;
    int   votes;         // sign check: + agrees, - disagrees
} heading_t;

#define HEADING_MIN_KMH 2.5f    // slower than this the GPS course is noise

float wrap360(float a);
float wrap180(float a);
// turn rate around the vertical, deg/s clockwise seen from above: gyro (deg/s) and accel (g)
// in the same axes; the accelerometer gives the vertical while the pendant is not jolted
float heading_rate(const float gyro[3], const float accel[3]);
void  heading_init(heading_t *h);
void  heading_gyro(heading_t *h, float rate_dps, float dt);
void  heading_course(heading_t *h, float course, float speed_kmh);
void  heading_still(heading_t *h, float rate_dps, float dt);   // not moving: learn the drift

/* map tiles: Web Mercator, 256 px tiles at zoom z (as OpenStreetMap) */
void   map_project(double lat, double lon, int z, double *px, double *py);   // global pixels
double geo_distance_m(double lat1, double lon1, double lat2, double lon2);

/* ---- vector maps ----
 * One .amv file per area (tools/maps/make_vector.py, from OpenStreetMap), little-endian:
 *   0   "AMV1"
 *   4   u32 tile count
 *   8   i32 south, west, north, east (degrees x 1e6)
 *   24  u32 data date (YYYYMMDD)
 *   28  u32 reserved
 *   32  index: count x { u8 level, u8 0, u16 0, u32 x, u32 y, u32 offset, u32 size },
 *       sorted by level, x, y (level = the Web Mercator zoom of the tile: 8, 11 or 14)
 *   ... tile blobs
 * A tile blob:
 *   varint name count, then each name: varint length, UTF-8 bytes
 *   varint feature count, then each feature:
 *     u8 kind (AMV_*), u8 flags (bit 0: has a name, bit 1: closed area)
 *     [varint name index]
 *     varint point count, then points as zigzag varint deltas from (0, 0), in 1/4096 of the
 *     tile (lines are clipped a little outside the tile, so values can be slightly < 0 or > 4096)
 */
enum { AMV_MOTORWAY = 0, AMV_PRIMARY, AMV_SECONDARY, AMV_TERTIARY, AMV_STREET, AMV_SERVICE, AMV_PATH,
       AMV_RAIL, AMV_RIVER, AMV_STREAM, AMV_WATER, AMV_GREEN, AMV_BUILDING, AMV_KINDS };
#define AMV_HEADER 32
#define AMV_ENTRY  20
#define AMV_UNITS  4096

typedef struct { uint8_t level; uint32_t x, y, offset, size; } amv_entry_t;
typedef struct { uint32_t count, date; int32_t s, w, n, e; } amv_header_t;

bool amv_parse_header(const uint8_t *b, size_t len, uint32_t file_size, amv_header_t *out);
// entry i of an index already in memory (index = file bytes from AMV_HEADER)
void amv_entry(const uint8_t *index, uint32_t i, amv_entry_t *out);
// binary search: the entry of tile (level, x, y), -1 if the file does not have it
int  amv_find(const uint8_t *index, uint32_t count, int level, uint32_t x, uint32_t y);

typedef struct {
    const uint8_t *p, *end;
    const uint8_t *names;      // start of the name table
    uint32_t n_names, left;    // names, features still to read
    bool bad;
} amv_tile_t;

typedef struct {
    uint8_t kind;
    bool area, named;
    const uint8_t *name;       // UTF-8, not 0-terminated
    uint32_t name_len;
    uint32_t n;                // points (only the first `max` are stored)
} amv_feature_t;

bool amv_tile_open(amv_tile_t *t, const uint8_t *blob, size_t len);
// next feature: its points go into xy[2 * i], xy[2 * i + 1] (max points); false at the end or
// on a damaged blob (t->bad)
bool amv_next(amv_tile_t *t, amv_feature_t *f, int16_t *xy, uint32_t max);

/* ---- map catalog ----
 * catalog.txt of the "maps" release (tools/maps/build_catalog.py), one map per line:
 *   continent|country|area|file|bytes|date        ('#' starts a comment)
 * parsed in place (the text is cut into strings). */
typedef struct { char *continent, *country, *area, *file; uint64_t bytes; uint32_t date; } map_entry_t;

int  catalog_parse(char *text, map_entry_t *out, int max);
// case-insensitive substring (ASCII letters; anything else compared as is); "" matches all
bool text_match(const char *hay, const char *needle);
// "312 MB", "1.4 GB", "850 KB"
void fmt_bytes(uint64_t n, char *buf, size_t len);

/* ---- dice ----
 * A roll: count dice with `sides` faces, plus a modifier. Advantage / disadvantage roll every
 * die twice and keep the higher / lower one (for 1d20 it is the D&D rule). drop_lowest drops
 * that many of the lowest kept dice (ability scores: 4d6, drop the lowest). */
#define DICE_MAX 20
// DICE_DH*: Daggerheart duality roll, 2d12 Hope and Fear (count and sides are ignored), plus
// a d6 added (advantage) or taken away (disadvantage), plus the modifier
enum { DICE_NORMAL = 0, DICE_ADV, DICE_DIS, DICE_DH, DICE_DH_ADV, DICE_DH_DIS, DICE_MODES };
enum { DH_NONE = -1, DH_HOPE = 0, DH_FEAR, DH_CRIT };

typedef struct {
    uint8_t count;        // 1..DICE_MAX
    uint8_t sides;        // 2..100
    int8_t  mod;          // -99..99
    uint8_t mode;         // DICE_NORMAL / DICE_ADV / DICE_DIS
    uint8_t drop_lowest;  // < count
} dice_spec_t;

typedef struct {
    uint8_t n;                       // dice in val[] (count, or 2 x count with adv/dis)
    uint8_t val[DICE_MAX * 2];
    uint8_t kept[DICE_MAX * 2];      // 1 = counts in the total
    int     total;
    bool    crit, fumble;            // d20: a kept natural 20 / natural 1; Daggerheart: crit = doubles
    int8_t  dh;                      // Daggerheart: DH_HOPE / DH_FEAR / DH_CRIT, else DH_NONE
    uint8_t hope, fear, d6;          // Daggerheart dice (d6 = 0 without advantage/disadvantage)
} dice_result_t;

typedef uint32_t (*dice_rng_t)(void *ctx);   // 32 random bits

dice_spec_t dice_clamp(dice_spec_t s);
// uniform 1..sides without modulo bias
int  dice_one(int sides, dice_rng_t rng, void *ctx);
void dice_roll(const dice_spec_t *s, dice_rng_t rng, void *ctx, dice_result_t *r);
// "2d20+3", "d20 ADV" style is up to the UI: this writes "2d20+3" / "d100" / "4d6-1"
void dice_format(const dice_spec_t *s, char *buf, size_t n);
// the kept / dropped dice as text: "14 9" with dropped ones in parentheses: "14 (9)"
void dice_breakdown(const dice_result_t *r, char *buf, size_t n);
int  dice_ability_mod(int score);   // D&D: (score - 10) / 2, rounded down
bool dice_is_dh(const dice_spec_t *s);
