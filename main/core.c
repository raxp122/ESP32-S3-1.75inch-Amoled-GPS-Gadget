// core.c - see core.h
#include "core.h"
#include <ctype.h>
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

media_kind_t media_kind(const char *f)
{
    const char *dot = f ? strrchr(f, '.') : NULL;
    if (!dot || dot == f) return MEDIA_NONE;
    char e[6] = {0};
    for (int i = 0; i < 5 && dot[1 + i]; i++) e[i] = (char)tolower((unsigned char)dot[1 + i]);
    if (strlen(dot + 1) > 4) return MEDIA_NONE;
    if (!strcmp(e, "jpg") || !strcmp(e, "jpeg")) return MEDIA_IMAGE;
    if (!strcmp(e, "amj")) return MEDIA_ANIM;
    return MEDIA_NONE;
}

bool amj_parse_header(const uint8_t *b, size_t len, uint32_t file_size, amj_info_t *out)
{
    if (!b || len < AMJ_HEADER || memcmp(b, "AMJ1", 4)) return false;
    amj_info_t i = {.width = rd16(b + 4), .height = rd16(b + 6), .frames = rd32(b + 8)};
    if (i.width == 0 || i.height == 0 || i.width > 1024 || i.height > 1024) return false;
    if (i.frames == 0 || i.frames > AMJ_MAX_FRAMES) return false;
    if ((uint64_t)AMJ_HEADER + (uint64_t)i.frames * AMJ_ENTRY > file_size) return false;
    if (out) *out = i;
    return true;
}

bool amj_entry(const uint8_t *index, uint32_t i, uint32_t file_size, amj_frame_t *out)
{
    const uint8_t *p = index + (size_t)i * AMJ_ENTRY;
    amj_frame_t f = {.offset = rd32(p), .size = rd32(p + 4), .delay_ms = rd32(p + 8)};
    if (f.size < 4 || f.offset < AMJ_HEADER || (uint64_t)f.offset + f.size > file_size) return false;
    if (f.delay_ms < 10) f.delay_ms = 10;        // like browsers: "0" means as fast as reasonable
    if (f.delay_ms > 60000) f.delay_ms = 60000;
    *out = f;
    return true;
}

bool media_safe_name(const char *in, char *out, size_t n)
{
    size_t o = 0, max = n - 1 < MEDIA_NAME_MAX ? n - 1 : MEDIA_NAME_MAX;
    if (!in) in = "";
    // a final ".ext" (1-5 letters or digits) is not part of the name
    size_t end = strlen(in);
    const char *dot = strrchr(in, '.');
    if (dot && end - (size_t)(dot - in) >= 2 && end - (size_t)(dot - in) <= 6) {
        bool ext = true;
        for (const char *p = dot + 1; *p; p++) ext &= isalnum((unsigned char)*p) != 0;
        if (ext) end = (size_t)(dot - in);
    }
    bool sep = false;
    for (size_t i = 0; i < end && o < max; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c) || c == '-' || c == '_') {
            if (sep && o > 0 && o < max) out[o++] = '_';
            if (o < max) out[o++] = (char)c;
            sep = false;
        } else {
            sep = true;   // spaces, dots, slashes, accents, symbols -> one "_"
        }
    }
    out[o] = 0;
    return o > 0;
}

static void parse_ver(const char *s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    if (*s == 'v' || *s == 'V') s++;
    for (int i = 0; i < 3 && *s >= '0' && *s <= '9'; i++) {
        v[i] = (int)strtol(s, (char **)&s, 10);
        if (*s != '.') break;
        s++;
    }
}

int version_compare(const char *a, const char *b)
{
    int x[3], y[3];
    parse_ver(a, x);
    parse_ver(b, y);
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1;
    return 0;
}

