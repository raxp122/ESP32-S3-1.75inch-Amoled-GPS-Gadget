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
