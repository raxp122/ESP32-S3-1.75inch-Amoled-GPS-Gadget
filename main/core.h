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
    uint8_t  sats_heard;          // of those in view, how many are heard (a signal in the last second)
} gps_info_t;

typedef struct { gps_info_t info; char buf[120]; uint8_t n; bool in_line; uint16_t acc_view, acc_heard; uint8_t acc_snr; } nmea_t;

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

double geo_distance_m(double lat1, double lon1, double lat2, double lon2);
// compass bearing from point 1 to point 2: 0 = north, clockwise, 0..360
double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2);

/* ---- trail (Trail app): a point every TRAIL_EVERY_S while walking, saved places ----
 * One per line on the microSD: "lat,lon,time" (track) or "lat,lon,time,name" (places),
 * degrees with 6 decimals, time in Unix seconds (0 if the clock is not set). */
#define TRAIL_EVERY_S 30
#define TRAIL_MIN_M   8          // closer than this to the last point: not worth a new one
#define TRAIL_REACH_M 20         // a point counts as reached this close
#define PLACE_NAME    32
typedef struct { double lat, lon; uint32_t t; } geo_pt_t;

// name: NULL for a track point; commas and line breaks in it become spaces
int  geo_pt_format(const geo_pt_t *p, const char *name, char *buf, size_t n);
// name may be NULL; false on a malformed line
bool geo_pt_parse(const char *line, geo_pt_t *p, char *name, size_t name_n);
// a new track point now? (time since the last one and distance from it; last NULL: yes)
bool trail_should_add(const geo_pt_t *last, double lat, double lon, uint32_t now_s, uint32_t every_s, double min_m);
// the index of the point nearest to (lat, lon), -1 if none
int  geo_nearest(const geo_pt_t *pts, int n, double lat, double lon);
// going back along a track toward pts[0]: the point to walk to after cur. The first point
// (from the start) within reach_m is reached and the one before it becomes the target (so a
// shortcut skips ahead); -1 = back at the start; cur when nothing is in reach
int  backtrack_next(const geo_pt_t *pts, int n, int cur, double lat, double lon, double reach_m);
// length of the track from point a to point b (a <= b)
double track_length_m(const geo_pt_t *pts, int a, int b);
// "850 m", "1.2 km", "12 km"
void fmt_distance(double m, char *buf, size_t len);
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
    uint8_t n20, n1, kept_n;         // d20: how many kept natural 20s / 1s, and kept dice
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

/* Saved rolls with a name ("Fireball", "Longsword"), in the order the player keeps them. */
#define DSAVED_MAX  24
#define DSAVED_NAME 24
typedef struct { char name[DSAVED_NAME]; dice_spec_t spec; } dice_saved_t;
typedef struct { uint8_t n; dice_saved_t e[DSAVED_MAX]; } dice_saved_list_t;
// the name as kept: spaces trimmed, cut on a character boundary; empty: the roll itself ("2d6+3")
void dsaved_name(char *dst, const char *src, const dice_spec_t *spec);
int  dsaved_add(dice_saved_list_t *l, const char *name, const dice_spec_t *spec);   // index, -1 full
void dsaved_del(dice_saved_list_t *l, int i);
int  dsaved_move(dice_saved_list_t *l, int i, int dir);   // one place up (-1) / down (+1): new index
int  dsaved_find(const dice_saved_list_t *l, const dice_spec_t *spec);   // -1: not saved
void dsaved_fix(dice_saved_list_t *l);   // after loading: count and names made safe

/* The last rolls (newest first), kept across restarts. */
#define DHIST_MAX 30
typedef struct { dice_spec_t spec; dice_result_t res; } dice_hist_entry_t;
typedef struct { uint8_t n; dice_hist_entry_t e[DHIST_MAX]; } dice_hist_t;
void dhist_push(dice_hist_t *h, const dice_spec_t *spec, const dice_result_t *r);