bool night_active(int h, int from, int to)
{
    if (from == to) return false;
    if (from < to) return h >= from && h < to;
    return h >= from || h < to;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

bool query_param(const char *q, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    while (q && *q) {
        const char *amp = strchr(q, '&');
        size_t seg = amp ? (size_t)(amp - q) : strlen(q);
        if (seg > kl && !strncmp(q, key, kl) && q[kl] == '=') {
            size_t o = 0;
            for (size_t i = kl + 1; i < seg && o + 1 < n; i++) {
                char c = q[i];
                if (c == '+') c = ' ';
                else if (c == '%' && i + 2 < seg && hexval(q[i + 1]) >= 0 && hexval(q[i + 2]) >= 0) {
                    c = (char)(hexval(q[i + 1]) << 4 | hexval(q[i + 2]));
                    i += 2;
                }
                out[o++] = c;
            }
            out[o] = 0;
            return true;
        }
        q = amp ? amp + 1 : NULL;
    }
    if (n) out[0] = 0;
    return false;
}

int battery_percent_from_volts(float v)
{
    static const float tab[][2] = {
        {4.15f, 100}, {4.05f, 90}, {3.95f, 78}, {3.85f, 62}, {3.78f, 50},
        {3.72f, 38}, {3.66f, 25}, {3.58f, 12}, {3.45f, 4}, {3.30f, 0},
    };
    if (v >= tab[0][0]) return 100;
    for (int i = 1; i < 10; i++)
        if (v >= tab[i][0]) {
            float t = (v - tab[i][0]) / (tab[i - 1][0] - tab[i][0]);
            return (int)(tab[i][1] + t * (tab[i - 1][1] - tab[i][1]) + 0.5f);
        }
    return 0;
}

int battery_percent_pick(int gauge, float v, bool charging, bool *estimated)
{
    bool was = estimated && *estimated;
    bool est_used;
    int est = battery_percent_from_volts(v), r;
    if (v <= 0) { r = gauge; est_used = false; }   // no reading: nothing better to offer
    else if (gauge < 0 || gauge > 100) { r = est; est_used = true; }
    // while charging the voltage reads high (4.1-4.2 V even half full): only a gauge stuck at
    // zero is replaced then
    else if (charging) { est_used = gauge <= 2 && est > 10; r = est_used ? est : gauge; }
    else if (gauge <= 5 && est >= 15) { r = est; est_used = true; }   // a gauge stuck near zero
    else {
        // hysteresis: the gauge takes over again only once it is close to the voltage estimate
        int d = abs(gauge - est);
        est_used = was ? d > 15 : d > 35;
        r = est_used ? est : gauge;
    }
    if (estimated) *estimated = est_used;
    return r;
}

int shuffle_next(int cur, int count, uint32_t *seed)
{
    if (count <= 1) return 0;
    *seed = *seed * 1664525u + 1013904223u;
    int n = (int)((*seed >> 8) % (uint32_t)(count - 1));
    return n >= cur ? n + 1 : n;
}

bool media_filter_ok(int kind, int filter)
{
    if (filter == MEDIA_FILTER_IMAGES) return kind == MEDIA_IMAGE;
    if (filter == MEDIA_FILTER_ANIM) return kind == MEDIA_ANIM;
    return kind == MEDIA_IMAGE || kind == MEDIA_ANIM;
}

int media_filter_count(const uint8_t *kinds, int n, int filter)
{
    int c = 0;
    for (int i = 0; i < n; i++) c += media_filter_ok(kinds[i], filter);
    return c;
}

int media_pick_first(const uint8_t *kinds, int n, int start, int filter)
{
    if (n <= 0) return -1;
    if (start < 0 || start >= n) start = 0;
    for (int k = 0; k < n; k++) {
        int i = (start + k) % n;
        if (media_filter_ok(kinds[i], filter)) return i;
    }
    return -1;
}

int media_pick_next(const uint8_t *kinds, int n, int cur, int filter, bool shuffle, uint32_t *seed)
{
    int m = media_filter_count(kinds, n, filter);
    if (!m) return -1;
    if (cur < 0 || cur >= n) cur = n - 1;
    if (!shuffle || m == 1) return media_pick_first(kinds, n, (cur + 1) % n, filter);
    // position of cur among the matching media (-1: it does not match)
    int pos = -1, j = 0;
    for (int i = 0; i < n; i++)
        if (media_filter_ok(kinds[i], filter)) { if (i == cur) pos = j; j++; }
    int pick;
    if (pos >= 0) pick = shuffle_next(pos, m, seed);
    else { *seed = *seed * 1664525u + 1013904223u; pick = (int)((*seed >> 8) % (uint32_t)m); }
    for (int i = 0, k = 0; i < n; i++)
        if (media_filter_ok(kinds[i], filter) && k++ == pick) return i;
    return -1;
}

/* ---------------- asset packs ---------------- */

bool pack_name_ok(const char *n)
{
    size_t len = n ? strlen(n) : 0;
    if (!len || len > PACK_NAME_MAX || n[0] == '/' || n[0] == '.' || n[len - 1] == '/') return false;
    for (size_t i = 0; i < len; i++) {
        char c = n[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/';
        if (!ok) return false;
        if (c == '/' && (n[i + 1] == '/' || n[i + 1] == '.')) return false;   // no "//", no hidden or ".." parts
    }
    return true;
}

enum { PK_MAGIC, PK_NLEN, PK_NAME, PK_SIZE, PK_DATA, PK_END, PK_BAD };

void pack_reader_init(pack_reader_t *r) { memset(r, 0, sizeof(*r)); r->st = PK_MAGIC; }

bool pack_feed(pack_reader_t *r, const uint8_t *b, size_t n, const pack_cb_t *cb, void *ctx)
{
    size_t i = 0;
    while (i < n) {
        switch (r->st) {
        case PK_MAGIC:
            r->hdr[r->hn++] = b[i++];
            if (r->hn == 4) {
                if (memcmp(r->hdr, "AMP1", 4)) { r->st = PK_BAD; return false; }
                r->hn = 0; r->st = PK_NLEN;
            }
            break;
        case PK_NLEN:
            r->hdr[r->hn++] = b[i++];
            if (r->hn == 2) {
                r->nlen = rd16(r->hdr);
                r->hn = 0;
                if (r->nlen == 0) { r->st = PK_END; r->done = true; break; }
                if (r->nlen > PACK_NAME_MAX) { r->st = PK_BAD; return false; }
                r->st = PK_NAME;
            }
            break;
        case PK_NAME:
            r->name[r->hn++] = (char)b[i++];
            if (r->hn == r->nlen) {
                r->name[r->hn] = 0;
                r->hn = 0;
                if (!pack_name_ok(r->name)) { r->st = PK_BAD; return false; }
                r->st = PK_SIZE;
            }
            break;
        case PK_SIZE:
            r->hdr[r->hn++] = b[i++];
            if (r->hn == 4) {
                r->left = rd32(r->hdr);
                r->hn = 0;
                if (!cb->open(ctx, r->name, r->left)) { r->st = PK_BAD; return false; }
                r->st = PK_DATA;
                if (!r->left) { if (!cb->close(ctx)) { r->st = PK_BAD; return false; } r->files++; r->st = PK_NLEN; }
            }
            break;
        case PK_DATA: {
            size_t k = n - i < r->left ? n - i : r->left;
            if (!cb->write(ctx, b + i, k)) { r->st = PK_BAD; return false; }
            i += k;
            r->left -= (uint32_t)k;
            if (!r->left) {
                if (!cb->close(ctx)) { r->st = PK_BAD; return false; }
                r->files++;
                r->st = PK_NLEN;
            }
            break;
        }
        case PK_END: return false;   // bytes after the end marker
        default: return false;
        }
    }
    return true;
}

/* ---------------- GPS ---------------- */

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool nmea_checksum_ok(const char *s)
{
    if (!s || s[0] != '$') return false;
    uint8_t sum = 0;
    const char *p = s + 1;
    while (*p && *p != '*') sum ^= (uint8_t)*p++;
    if (*p != '*') return false;
    int h = hexv(p[1]), l = hexv(p[2]);
    return h >= 0 && l >= 0 && ((h << 4) | l) == sum;
}

void nmea_build(const char *body, char *out, size_t n)
{
    uint8_t sum = 0;
    for (const char *p = body; *p; p++) sum ^= (uint8_t)*p;
    snprintf(out, n, "$%s*%02X\r\n", body, sum);
}

double nmea_coord(const char *v, const char *hemi)
{
    if (!v || !*v) return 0;
    double raw = strtod(v, NULL);
    int deg = (int)(raw / 100);
    double d = deg + (raw - deg * 100) / 60.0;
    if (hemi && (*hemi == 'S' || *hemi == 'W')) d = -d;
    return d;
}

void nmea_init(nmea_t *p) { memset(p, 0, sizeof(*p)); }

static int split_fields(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s;
    for (char *p = s; *p && n < max; p++)
        if (*p == ',') { *p = 0; f[n++] = p + 1; }
    return n;
}

static void nmea_time(const char *t, gps_info_t *g)
{
    if (strlen(t) < 6) return;
    g->hh = (uint8_t)((t[0] - '0') * 10 + (t[1] - '0'));
    g->mm = (uint8_t)((t[2] - '0') * 10 + (t[3] - '0'));
    g->ss = (uint8_t)((t[4] - '0') * 10 + (t[5] - '0'));
    g->time_ok = g->hh < 24 && g->mm < 60 && g->ss < 61;
}

static void nmea_line(nmea_t *p, char *s)
{
    gps_info_t *g = &p->info;
    if (!nmea_checksum_ok(s)) { g->bad++; return; }
    *strchr(s, '*') = 0;
    char *f[24];
    int n = split_fields(s + 1, f, 24);
    if (strlen(f[0]) < 5) return;
    const char *type = f[0] + 2;   // GPRMC, GNRMC...: the talker does not matter
    g->sentences++;
    if (!strcmp(type, "RMC") && n >= 10) {
        // one second of GSV is complete: satellites in view and the strongest signal
        g->sats_view = (uint8_t)(p->acc_view > 255 ? 255 : p->acc_view);
        g->snr_max = p->acc_snr;
        g->sats_heard = (uint8_t)(p->acc_heard > g->sats_view ? g->sats_view : p->acc_heard);
        p->acc_view = 0;
        p->acc_heard = 0;
        p->acc_snr = 0;
        nmea_time(f[1], g);
        bool valid = f[2][0] == 'A';
        if (valid && f[3][0] && f[5][0]) {
            g->lat = nmea_coord(f[3], f[4]);
            g->lon = nmea_coord(f[5], f[6]);
        }
        g->fix = valid;
        g->speed_kmh = f[7][0] ? (float)(atof(f[7]) * 1.852) : 0;
        g->course_ok = valid && f[8][0];
        if (g->course_ok) g->course = wrap360((float)atof(f[8]));
        if (strlen(f[9]) >= 6) {
            g->day = (uint8_t)((f[9][0] - '0') * 10 + (f[9][1] - '0'));
            g->mon = (uint8_t)((f[9][2] - '0') * 10 + (f[9][3] - '0'));
            g->year = (uint16_t)(2000 + (f[9][4] - '0') * 10 + (f[9][5] - '0'));
            g->date_ok = g->day >= 1 && g->day <= 31 && g->mon >= 1 && g->mon <= 12;
        }
    } else if (!strcmp(type, "GGA") && n >= 10) {
        nmea_time(f[1], g);
        int q = atoi(f[6]);
        g->sats_used = (uint8_t)atoi(f[7]);
        g->hdop = (float)atof(f[8]);
        if (q > 0 && f[2][0] && f[4][0]) {
            g->lat = nmea_coord(f[2], f[3]);
            g->lon = nmea_coord(f[4], f[5]);
            g->alt_m = (float)atof(f[9]);
            g->fix = true;
        } else if (q == 0) {
            g->fix = false;
        }
    } else if (!strcmp(type, "GSV") && n >= 4) {
        // the first message of each constellation (GP, GL, GA, GB...) gives its count
        if (atoi(f[2]) == 1) p->acc_view += (uint16_t)atoi(f[3]);
        for (int k = 4; k + 3 < n; k += 4) {   // satellites: id, elevation, azimuth, signal
            int snr = f[k + 3][0] ? atoi(f[k + 3]) : 0;
            if (snr > p->acc_snr && snr < 100) p->acc_snr = (uint8_t)snr;
            if (snr > 0) p->acc_heard++;
        }
    }
}

void nmea_feed(nmea_t *p, const char *d, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        char c = d[i];
        if (c == '$') { p->in_line = true; p->n = 0; }
        if (!p->in_line) continue;
        if (c == '\r' || c == '\n' || c == 0) {
            if (p->n) { p->buf[p->n] = 0; nmea_line(p, p->buf); }
            p->in_line = false;
            p->n = 0;
            continue;
        }
        if (p->n < sizeof(p->buf) - 1) p->buf[p->n++] = c;
        else { p->in_line = false; p->n = 0; }   // too long: dropped
    }
}

float wrap360(float a)
{
    a = fmodf(a, 360.0f);
    return a < 0 ? a + 360.0f : a;
}

float wrap180(float a)
{
    a = wrap360(a);
    return a > 180.0f ? a - 360.0f : a;
}

float heading_rate(const float gy[3], const float ac[3])
{
    float n = sqrtf(ac[0] * ac[0] + ac[1] * ac[1] + ac[2] * ac[2]);
    if (n < 0.5f || n > 1.5f) return 0;   // jolted: no reliable vertical
    // the accelerometer at rest points up: a turn clockwise seen from above is negative about it
    return -(gy[0] * ac[0] + gy[1] * ac[1] + gy[2] * ac[2]) / n;
}

void heading_init(heading_t *h) { memset(h, 0, sizeof(*h)); h->sign = 1; }

void heading_gyro(heading_t *h, float rate, float dt)
{
    float d = h->sign * (rate - h->bias) * dt;
    h->since_course += d;
    if (h->known) h->yaw = wrap360(h->yaw + d);
}

void heading_course(heading_t *h, float course, float kmh)
{
    if (kmh < HEADING_MIN_KMH) return;
    course = wrap360(course);
    if (!h->known) {
        h->yaw = course;
        h->known = true;
    } else {
        // sign check: during a clear turn the gyroscope and the GPS must agree on the side
        float turn = wrap180(course - h->last_course);
        if (fabsf(turn) > 20 && fabsf(h->since_course) > 10) {
            h->votes += (turn > 0) == (h->since_course > 0) ? 1 : -1;
            if (h->votes <= -3) {   // the other way round: start again from the GPS
                h->sign = -h->sign;
                h->votes = 0;
                h->bias = 0;
                h->yaw = course;
            }
            if (h->votes > 10) h->votes = 10;
        }
        float err = wrap180(course - h->yaw);
        h->yaw = wrap360(h->yaw + 0.3f * err);
        // walking straight, the error left over is drift: a little of it goes into the bias
        // (one course a second); in a turn the error is mostly the GPS lagging behind
        if (fabsf(turn) < 8) h->bias -= h->sign * 0.01f * err;
        if (h->bias > 5) h->bias = 5;
        if (h->bias < -5) h->bias = -5;
    }
    h->last_course = course;
    h->since_course = 0;
}

void heading_still(heading_t *h, float rate, float dt)
{
    float k = dt / 5.0f;   // about 5 s to settle
    if (k > 1) k = 1;
    h->bias += (rate - h->bias) * k;
}

double geo_distance_m(double la1, double lo1, double la2, double lo2)
{
    double r = 6371000.0, p1 = la1 * M_PI / 180, p2 = la2 * M_PI / 180;
    double dp = p2 - p1, dl = (lo2 - lo1) * M_PI / 180;
    double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    return 2 * r * atan2(sqrt(a), sqrt(1 - a));
}

double geo_bearing_deg(double la1, double lo1, double la2, double lo2)
{
    double p1 = la1 * M_PI / 180, p2 = la2 * M_PI / 180, dl = (lo2 - lo1) * M_PI / 180;
    double y = sin(dl) * cos(p2), x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
    double b = atan2(y, x) * 180 / M_PI;
    return b < 0 ? b + 360 : b;
}

/* ---------------- trail ---------------- */

// strlcpy is not in every C library of the tests
static void copy_str(char *d, const char *s, size_t n)
{
    if (!n) return;
    size_t k = 0;
    while (s[k] && k < n - 1) { d[k] = s[k]; k++; }
    d[k] = 0;
}

int geo_pt_format(const geo_pt_t *p, const char *name, char *buf, size_t n)
{
    if (!name) return snprintf(buf, n, "%.6f,%.6f,%lu\n", p->lat, p->lon, (unsigned long)p->t);
    char clean[PLACE_NAME];
    copy_str(clean, name, sizeof(clean));
    for (char *c = clean; *c; c++) if (*c == ',' || *c == '\n' || *c == '\r') *c = ' ';
    return snprintf(buf, n, "%.6f,%.6f,%lu,%s\n", p->lat, p->lon, (unsigned long)p->t, clean);
}

bool geo_pt_parse(const char *line, geo_pt_t *p, char *name, size_t name_n)
{
    if (!line) return false;
    char *e;
    double lat = strtod(line, &e);
    if (e == line || *e != ',') return false;
    const char *q = e + 1;
    double lon = strtod(q, &e);
    if (e == q || (*e != ',' && *e != 0 && *e != '\n' && *e != '\r')) return false;
    if (lat < -90 || lat > 90 || lon < -180 || lon > 180) return false;
    uint32_t t = 0;
    if (*e == ',') {
        q = e + 1;
        t = (uint32_t)strtoul(q, &e, 10);
        if (e == q) return false;
    }
    if (name && name_n) {
        name[0] = 0;
        if (*e == ',') {
            copy_str(name, e + 1, name_n);
            char *nl = strpbrk(name, "\r\n");
            if (nl) *nl = 0;
        }
    }
    *p = (geo_pt_t){lat, lon, t};
    return true;
}

bool trail_should_add(const geo_pt_t *last, double lat, double lon, uint32_t now_s, uint32_t every_s, double min_m)
{
    if (!last) return true;
    if (now_s - last->t < every_s) return false;
    return geo_distance_m(last->lat, last->lon, lat, lon) >= min_m;
}

int geo_nearest(const geo_pt_t *pts, int n, double lat, double lon)
{
    int best = -1;
    double bd = 0;
    for (int i = 0; i < n; i++) {
        double d = geo_distance_m(pts[i].lat, pts[i].lon, lat, lon);
        if (best < 0 || d < bd) { best = i; bd = d; }
    }
    return best;
}

int backtrack_next(const geo_pt_t *pts, int n, int cur, double lat, double lon, double reach_m)
{
    if (cur >= n) cur = n - 1;
    for (int i = 0; i <= cur; i++)
        if (geo_distance_m(pts[i].lat, pts[i].lon, lat, lon) < reach_m) return i - 1;
    return cur;
}

double track_length_m(const geo_pt_t *pts, int a, int b)
{
    double m = 0;
    for (int i = a; i < b; i++) m += geo_distance_m(pts[i].lat, pts[i].lon, pts[i + 1].lat, pts[i + 1].lon);
    return m;
}

void fmt_distance(double m, char *b, size_t len)
{
    int r = m < 10 ? (int)(m + 0.5) : (int)(m / 10 + 0.5) * 10;   // metres, to 10 m from 10 m up
    if (r < 1000) snprintf(b, len, "%d m", r);
    else if (m < 9950) snprintf(b, len, "%.1f km", m / 1000);
    else snprintf(b, len, "%d km", (int)(m / 1000 + 0.5));
}

void fmt_bytes(uint64_t n, char *b, size_t len)
{
    if (n >= 1000000000ULL) snprintf(b, len, "%.1f GB", n / 1e9);
    else if (n >= 1000000ULL) snprintf(b, len, "%u MB", (unsigned)((n + 500000) / 1000000));
    else snprintf(b, len, "%u KB", (unsigned)((n + 999) / 1000));
}

/* ---------------- dice ---------------- */

dice_spec_t dice_clamp(dice_spec_t s)
{
    if (s.count < 1) s.count = 1;
    if (s.count > DICE_MAX) s.count = DICE_MAX;
    if (s.sides < 2) s.sides = 2;
    if (s.sides > 100) s.sides = 100;
    if (s.mod < -99) s.mod = -99;
    if (s.mod > 99) s.mod = 99;
    if (s.mode >= DICE_MODES) s.mode = DICE_NORMAL;
    if (s.drop_lowest >= s.count) s.drop_lowest = 0;
    return s;
}

int dice_one(int sides, dice_rng_t rng, void *ctx)
{
    // reject the top values that would make some faces more likely
    uint32_t limit = UINT32_MAX - (UINT32_MAX % (uint32_t)sides);
    uint32_t v;
    do v = rng(ctx); while (v >= limit);
    return (int)(v % (uint32_t)sides) + 1;
}

bool dice_is_dh(const dice_spec_t *s) { return s->mode >= DICE_DH && s->mode < DICE_MODES; }

// Daggerheart: Hope and Fear d12; the higher one names the outcome, doubles are a critical
static void dh_roll(const dice_spec_t *s, dice_rng_t rng, void *ctx, dice_result_t *r)
{
    r->hope = (uint8_t)dice_one(12, rng, ctx);
    r->fear = (uint8_t)dice_one(12, rng, ctx);
    r->val[0] = r->hope;
    r->val[1] = r->fear;
    r->kept[0] = r->kept[1] = 1;
    r->n = 2;
    r->total = r->hope + r->fear + s->mod;
    if (s->mode != DICE_DH) {
        r->d6 = (uint8_t)dice_one(6, rng, ctx);
        r->val[2] = r->d6;
        r->kept[2] = 1;
        r->n = 3;
        r->total += s->mode == DICE_DH_ADV ? r->d6 : -r->d6;
    }
    r->dh = r->hope == r->fear ? DH_CRIT : r->hope > r->fear ? DH_HOPE : DH_FEAR;
    r->crit = r->dh == DH_CRIT;
}

void dice_roll(const dice_spec_t *sp, dice_rng_t rng, void *ctx, dice_result_t *r)
{
    dice_spec_t s = dice_clamp(*sp);
    memset(r, 0, sizeof(*r));
    r->dh = DH_NONE;
    if (dice_is_dh(&s)) { dh_roll(&s, rng, ctx, r); return; }
    bool pair = s.mode != DICE_NORMAL;
    for (int i = 0; i < s.count; i++) {
        int a = dice_one(s.sides, rng, ctx);
        r->val[r->n] = (uint8_t)a;
        r->kept[r->n++] = 1;
        if (pair) {
            int b = dice_one(s.sides, rng, ctx);
            bool keep_b = s.mode == DICE_ADV ? b > a : b < a;
            r->val[r->n] = (uint8_t)b;
            r->kept[r->n] = keep_b;
            if (keep_b) r->kept[r->n - 1] = 0;
            r->n++;
        }
    }
    // drop the lowest kept dice
    for (int d = 0; d < s.drop_lowest; d++) {
        int lo = -1;
        for (int i = 0; i < r->n; i++)
            if (r->kept[i] && (lo < 0 || r->val[i] < r->val[lo])) lo = i;
        if (lo >= 0) r->kept[lo] = 0;
    }
    r->total = s.mod;
    for (int i = 0; i < r->n; i++) {
        if (!r->kept[i]) continue;
        r->total += r->val[i];
        r->kept_n++;
        if (s.sides == 20 && r->val[i] == 20) { r->crit = true; r->n20++; }
        if (s.sides == 20 && r->val[i] == 1) { r->fumble = true; r->n1++; }
    }
    if (r->crit) r->fumble = false;   // a 20 among the kept dice wins
}

void dice_format(const dice_spec_t *sp, char *b, size_t n)
{
    dice_spec_t s = dice_clamp(*sp);
    if (dice_is_dh(&s)) {
        int o = snprintf(b, n, "2d12%s", s.mode == DICE_DH_ADV ? "+d6" : s.mode == DICE_DH_DIS ? "-d6" : "");
        if (s.mod && o >= 0 && (size_t)o < n) snprintf(b + o, n - o, "%+d", s.mod);
        return;
    }
    int o = s.count > 1 ? snprintf(b, n, "%dd%d", s.count, s.sides) : snprintf(b, n, "d%d", s.sides);
    if (s.drop_lowest && o >= 0 && (size_t)o < n) o += snprintf(b + o, n - o, "kh%d", s.count - s.drop_lowest);
    if (s.mod && o >= 0 && (size_t)o < n) snprintf(b + o, n - o, "%+d", s.mod);
}

void dice_breakdown(const dice_result_t *r, char *b, size_t n)
{
    size_t o = 0;
    b[0] = 0;
    for (int i = 0; i < r->n && o + 8 < n; i++)
        o += snprintf(b + o, n - o, r->kept[i] ? "%s%d" : "%s(%d)", i ? " " : "", r->val[i]);
}

/* ---- saved rolls, history, taps ---- */

void dsaved_name(char *dst, const char *src, const dice_spec_t *spec)
{
    while (src && (*src == ' ' || *src == '\t')) src++;
    size_t n = src ? strlen(src) : 0;
    while (n && (src[n - 1] == ' ' || src[n - 1] == '\t')) n--;
    if (n > DSAVED_NAME - 1) {
        n = DSAVED_NAME - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80) n--;   // not inside a UTF-8 character
    }
    for (size_t i = 0; i < n; i++) dst[i] = (unsigned char)src[i] < 0x20 ? ' ' : src[i];
    dst[n] = 0;
    if (!n) dice_format(spec, dst, DSAVED_NAME);
}