/* Taps in a quick row on the same spot (a triple tap opens the menu): the count so far. */
#define TAPS_GAP_MS 450
#define TAPS_DIST   80
typedef struct { uint32_t t; int x, y; uint8_t n; } tap_burst_t;
int  tap_burst_add(tap_burst_t *b, uint32_t now_ms, int x, int y);

/* A game screen (the dice) stays usable without unlocking: dimmed after a short pause, off
 * (a touch wakes it) after the longer one, locked (only PWR) after a long time off. */
enum { GAME_BRIGHT, GAME_DIM, GAME_OFF };
#define GAME_DIM_MS   20000
#define GAME_LOCK_MS  (10 * 60 * 1000)
int  game_screen_state(uint32_t idle_ms, uint32_t dim_ms, uint32_t off_ms);   // off_ms 0: never off
// the dice setting in minutes (0: the default 5, 255: never) as milliseconds (0: never)
uint32_t game_off_ms(uint8_t setting);

/* Every die ever rolled, counted per face, to check that the dice are fair: the mean of each
 * die against the expected (sides + 1) / 2, a chi-square test of the faces, a luck score. */
#define DSTAT_TYPES 7                         // d4 d6 d8 d10 d12 d20 d100
#define DSTAT_FACES (4 + 6 + 8 + 10 + 12 + 20 + 100)
typedef struct { uint32_t face[DSTAT_FACES]; } dice_stats_t;
extern const uint8_t dstat_sides[DSTAT_TYPES];
int      dstat_type(int sides);               // index in dstat_sides, -1 for another die
void     dstat_add(dice_stats_t *s, int sides, int value);
// a whole roll: every die thrown counts (also the ones advantage drops), Daggerheart's d12 and d6
void     dstat_add_roll(dice_stats_t *s, const dice_spec_t *spec, const dice_result_t *r);
uint32_t dstat_count(const dice_stats_t *s, int sides);   // sides 0: all dice
double   dstat_mean(const dice_stats_t *s, int sides);    // 0 when none
// how far above (+) or below (-) the expected total, in standard deviations; sides 0: all dice
double   dstat_z(const dice_stats_t *s, int sides);
// 0..100: 50 is exactly average, 84 one standard deviation above, 16 one below
int      dstat_luck(const dice_stats_t *s);
// chi-square test of the faces: the probability that a fair die gives faces this uneven;
// -1 when there are too few rolls to tell (fewer than 5 per face)
double   dstat_fair_p(const dice_stats_t *s, int sides);

/* ---- timers ----
 * Countdown timers on the monotonic clock (milliseconds since boot, it keeps going in light
 * sleep). A timer with a name is "saved": it stays in the list (idle) after it rang and can be
 * started again; one without a name goes away once dismissed. A pomodoro moves through work
 * and breaks: dismissing the ring of one phase starts the next. */
#define TMR_MAX     10
#define TMR_NAME    24
#define TMR_MAX_S   (24 * 3600)
enum { TMR_FREE = 0, TMR_IDLE, TMR_RUNNING, TMR_PAUSED, TMR_RINGING };
enum { TMR_PLAIN = 0, TMR_POMO };
enum { POMO_WORK = 0, POMO_SHORT, POMO_LONG };

typedef struct {
    uint8_t  state;          // TMR_*
    uint8_t  kind;           // TMR_PLAIN / TMR_POMO
    uint8_t  saved;          // has a name, kept in the NVS
    uint8_t  phase;          // pomodoro: POMO_*
    uint8_t  round;          // pomodoro: work sessions finished
    uint32_t total_s;        // the duration set (pomodoro: of the current phase)
    int64_t  end_ms;         // RUNNING: when it ends; RINGING: when it ended
    uint32_t left_ms;        // PAUSED: what is left
    char     name[TMR_NAME];
} tmr_t;

typedef struct { uint16_t work_min, short_min, long_min; uint8_t rounds; } pomo_cfg_t;

// a new running timer in a free slot: its index, -1 when the list is full
int      tmr_new(tmr_t *t, int n, uint32_t secs, int kind, const pomo_cfg_t *pc, int64_t now);
int64_t  tmr_left_ms(const tmr_t *t, int64_t now);
// how far it has gone, 0..1000 (for a ring)
int      tmr_progress(const tmr_t *t, int64_t now);
void     tmr_start(tmr_t *t, const pomo_cfg_t *pc, int64_t now);   // idle (or anything): from the top
void     tmr_pause(tmr_t *t, int64_t now);
void     tmr_resume(tmr_t *t, int64_t now);
// more time: running / paused get it on top, a ringing one starts again with it (snooze)
void     tmr_add(tmr_t *t, int secs, int64_t now);
// running timers past their end start ringing: how many did now
int      tmr_expire(tmr_t *t, int n, int64_t now);
// off: a saved timer goes back to idle (full time), any other one is freed
void     tmr_stop(tmr_t *t);
// a pomodoro's next phase starts (after work a break, the long one every `rounds` sessions)
void     tmr_next(tmr_t *t, const pomo_cfg_t *pc, int64_t now);
uint32_t pomo_phase_s(const pomo_cfg_t *pc, int phase);
// the list as shown: ringing first, then running / paused by time left, then the idle ones
int      tmr_order(const tmr_t *t, int n, int64_t now, int *out);
int      tmr_soonest(const tmr_t *t, int n, int64_t now);   // the running one ending first, -1
int      tmr_first(const tmr_t *t, int n, int state);       // the first in that state, -1
int      tmr_count(const tmr_t *t, int n, int state);       // -1: every used slot
// the bezel: coarser steps for longer times (10 s under a minute ... 15 min over two hours)
uint32_t tmr_dial(uint32_t secs, int dir);
// "4:05", "1:02:03" (seconds rounded up, so it never shows 0:00 while running)
void     tmr_fmt(int64_t ms, char *buf, size_t n);
// "45 s", "25 min", "1 h 30 min"
void     tmr_fmt_dur(uint32_t secs, char *buf, size_t n);

/* ---- sound: a small synthesiser for the ringtones (mono, 16-bit) ---- */
enum { WAVE_BELL = 0, WAVE_SOFT, WAVE_BEEP };
typedef struct {
    uint16_t hz;             // 0 = a rest
    uint16_t hz2;            // the pitch it slides to (0 = steady)
    uint16_t ms;
    uint8_t  vol;            // 0..100
    uint8_t  wave;           // WAVE_*
} note_t;

typedef struct {
    const note_t *notes;
    int      count, idx;
    uint32_t pos, len;       // samples into the note, its length
    float    ph, ph2, ph3;   // phases of the partials (0..1)
    float    env;
    int      rate;
} synth_t;

int      ringtone_count(void);
const note_t *ringtone(int i, int *count);
uint32_t ringtone_ms(int i);                  // one pass of the melody
void     synth_start(synth_t *s, const note_t *notes, int count, int rate);
// fills out[] with up to `frames` samples at peak amplitude `amp`: how many (fewer at the end)
int      synth_fill(synth_t *s, int16_t *out, int frames, int amp);
// the volume steps 0..10 as an amplitude (perceived loudness grows by the square)
int      sound_amp(int level);

/* ---- Morse code (from the old Gadget's trainer) ----
 * ITU timing: dot = 1 unit, dash = 3, gap inside a letter = 1, between letters = 3, between
 * words = 7; unit in ms = 1200 / words per minute. Farnsworth spacing keeps the letters fast
 * and stretches only the gaps between them (the way to learn). */
#define MORSE_KOCH  "KMRSUAPTLOWI.NJEF0Y,VG5/Q9ZH38B?427C1D6X"   // order of the Koch method
#define KOCH_N      40