int dsaved_add(dice_saved_list_t *l, const char *name, const dice_spec_t *spec)
{
    if (l->n >= DSAVED_MAX) return -1;
    dice_saved_t *e = &l->e[l->n];
    e->spec = dice_clamp(*spec);
    dsaved_name(e->name, name, &e->spec);
    return l->n++;
}

void dsaved_del(dice_saved_list_t *l, int i)
{
    if (i < 0 || i >= l->n) return;
    memmove(&l->e[i], &l->e[i + 1], sizeof(dice_saved_t) * (l->n - i - 1));
    l->n--;
    memset(&l->e[l->n], 0, sizeof(dice_saved_t));
}

int dsaved_move(dice_saved_list_t *l, int i, int dir)
{
    int j = i + (dir < 0 ? -1 : 1);
    if (i < 0 || i >= l->n || j < 0 || j >= l->n) return i;
    dice_saved_t t = l->e[i];
    l->e[i] = l->e[j];
    l->e[j] = t;
    return j;
}

static bool spec_eq(const dice_spec_t *a, const dice_spec_t *b)
{
    dice_spec_t x = dice_clamp(*a), y = dice_clamp(*b);
    if (dice_is_dh(&x) && dice_is_dh(&y)) return x.mode == y.mode && x.mod == y.mod;
    return x.count == y.count && x.sides == y.sides && x.mod == y.mod && x.mode == y.mode && x.drop_lowest == y.drop_lowest;
}

int dsaved_find(const dice_saved_list_t *l, const dice_spec_t *spec)
{
    for (int i = 0; i < l->n; i++)
        if (spec_eq(&l->e[i].spec, spec)) return i;
    return -1;
}

void dsaved_fix(dice_saved_list_t *l)
{
    if (l->n > DSAVED_MAX) l->n = 0;
    for (int i = 0; i < l->n; i++) {
        l->e[i].spec = dice_clamp(l->e[i].spec);
        l->e[i].name[DSAVED_NAME - 1] = 0;
        if (!l->e[i].name[0]) dice_format(&l->e[i].spec, l->e[i].name, DSAVED_NAME);
    }
}

void dhist_push(dice_hist_t *h, const dice_spec_t *spec, const dice_result_t *r)
{
    if (h->n > DHIST_MAX) h->n = 0;
    memmove(&h->e[1], &h->e[0], sizeof(dice_hist_entry_t) * (DHIST_MAX - 1));
    h->e[0].spec = *spec;
    h->e[0].res = *r;
    if (h->n < DHIST_MAX) h->n++;
}

int tap_burst_add(tap_burst_t *b, uint32_t now, int x, int y)
{
    int dx = x - b->x, dy = y - b->y;
    if (b->n && now - b->t <= TAPS_GAP_MS && dx * dx + dy * dy <= TAPS_DIST * TAPS_DIST) b->n++;
    else b->n = 1;
    b->t = now;
    b->x = x;
    b->y = y;
    return b->n;
}

int game_screen_state(uint32_t idle_ms, uint32_t dim_ms, uint32_t off_ms)
{
    if (off_ms && idle_ms >= off_ms) return GAME_OFF;
    return idle_ms >= dim_ms ? GAME_DIM : GAME_BRIGHT;
}

uint32_t game_off_ms(uint8_t m)
{
    if (m == 255) return 0;
    return (m ? m : 5) * 60u * 1000u;
}

const uint8_t dstat_sides[DSTAT_TYPES] = {4, 6, 8, 10, 12, 20, 100};

int dstat_type(int sides)
{
    for (int i = 0; i < DSTAT_TYPES; i++)
        if (dstat_sides[i] == sides) return i;
    return -1;
}

static uint32_t *dstat_faces(dice_stats_t *s, int sides)
{
    int t = dstat_type(sides), o = 0;
    if (t < 0) return NULL;
    for (int i = 0; i < t; i++) o += dstat_sides[i];
    return &s->face[o];
}

static const uint32_t *dstat_cfaces(const dice_stats_t *s, int sides) { return dstat_faces((dice_stats_t *)s, sides); }

void dstat_add(dice_stats_t *s, int sides, int value)
{
    uint32_t *f = dstat_faces(s, sides);
    if (f && value >= 1 && value <= sides && f[value - 1] < UINT32_MAX) f[value - 1]++;
}

void dstat_add_roll(dice_stats_t *s, const dice_spec_t *spec, const dice_result_t *r)
{
    if (r->dh != DH_NONE) {
        dstat_add(s, 12, r->hope);
        dstat_add(s, 12, r->fear);
        if (r->d6) dstat_add(s, 6, r->d6);
        return;
    }
    for (int i = 0; i < r->n; i++) dstat_add(s, spec->sides, r->val[i]);
}