const char *morse_code(char c);          // ".-" for 'A' (any case); NULL when there is none
char morse_char(const char *code);       // the other way; 0 when the code does not exist
int  morse_count(void);
char morse_nth(int i);
// ".-" -> "• —" (UTF-8, for the screen)
void morse_pretty(const char *code, char *out, size_t n);
// what to play: durations in ms, > 0 a tone, < 0 silence; how many were written. Accented
// letters go without the accent, characters without a code are skipped.
int  morse_timeline(const char *text, int char_wpm, int eff_wpm, int16_t *out, int max);
// the same as notes for the synthesiser (a soft sine at hz)
int  morse_notes(const char *text, int char_wpm, int eff_wpm, int hz, note_t *out, int max);

// decoding from the key timing: the speed follows whoever sends
typedef struct {
    float   unit;          // estimated dot length (ms)
    char    cur[8];        // signs of the letter being sent
    int16_t dur[8];        // and their lengths (classified when the letter ends)
    int     n;
    char    text[200];     // what was decoded (the last characters)
    int     len;
    bool    word_done;     // the word gap is in already
    char    last;          // the last character ('?' for a code that does not exist)
    bool    got;           // a new character (cleared by the reader)
} morse_dec_t;

void md_init(morse_dec_t *d, int wpm);
void md_mark(morse_dec_t *d, int ms);   // a tone of ms just ended
void md_gap(morse_dec_t *d, int ms);    // silence for ms so far (call it while it lasts)
void md_clear(morse_dec_t *d);
int  md_wpm(const morse_dec_t *d);
void md_signs(const morse_dec_t *d, char *out, size_t n);   // the letter being sent, as ".-"

// the Koch course: letters open one at a time, at 90 % over the last 20 answers
typedef struct {
    uint8_t  level;            // letters open (2..KOCH_N)
    uint8_t  ok[KOCH_N], tot[KOCH_N];
    uint32_t recent;           // the last answers, bit 1 = right
    uint8_t  recent_n;
} koch_t;

void koch_init(koch_t *k);
// the next letter (index in MORSE_KOCH): the newest one often, then the ones that go wrong;
// never the same as prev twice in a row (when there is a choice)
int  koch_pick(const koch_t *k, int prev, uint32_t (*rnd)(void));
// counts an answer: true when it opened a new letter
bool koch_answer(koch_t *k, int idx, bool right);
int  koch_recent_pct(const koch_t *k);

/* ---------------- optional hardware ---------------- */
// Not every pendant has the speaker and the GPS wired. The speaker cannot be detected (the
// codec is on every board, the speaker only hangs off its amplifier): a setting says it. The
// GPS can (it answers on I2C): automatic, or forced by a setting.
enum { HW_SPEAKER = 1, HW_GPS = 2 };                       // what an app needs (bits)
enum { HW_GPS_AUTO = 0, HW_GPS_YES, HW_GPS_NO };           // the GPS setting
enum { HW_FOUND_UNKNOWN = 0, HW_FOUND_YES, HW_FOUND_NO };  // what the detection found
// the hardware there, as HW_* bits. In automatic mode a GPS not checked yet counts as there.
int  hw_present(bool no_speaker, int gps_setting, int gps_found);
bool hw_app_shown(int needs, int present);

/* ---------------- log ring ---------------- */
// The last log lines, kept in memory that survives a restart (not a power off), so a crash
// report can show what happened before it. The ring is checked before use: after a power on
// the memory holds noise.
typedef struct {
    uint32_t magic;
    uint32_t head;     // where the next byte goes
    uint32_t len;      // bytes held (<= size)
    uint32_t size;
} logring_t;
#define LOGRING_MAGIC 0x4C4F4752u
void logring_init(logring_t *r, uint32_t size);
bool logring_valid(const logring_t *r, uint32_t size);
void logring_add(logring_t *r, char *buf, const char *s, size_t n);
// the content oldest first, starting after the first new line when the start was overwritten
// (no half line); returns the bytes written (out is not NUL-terminated)
size_t logring_copy(const logring_t *r, const char *buf, char *out, size_t n);