// count, sum, the expected sum and its variance of one die type (or all: sides 0)
static void dstat_sums(const dice_stats_t *s, int sides, double *n, double *sum, double *mu, double *var)
{
    *n = *sum = *mu = *var = 0;
    for (int t = 0; t < DSTAT_TYPES; t++) {
        int k = dstat_sides[t];
        if (sides && k != sides) continue;
        const uint32_t *f = dstat_cfaces(s, k);
        double c = 0;
        for (int v = 0; v < k; v++) { c += f[v]; *sum += (double)f[v] * (v + 1); }
        *n += c;
        *mu += c * (k + 1) / 2.0;
        *var += c * ((double)k * k - 1) / 12.0;
    }
}

uint32_t dstat_count(const dice_stats_t *s, int sides)
{
    double n, sum, mu, var;
    dstat_sums(s, sides, &n, &sum, &mu, &var);
    return (uint32_t)n;
}

double dstat_mean(const dice_stats_t *s, int sides)
{
    double n, sum, mu, var;
    dstat_sums(s, sides, &n, &sum, &mu, &var);
    return n > 0 ? sum / n : 0;
}

double dstat_z(const dice_stats_t *s, int sides)
{
    double n, sum, mu, var;
    dstat_sums(s, sides, &n, &sum, &mu, &var);
    return var > 0 ? (sum - mu) / sqrt(var) : 0;
}

int dstat_luck(const dice_stats_t *s)
{
    double p = 0.5 * erfc(-dstat_z(s, 0) / sqrt(2.0));   // the normal distribution up to z
    int l = (int)lround(p * 100);
    return l < 0 ? 0 : l > 100 ? 100 : l;
}

double dstat_fair_p(const dice_stats_t *s, int sides)
{
    const uint32_t *f = dstat_cfaces(s, sides);
    if (!f) return -1;
    double n = 0;
    for (int v = 0; v < sides; v++) n += f[v];
    double e = n / sides;
    if (e < 5) return -1;
    double chi = 0;
    for (int v = 0; v < sides; v++) chi += (f[v] - e) * (f[v] - e) / e;
    // Wilson-Hilferty: (chi / k)^(1/3) is close to normal
    double k = sides - 1, m = 1 - 2 / (9 * k), sd = sqrt(2 / (9 * k));
    double z = (cbrt(chi / k) - m) / sd;
    return 0.5 * erfc(z / sqrt(2.0));
}

int dice_ability_mod(int score)
{
    int d = score - 10;
    return d >= 0 ? d / 2 : -((-d + 1) / 2);
}

/* ---------------- calendar ---------------- */

#define Y_MIN 1900
#define Y_MAX 2199

bool date_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int date_days_in_month(int y, int m)
{
    static const uint8_t n[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    return m == 2 && date_leap(y) ? 29 : n[m - 1];
}

date_t date_clamp(date_t d)
{
    if (d.y < Y_MIN) d = (date_t){Y_MIN, 1, 1};
    if (d.y > Y_MAX) d = (date_t){Y_MAX, 12, 31};
    if (d.m < 1) d.m = 1;
    if (d.m > 12) d.m = 12;
    if (d.d < 1) d.d = 1;
    int n = date_days_in_month(d.y, d.m);
    if (d.d > n) d.d = (uint8_t)n;
    return d;
}

// days from civil (H. Hinnant's algorithm)
int32_t date_to_days(date_t d)
{
    int y = d.y - (d.m <= 2);
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (d.m + (d.m > 2 ? -3 : 9)) + 2) / 5 + d.d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

date_t date_from_days(int32_t z)
{
    z += 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = yoe + era * 400;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    int d = doy - (153 * mp + 2) / 5 + 1;
    int m = mp < 10 ? mp + 3 : mp - 9;
    return (date_t){(int16_t)(y + (m <= 2)), (uint8_t)m, (uint8_t)d};
}

int date_weekday(date_t d)
{
    int32_t w = (date_to_days(d) + 3) % 7;   // 1970-01-01 was a Thursday
    return w < 0 ? w + 7 : w;
}

int date_yday(date_t d) { return date_to_days(d) - date_to_days((date_t){d.y, 1, 1}) + 1; }

int date_iso_week(date_t d)
{
    // the week belongs to the year of its Thursday
    date_t th = date_from_days(date_to_days(d) - date_weekday(d) + 3);
    return (date_yday(th) - 1) / 7 + 1;
}

date_t date_add_days(date_t d, int n) { return date_clamp(date_from_days(date_to_days(d) + n)); }

date_t date_add_months(date_t d, int n)
{
    int m = d.y * 12 + (d.m - 1) + n;
    d.y = (int16_t)(m / 12);
    d.m = (uint8_t)(m % 12 + 1);
    return date_clamp(d);
}

date_t date_add_years(date_t d, int n)
{
    d.y = (int16_t)(d.y + n);
    return date_clamp(d);
}

date_t date_easter(int y)
{
    // anonymous Gregorian algorithm (Meeus/Jones/Butcher)
    int a = y % 19, b = y / 100, c = y % 100, d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
    int h = (19 * a + b - d - g + 15) % 30, i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
    int m = (a + 11 * h + 22 * l) / 451;
    int month = (h + l - 7 * m + 114) / 31, day = (h + l - 7 * m + 114) % 31 + 1;
    return (date_t){(int16_t)y, (uint8_t)month, (uint8_t)day};
}

bool date_holiday_it(date_t d)
{
    static const uint8_t fixed[][2] = {
        {1, 1}, {1, 6}, {4, 25}, {5, 1}, {6, 2}, {8, 15}, {11, 1}, {12, 8}, {12, 25}, {12, 26},
    };
    for (size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
        if (d.m == fixed[i][0] && d.d == fixed[i][1]) return true;
    if (d.y >= 2026 && d.m == 10 && d.d == 4) return true;   // national holiday again from 2026
    int32_t e = date_to_days(date_easter(d.y)), t = date_to_days(d);
    return t == e || t == e + 1;   // Easter and the Monday after
}

date_t date_next_holiday_it(date_t d)
{
    for (int i = 1; i <= 400; i++) {
        date_t n = date_add_days(d, i);
        if (date_holiday_it(n)) return n;
    }
    return d;
}

/* ---------------- timers ---------------- */

uint32_t pomo_phase_s(const pomo_cfg_t *pc, int phase)
{
    int m = phase == POMO_SHORT ? pc->short_min : phase == POMO_LONG ? pc->long_min : pc->work_min;
    return (uint32_t)(m < 1 ? 1 : m) * 60;
}

int tmr_new(tmr_t *t, int n, uint32_t secs, int kind, const pomo_cfg_t *pc, int64_t now)
{
    for (int i = 0; i < n; i++) {
        if (t[i].state != TMR_FREE) continue;
        memset(&t[i], 0, sizeof(t[i]));
        t[i].kind = (uint8_t)kind;
        t[i].total_s = secs > TMR_MAX_S ? TMR_MAX_S : secs;
        tmr_start(&t[i], pc, now);
        return i;
    }
    return -1;
}

int64_t tmr_left_ms(const tmr_t *t, int64_t now)
{
    switch (t->state) {
    case TMR_RUNNING: return t->end_ms > now ? t->end_ms - now : 0;
    case TMR_PAUSED: return t->left_ms;
    case TMR_IDLE: return (int64_t)t->total_s * 1000;
    default: return 0;
    }
}

int tmr_progress(const tmr_t *t, int64_t now)
{
    if (t->state == TMR_RINGING) return 1000;
    int64_t total = (int64_t)t->total_s * 1000;
    if (total <= 0) return 0;
    int64_t left = tmr_left_ms(t, now);
    if (left > total) return 0;   // time added on top: the ring starts over
    return (int)((total - left) * 1000 / total);
}

void tmr_start(tmr_t *t, const pomo_cfg_t *pc, int64_t now)
{
    if (t->kind == TMR_POMO && t->state == TMR_IDLE) {
        t->phase = POMO_WORK;   // an idle pomodoro starts from the first session
        t->round = 0;
    }
    if (t->kind == TMR_POMO && pc) t->total_s = pomo_phase_s(pc, t->phase);
    t->state = TMR_RUNNING;
    t->end_ms = now + (int64_t)t->total_s * 1000;
    t->left_ms = 0;
}

void tmr_pause(tmr_t *t, int64_t now)
{
    if (t->state != TMR_RUNNING) return;
    t->left_ms = (uint32_t)tmr_left_ms(t, now);
    t->state = TMR_PAUSED;
}

void tmr_resume(tmr_t *t, int64_t now)
{
    if (t->state != TMR_PAUSED) return;
    t->end_ms = now + t->left_ms;
    t->state = TMR_RUNNING;
}

void tmr_add(tmr_t *t, int secs, int64_t now)
{
    int64_t ms = (int64_t)secs * 1000;
    switch (t->state) {
    case TMR_RUNNING:
        if (t->end_ms - now + ms <= (int64_t)TMR_MAX_S * 1000) t->end_ms += ms;
        break;
    case TMR_PAUSED:
        if (t->left_ms + ms <= (int64_t)TMR_MAX_S * 1000) t->left_ms += (uint32_t)ms;
        break;
    case TMR_RINGING:   // snooze: the same timer again for a little while
        t->state = TMR_RUNNING;
        t->end_ms = now + ms;
        break;
    default: break;
    }
}

int tmr_expire(tmr_t *t, int n, int64_t now)
{
    int k = 0;
    for (int i = 0; i < n; i++)
        if (t[i].state == TMR_RUNNING && now >= t[i].end_ms) {
            t[i].state = TMR_RINGING;
            k++;
        }
    return k;
}

void tmr_stop(tmr_t *t)
{
    if (!t->saved) { memset(t, 0, sizeof(*t)); return; }
    t->state = TMR_IDLE;
    t->left_ms = 0;
    if (t->kind == TMR_POMO) { t->phase = POMO_WORK; t->round = 0; }
}

void tmr_next(tmr_t *t, const pomo_cfg_t *pc, int64_t now)
{
    if (t->kind != TMR_POMO) { tmr_stop(t); return; }
    if (t->phase == POMO_WORK) {
        t->round++;
        int r = pc->rounds ? pc->rounds : 4;
        t->phase = t->round % r == 0 ? POMO_LONG : POMO_SHORT;
    } else {
        t->phase = POMO_WORK;
    }
    t->state = TMR_RUNNING;   // not idle: tmr_start keeps the phase
    tmr_start(t, pc, now);
}

static int tmr_rank(const tmr_t *t)
{
    switch (t->state) {
    case TMR_RINGING: return 0;
    case TMR_RUNNING: case TMR_PAUSED: return 1;
    case TMR_IDLE: return 2;
    default: return 3;
    }
}

int tmr_order(const tmr_t *t, int n, int64_t now, int *out)
{
    int k = 0;
    for (int i = 0; i < n; i++) if (t[i].state != TMR_FREE) out[k++] = i;
    for (int i = 1; i < k; i++) {   // insertion sort: stable, a few items
        int v = out[i], j = i - 1;
        while (j >= 0) {
            const tmr_t *a = &t[out[j]], *b = &t[v];
            int ra = tmr_rank(a), rb = tmr_rank(b);
            bool after = ra > rb || (ra == rb && ra == 1 && tmr_left_ms(a, now) > tmr_left_ms(b, now));
            if (!after) break;
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = v;
    }
    return k;
}

int tmr_soonest(const tmr_t *t, int n, int64_t now)
{
    int best = -1;
    for (int i = 0; i < n; i++)
        if (t[i].state == TMR_RUNNING && (best < 0 || t[i].end_ms < t[best].end_ms)) best = i;
    (void)now;
    return best;
}

int tmr_first(const tmr_t *t, int n, int state)
{
    for (int i = 0; i < n; i++) if (t[i].state == state) return i;
    return -1;
}

int tmr_count(const tmr_t *t, int n, int state)
{
    int k = 0;
    for (int i = 0; i < n; i++)
        if (state < 0 ? t[i].state != TMR_FREE : t[i].state == state) k++;
    return k;
}

static uint32_t dial_step(uint32_t s)
{
    return s < 60 ? 10 : s < 300 ? 30 : s < 1200 ? 60 : s < 7200 ? 300 : 900;
}

uint32_t tmr_dial(uint32_t secs, int dir)
{
    if (dir > 0) {
        uint32_t st = dial_step(secs);
        secs = (secs / st + 1) * st;
        return secs > TMR_MAX_S ? TMR_MAX_S : secs;
    }
    if (dir < 0 && secs > 0) {
        uint32_t st = dial_step(secs - 1);
        return (secs - 1) / st * st;
    }
    return secs;
}

void tmr_fmt(int64_t ms, char *buf, size_t n)
{
    if (ms < 0) ms = 0;
    int64_t s = (ms + 999) / 1000;
    int h = (int)(s / 3600), m = (int)(s / 60 % 60), sec = (int)(s % 60);
    if (h) snprintf(buf, n, "%d:%02d:%02d", h, m, sec);
    else snprintf(buf, n, "%d:%02d", m, sec);
}

void tmr_fmt_dur(uint32_t s, char *buf, size_t n)
{
    unsigned h = s / 3600, m = s / 60 % 60, sec = s % 60;
    if (h && m) snprintf(buf, n, "%u h %u min", h, m);
    else if (h) snprintf(buf, n, "%u h", h);
    else if (m && sec) snprintf(buf, n, "%u min %u s", m, sec);
    else if (m) snprintf(buf, n, "%u min", m);
    else snprintf(buf, n, "%u s", sec);
}

/* ---------------- sound ---------------- */

// pitches (Hz)
#define C6 1047
#define D6 1175
#define E6 1319
#define F6 1397
#define G6 1568
#define A6 1760
#define B6 1976
#define C7 2093
#define E7 2637
#define G5 784
#define A5 880
#define E5 659

static const note_t rt_chime[] = {   // a bright arpeggio, like a small bell
    {C6, 0, 150, 80, WAVE_BELL}, {E6, 0, 150, 80, WAVE_BELL}, {G6, 0, 150, 85, WAVE_BELL},
    {C7, 0, 700, 100, WAVE_BELL}, {0, 0, 700, 0, 0},
};
static const note_t rt_musicbox[] = {   // a short tune from a music box
    {G6, 0, 220, 85, WAVE_BELL}, {E6, 0, 220, 80, WAVE_BELL}, {C6, 0, 220, 80, WAVE_BELL},
    {E6, 0, 220, 80, WAVE_BELL}, {G6, 0, 220, 85, WAVE_BELL}, {C7, 0, 440, 100, WAVE_BELL},
    {A6, 0, 220, 85, WAVE_BELL}, {G6, 0, 660, 90, WAVE_BELL}, {0, 0, 600, 0, 0},
};
static const note_t rt_beep[] = {   // the classic kitchen timer: four beeps
    {2000, 0, 110, 85, WAVE_BEEP}, {0, 0, 90, 0, 0}, {2000, 0, 110, 85, WAVE_BEEP}, {0, 0, 90, 0, 0},
    {2000, 0, 110, 85, WAVE_BEEP}, {0, 0, 90, 0, 0}, {2000, 0, 110, 85, WAVE_BEEP}, {0, 0, 700, 0, 0},
};
static const note_t rt_birds[] = {   // chirps that slide up
    {2300, 3600, 70, 75, WAVE_SOFT}, {0, 0, 50, 0, 0}, {2500, 3900, 70, 80, WAVE_SOFT}, {0, 0, 50, 0, 0},
    {2600, 4100, 90, 85, WAVE_SOFT}, {0, 0, 350, 0, 0}, {3200, 2400, 120, 70, WAVE_SOFT}, {0, 0, 60, 0, 0},
    {2300, 3600, 70, 75, WAVE_SOFT}, {0, 0, 700, 0, 0},
};
static const note_t rt_zen[] = {   // slow, deep strokes: for the end of a pomodoro
    {A5, 0, 1600, 100, WAVE_BELL}, {E6, 0, 1600, 80, WAVE_BELL}, {0, 0, 600, 0, 0},
};
static const note_t rt_rise[] = {   // gets more insistent
    {E5, 0, 120, 60, WAVE_SOFT}, {G5, 0, 120, 65, WAVE_SOFT}, {C6, 0, 120, 70, WAVE_SOFT},
    {E6, 0, 120, 80, WAVE_SOFT}, {G6, 0, 120, 90, WAVE_SOFT}, {C7, 0, 120, 95, WAVE_SOFT},
    {E7, 0, 300, 100, WAVE_BELL}, {0, 0, 500, 0, 0},
};

static const struct { const note_t *n; int count; } tones[] = {
    {rt_chime, sizeof(rt_chime) / sizeof(note_t)},
    {rt_musicbox, sizeof(rt_musicbox) / sizeof(note_t)},
    {rt_beep, sizeof(rt_beep) / sizeof(note_t)},
    {rt_birds, sizeof(rt_birds) / sizeof(note_t)},
    {rt_zen, sizeof(rt_zen) / sizeof(note_t)},
    {rt_rise, sizeof(rt_rise) / sizeof(note_t)},
};
#define N_TONES ((int)(sizeof(tones) / sizeof(tones[0])))

int ringtone_count(void) { return N_TONES; }

const note_t *ringtone(int i, int *count)
{
    if (i < 0 || i >= N_TONES) i = 0;
    *count = tones[i].count;
    return tones[i].n;
}

uint32_t ringtone_ms(int i)
{
    int c;
    const note_t *n = ringtone(i, &c);
    uint32_t ms = 0;
    for (int k = 0; k < c; k++) ms += n[k].ms;
    return ms;
}

static void note_begin(synth_t *s)
{
    s->pos = 0;
    s->len = s->idx < s->count ? (uint32_t)s->notes[s->idx].ms * (uint32_t)s->rate / 1000 : 0;
    s->ph = s->ph2 = s->ph3 = 0;
    s->env = 0;
}

void synth_start(synth_t *s, const note_t *notes, int count, int rate)
{
    memset(s, 0, sizeof(*s));
    s->notes = notes;
    s->count = count;
    s->rate = rate;
    note_begin(s);
}

static float sine1(float ph) { return sinf(ph * 6.2831853f); }

int synth_fill(synth_t *s, int16_t *out, int frames, int amp)
{
    int k = 0;
    while (k < frames && s->idx < s->count) {
        const note_t *n = &s->notes[s->idx];
        if (s->pos >= s->len) { s->idx++; note_begin(s); continue; }
        float v = 0;
        if (n->hz) {
            float t = (float)s->pos / s->len;
            float hz = n->hz2 ? n->hz + (n->hz2 - n->hz) * t : n->hz;
            float sec = (float)s->pos / s->rate;
            float rel = (float)(s->len - s->pos) / s->rate;   // seconds to the end of the note
            float env;
            if (n->wave == WAVE_BELL) {   // a strike: quick attack, a long ring that fades
                float tau = n->ms / 1000.0f / 3.2f;
                env = (sec < 0.004f ? sec / 0.004f : expf(-(sec - 0.004f) / tau));
                v = sine1(s->ph) * 0.62f + sine1(s->ph2) * 0.25f * expf(-sec / (tau * 0.4f)) + sine1(s->ph3) * 0.13f * expf(-sec / (tau * 0.25f));
                s->ph2 += hz * 2.0f / s->rate;
                s->ph3 += hz * 3.01f / s->rate;
            } else if (n->wave == WAVE_BEEP) {   // a rounded square: odd harmonics
                env = sec < 0.006f ? sec / 0.006f : 1;
                v = sine1(s->ph) * 0.7f + sine1(s->ph3) * 0.22f;
                s->ph3 += hz * 3.0f / s->rate;
            } else {
                env = sec < 0.01f ? sec / 0.01f : 1;
                v = sine1(s->ph);
            }
            if (rel < 0.006f) env *= rel / 0.006f;   // no click at the end
            s->ph += hz / s->rate;
            if (s->ph >= 1) s->ph -= 1;
            if (s->ph2 >= 1) s->ph2 -= (float)(int)s->ph2;
            if (s->ph3 >= 1) s->ph3 -= (float)(int)s->ph3;
            v *= env * n->vol / 100.0f;
        }
        int x = (int)(v * amp);
        out[k++] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
        s->pos++;
    }
    return k;
}

int sound_amp(int level)
{
    if (level <= 0) return 0;
    if (level > 10) level = 10;
    return 300 + level * level * 140;   // 10: 14300
}

/* ---------------- Morse ---------------- */

static const struct { char c; const char *m; } MORSE[] = {
    {'A', ".-"}, {'B', "-..."}, {'C', "-.-."}, {'D', "-.."}, {'E', "."}, {'F', "..-."}, {'G', "--."},
    {'H', "...."}, {'I', ".."}, {'J', ".---"}, {'K', "-.-"}, {'L', ".-.."}, {'M', "--"}, {'N', "-."},
    {'O', "---"}, {'P', ".--."}, {'Q', "--.-"}, {'R', ".-."}, {'S', "..."}, {'T', "-"}, {'U', "..-"},
    {'V', "...-"}, {'W', ".--"}, {'X', "-..-"}, {'Y', "-.--"}, {'Z', "--.."},
    {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"}, {'4', "....-"}, {'5', "....."},
    {'6', "-...."}, {'7', "--..."}, {'8', "---.."}, {'9', "----."},
    {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'/', "-..-."}, {'=', "-...-"}, {'+', ".-.-."},
    {'-', "-....-"}, {'\'', ".----."}, {'!', "-.-.--"}, {'(', "-.--."}, {')', "-.--.-"}, {':', "---..."},
    {';', "-.-.-."}, {'"', ".-..-."}, {'@', ".--.-."}, {'&', ".-..."},
};
#define N_MORSE (int)(sizeof(MORSE) / sizeof(MORSE[0]))

int morse_count(void) { return N_MORSE; }
char morse_nth(int i) { return i >= 0 && i < N_MORSE ? MORSE[i].c : 0; }

const char *morse_code(char c)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    for (int i = 0; i < N_MORSE; i++) if (MORSE[i].c == c) return MORSE[i].m;
    return NULL;
}

char morse_char(const char *code)
{
    if (!code || !code[0]) return 0;
    for (int i = 0; i < N_MORSE; i++) if (!strcmp(MORSE[i].m, code)) return MORSE[i].c;
    return 0;
}

void morse_pretty(const char *code, char *o, size_t n)
{
    size_t k = 0;
    for (const char *c = code; c && *c && k + 5 < n; c++) {
        if (k) o[k++] = ' ';
        memcpy(o + k, *c == '-' ? "\xE2\x80\x94" : "\xE2\x80\xA2", 3);
        k += 3;
    }
    if (n) o[k < n ? k : n - 1] = 0;
}

// accented letters (UTF-8 Latin-1) without the accent; anything else outside ASCII: 0
static char morse_plain(const unsigned char *s, int *skip)
{
    *skip = 0;
    if (s[0] == 0xC3 && s[1]) {
        unsigned c1 = s[1];
        *skip = 1;
        if ((c1 >= 0x80 && c1 <= 0x85) || (c1 >= 0xA0 && c1 <= 0xA5)) return 'A';
        if (c1 == 0x87 || c1 == 0xA7) return 'C';
        if ((c1 >= 0x88 && c1 <= 0x8B) || (c1 >= 0xA8 && c1 <= 0xAB)) return 'E';
        if ((c1 >= 0x8C && c1 <= 0x8F) || (c1 >= 0xAC && c1 <= 0xAF)) return 'I';
        if (c1 == 0x91 || c1 == 0xB1) return 'N';
        if ((c1 >= 0x92 && c1 <= 0x96) || (c1 >= 0xB2 && c1 <= 0xB6)) return 'O';
        if ((c1 >= 0x99 && c1 <= 0x9C) || (c1 >= 0xB9 && c1 <= 0xBC)) return 'U';
        return 0;
    }
    if (s[0] >= 0x80) {   // other multi-byte characters: skip the whole sequence
        while (s[*skip + 1] >= 0x80 && s[*skip + 1] < 0xC0) (*skip)++;
        return 0;
    }
    return (char)s[0];
}

int morse_timeline(const char *text, int char_wpm, int eff_wpm, int16_t *out, int max)
{
    if (char_wpm < 5) char_wpm = 5;
    if (eff_wpm <= 0 || eff_wpm > char_wpm) eff_wpm = char_wpm;
    float u = 1200.0f / char_wpm, fu = u;
    if (eff_wpm < char_wpm) {
        // Farnsworth: the extra time goes into the 19 gap units of "PARIS"
        float ta = (60.0f * char_wpm - 37.2f * eff_wpm) / (char_wpm * eff_wpm) * 1000.0f;
        fu = ta / 19.0f;
    }
    int n = 0;
#define PUT(v) do { int v_ = (int)(v); \
        if (n && out[n - 1] < 0 && v_ < 0) { int s_ = out[n - 1] + v_; out[n - 1] = (int16_t)(s_ < -32000 ? -32000 : s_); } \
        else if (n < max) out[n++] = (int16_t)v_; } while (0)
    for (const unsigned char *s = (const unsigned char *)text; *s; s++) {
        int skip;
        char c = morse_plain(s, &skip);
        s += skip;
        if (c == ' ' || c == '\n') { PUT(-4 * fu); continue; }   // with the letter gap before: 7
        const char *m = c ? morse_code(c) : NULL;
        if (!m) continue;
        for (const char *e = m; *e; e++) {
            PUT((*e == '-' ? 3 : 1) * u);
            if (e[1]) PUT(-u);
        }
        PUT(-3 * fu);
    }
#undef PUT
    return n;
}

int morse_notes(const char *text, int char_wpm, int eff_wpm, int hz, note_t *out, int max)
{
    static int16_t tl[1024];
    int n = morse_timeline(text, char_wpm, eff_wpm, tl, max < 1024 ? max : 1024);
    for (int i = 0; i < n; i++) {
        int ms = tl[i] < 0 ? -tl[i] : tl[i];
        out[i] = (note_t){tl[i] > 0 ? (uint16_t)hz : 0, 0, (uint16_t)ms, 100, WAVE_SOFT};
    }
    return n;
}

void md_init(morse_dec_t *d, int wpm)
{
    memset(d, 0, sizeof(*d));
    d->unit = 1200.0f / (wpm > 0 ? wpm : 12);
    d->word_done = true;
}

void md_clear(morse_dec_t *d)
{
    d->len = 0;
    d->text[0] = 0;
    d->n = 0;
    d->word_done = true;
    d->got = false;
}

int md_wpm(const morse_dec_t *d) { return (int)(1200 / d->unit + 0.5f); }

static void md_put(morse_dec_t *d, char c)
{
    if (d->len >= (int)sizeof(d->text) - 1) {   // keeps the last characters
        memmove(d->text, d->text + 40, d->len - 40);
        d->len -= 40;
    }
    d->text[d->len++] = c;
    d->text[d->len] = 0;
}

static void md_range(const morse_dec_t *d, int *mn, int *mx)
{
    *mn = 1 << 30;
    *mx = 0;
    for (int i = 0; i < d->n; i++) {
        if (d->dur[i] < *mn) *mn = d->dur[i];
        if (d->dur[i] > *mx) *mx = d->dur[i];
    }
}

// dots and dashes of the letter: with short and long signs (one at least twice the other)
// they are told apart by each other, whatever the speed; all alike, the unit decides
static void md_classify(const morse_dec_t *d, char *out)
{
    int mn, mx;
    md_range(d, &mn, &mx);
    bool mixed = mx >= 2 * mn;
    float mid = (mn + mx) / 2.0f;
    for (int i = 0; i < d->n; i++) out[i] = (mixed ? d->dur[i] > mid : d->dur[i] > 2.0f * d->unit) ? '-' : '.';
    out[d->n] = 0;
}

void md_signs(const morse_dec_t *d, char *out, size_t n)
{
    char c[8];
    md_classify(d, c);
    snprintf(out, n, "%s", c);
}

void md_mark(morse_dec_t *d, int ms)
{
    if (ms < 15) return;   // a click, not a sign
    if (d->n < 7) d->dur[d->n++] = (int16_t)(ms > 30000 ? 30000 : ms);
    // the unit follows the sender (people do not keep a perfect rhythm)
    int mn, mx;
    md_range(d, &mn, &mx);
    if (mx >= 2 * mn) {   // dots and dashes in the same letter: the unit is measured directly
        float mid = (mn + mx) / 2.0f, s = 0;
        int k = 0;
        for (int i = 0; i < d->n; i++) if (d->dur[i] <= mid) { s += d->dur[i]; k++; }
        if (k) d->unit = d->unit * 0.5f + (s / k) * 0.5f;
    } else if (ms < 0.6f * d->unit) d->unit = d->unit * 0.6f + ms * 0.4f;            // faster: a dot
    else if (ms > 4.5f * d->unit) d->unit = d->unit * 0.6f + ms / 3.0f * 0.4f;     // slower: a dash
    else d->unit = d->unit * 0.85f + (ms > 2.0f * d->unit ? ms / 3.0f : ms) * 0.15f;
    if (d->unit < 24) d->unit = 24;     // 50 wpm
    if (d->unit > 300) d->unit = 300;   // 4 wpm
    d->word_done = false;
}

void md_gap(morse_dec_t *d, int ms)
{
    // the letter ends after 2 units of silence; a sender much slower than the unit guessed so
    // far keys dots far longer than it: a gap as long as such a dot is still inside the letter
    float end = 2.0f * d->unit;
    if (d->n) {
        int mn, mx;
        md_range(d, &mn, &mx);
        if (mn < 2.5f * d->unit && 1.5f * mn > end) end = 1.5f * mn;
    }
    if (d->n && ms > end) {   // the letter is over
        md_classify(d, d->cur);
        char c = morse_char(d->cur);
        d->last = c ? c : '?';
        d->got = true;
        md_put(d, d->last);
        d->n = 0;
    }
    if (!d->n && !d->word_done && ms > 5.0f * d->unit) {   // the word is over
        if (d->len && d->text[d->len - 1] != ' ') md_put(d, ' ');
        d->word_done = true;
    }
}

void koch_init(koch_t *k)
{
    memset(k, 0, sizeof(*k));
    k->level = 2;
}

int koch_recent_pct(const koch_t *k)
{
    int ok = 0;
    for (int i = 0; i < k->recent_n; i++) ok += (k->recent >> i) & 1;
    return k->recent_n ? ok * 100 / k->recent_n : 0;
}

int koch_pick(const koch_t *k, int prev, uint32_t (*rnd)(void))
{
    int n = k->level < 2 ? 2 : k->level > KOCH_N ? KOCH_N : k->level;
    for (int tries = 0; tries < 8; tries++) {
        int pick = n - 1;
        if (rnd() % 100 >= 30) {   // 30 %: the newest letter; else weighted by the mistakes
            float w[KOCH_N], tot = 0;
            for (int i = 0; i < n; i++) {
                float err = k->tot[i] ? 1.0f - (float)k->ok[i] / k->tot[i] : 0.5f;
                w[i] = 0.3f + err;
                tot += w[i];
            }
            float x = (rnd() % 10000) / 10000.0f * tot;
            for (int i = 0; i < n; i++) if ((x -= w[i]) <= 0) { pick = i; break; }
        }
        if (pick != prev) return pick;
    }
    return (prev + 1) % n;
}

bool koch_answer(koch_t *k, int idx, bool right)
{
    if (idx >= 0 && idx < KOCH_N && k->tot[idx] < 250) { k->tot[idx]++; if (right) k->ok[idx]++; }
    k->recent = (k->recent << 1) | (right ? 1 : 0);
    if (k->recent_n < 20) k->recent_n++;
    if (k->recent_n >= 20 && koch_recent_pct(k) >= 90 && k->level < KOCH_N) {
        k->level++;
        k->recent = 0;
        k->recent_n = 0;
        return true;
    }
    return false;
}

/* ---------------- optional hardware ---------------- */

int hw_present(bool no_speaker, int gps_setting, int gps_found)
{
    int p = no_speaker ? 0 : HW_SPEAKER;
    if (gps_setting == HW_GPS_YES || (gps_setting == HW_GPS_AUTO && gps_found != HW_FOUND_NO)) p |= HW_GPS;
    return p;
}

bool hw_app_shown(int needs, int present) { return (needs & present) == needs; }

/* ---------------- log ring ---------------- */

void logring_init(logring_t *r, uint32_t size)
{
    r->head = r->len = 0;
    r->size = size;
    r->magic = LOGRING_MAGIC;
}

bool logring_valid(const logring_t *r, uint32_t size)
{
    return r->magic == LOGRING_MAGIC && r->size == size && r->head < size && r->len <= size;
}

void logring_add(logring_t *r, char *buf, const char *s, size_t n)
{
    if (n >= r->size) { s += n - (r->size - 1); n = r->size - 1; }   // only the end fits
    while (n) {
        size_t k = r->size - r->head;
        if (k > n) k = n;
        memcpy(buf + r->head, s, k);
        r->head = (r->head + k) % r->size;
        r->len = r->len + k > r->size ? r->size : r->len + k;
        s += k;
        n -= k;
    }
}

size_t logring_copy(const logring_t *r, const char *buf, char *out, size_t n)
{
    uint32_t start = (r->head + r->size - r->len) % r->size, len = r->len;
    if (len == r->size) {   // wrapped: the oldest line is cut, skip to the next one
        uint32_t i = 0;
        while (i < len && buf[(start + i) % r->size] != '\n') i++;
        if (i < len) i++;
        start = (start + i) % r->size;
        len -= i;
    }
    if (len > n) { start = (start + len - n) % r->size; len = n; }
    for (uint32_t i = 0; i < len; i++) out[i] = buf[(start + i) % r->size];
    return len;
}
