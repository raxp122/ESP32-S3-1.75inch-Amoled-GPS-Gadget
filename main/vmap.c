// vmap.c - see vmap.h
#include "vmap.h"
#include "core.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

#define MAX_FILES  8
#define CACHE      64            // tile blobs kept in memory
#define MAX_PTS    1024
#define RGB(r, g, b) (uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3))

typedef struct {
    char path[96];
    FILE *f;
    amv_header_t h;
    uint8_t *index;
} mapfile_t;

typedef struct { int file; uint8_t level; uint32_t x, y, size, used; uint8_t *blob; } cached_t;

static mapfile_t files[MAX_FILES];
static int n_files;
static cached_t cache[CACHE];
static uint32_t clock_;
static int16_t *pts;           // decoded points
static int *sx, *sy;           // on screen

/* ---------------- files ---------------- */

static void *big_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

void vmap_unload(void)
{
    for (int i = 0; i < n_files; i++) {
        if (files[i].f) fclose(files[i].f);
        heap_caps_free(files[i].index);
    }
    memset(files, 0, sizeof(files));
    n_files = 0;
    for (int i = 0; i < CACHE; i++) { heap_caps_free(cache[i].blob); memset(&cache[i], 0, sizeof(cache[i])); }
}

int vmap_load(void)
{
    vmap_unload();
    if (!pts) {
        pts = big_alloc(MAX_PTS * 2 * sizeof(int16_t));
        sx = big_alloc(MAX_PTS * sizeof(int));
        sy = big_alloc(MAX_PTS * sizeof(int));
        if (!pts || !sx || !sy) return 0;
    }
    DIR *d = opendir(MAPS_DIR);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) && n_files < MAX_FILES) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcasecmp(e->d_name + l - 4, ".amv")) continue;
        mapfile_t *m = &files[n_files];
        snprintf(m->path, sizeof(m->path), MAPS_DIR "/%s", e->d_name);
        m->f = fopen(m->path, "rb");
        if (!m->f) continue;
        uint8_t hb[AMV_HEADER];
        fseek(m->f, 0, SEEK_END);
        long size = ftell(m->f);
        fseek(m->f, 0, SEEK_SET);
        if (fread(hb, 1, AMV_HEADER, m->f) != AMV_HEADER || !amv_parse_header(hb, AMV_HEADER, (uint32_t)size, &m->h) ||
            !(m->index = big_alloc((size_t)m->h.count * AMV_ENTRY)) ||
            fread(m->index, 1, (size_t)m->h.count * AMV_ENTRY, m->f) != (size_t)m->h.count * AMV_ENTRY) {
            fclose(m->f);
            heap_caps_free(m->index);
            memset(m, 0, sizeof(*m));
            continue;
        }
        n_files++;
    }
    closedir(d);
    return n_files;
}

bool vmap_covers(double lat, double lon)
{
    for (int i = 0; i < n_files; i++) {
        amv_header_t *h = &files[i].h;
        if (lat * 1e6 >= h->s && lat * 1e6 <= h->n && lon * 1e6 >= h->w && lon * 1e6 <= h->e) return true;
    }
    return false;
}

static const uint8_t *blob(int fi, int level, uint32_t x, uint32_t y, uint32_t *len)
{
    for (int i = 0; i < CACHE; i++) {
        cached_t *c = &cache[i];
        if (c->blob && c->file == fi && c->level == level && c->x == x && c->y == y) {
            c->used = ++clock_;
            *len = c->size;
            return c->blob;
        }
    }
    mapfile_t *m = &files[fi];
    int k = amv_find(m->index, m->h.count, level, x, y);
    if (k < 0) return NULL;
    amv_entry_t e;
    amv_entry(m->index, (uint32_t)k, &e);
    if (e.size == 0 || e.size > 4 * 1024 * 1024) return NULL;
    int victim = 0;
    for (int i = 1; i < CACHE; i++)
        if (!cache[i].blob || (cache[victim].blob && cache[i].used < cache[victim].used)) victim = i;
    cached_t *c = &cache[victim];
    heap_caps_free(c->blob);
    memset(c, 0, sizeof(*c));
    uint8_t *b = big_alloc(e.size);
    if (!b) return NULL;
    if (fseek(m->f, e.offset, SEEK_SET) || fread(b, 1, e.size, m->f) != e.size) { heap_caps_free(b); return NULL; }
    *c = (cached_t){.file = fi, .level = (uint8_t)level, .x = x, .y = y, .size = e.size, .used = ++clock_, .blob = b};
    *len = e.size;
    return b;
}

/* ---------------- drawing ---------------- */

static uint16_t *fb;
static int W, H;

static inline void put(int x, int y, uint16_t c) { if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) fb[y * W + x] = c; }

static void hspan(int y, int x0, int x1, uint16_t c)
{
    if ((unsigned)y >= (unsigned)H) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    for (int x = x0; x <= x1; x++) fb[y * W + x] = c;
}

// Cohen-Sutherland against the frame grown by m
static int code(int x, int y, int m) { return (x < -m) | (x >= W + m) << 1 | (y < -m) << 2 | (y >= H + m) << 3; }

static bool clip(int *x0, int *y0, int *x1, int *y1, int m)
{
    int c0 = code(*x0, *y0, m), c1 = code(*x1, *y1, m);
    for (int it = 0; it < 8; it++) {
        if (!(c0 | c1)) return true;
        if (c0 & c1) return false;
        int c = c0 ? c0 : c1;
        double x, y, dx = *x1 - *x0, dy = *y1 - *y0;
        if (c & 8) { y = H + m - 1; x = *x0 + dx * (y - *y0) / dy; }
        else if (c & 4) { y = -m; x = *x0 + dx * (y - *y0) / dy; }
        else if (c & 2) { x = W + m - 1; y = *y0 + dy * (x - *x0) / dx; }
        else { x = -m; y = *y0 + dy * (x - *x0) / dx; }
        if (c == c0) { *x0 = (int)x; *y0 = (int)y; c0 = code(*x0, *y0, m); }
        else { *x1 = (int)x; *y1 = (int)y; c1 = code(*x1, *y1, m); }
    }
    return false;
}

static void line(int x0, int y0, int x1, int y1, int w, uint16_t c)
{
    if (!clip(&x0, &y0, &x1, &y1, w)) return;
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), stx = x0 < x1 ? 1 : -1, sty = y0 < y1 ? 1 : -1, err = dx + dy;
    bool steep = -dy > dx;
    int lo = -(w - 1) / 2, hi = w / 2;
    for (;;) {
        // thickness across the main direction of the line
        if (w <= 1) put(x0, y0, c);
        else if (steep) for (int k = lo; k <= hi; k++) put(x0 + k, y0, c);
        else for (int k = lo; k <= hi; k++) put(x0, y0 + k, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += stx; }
        if (e2 <= dx) { err += dx; y0 += sty; }
    }
}

// scanline fill, even-odd
static void fill_poly(const int *px, const int *py, int n, uint16_t c)
{
    int ymin = H, ymax = -1;
    for (int i = 0; i < n; i++) { if (py[i] < ymin) ymin = py[i]; if (py[i] > ymax) ymax = py[i]; }
    if (ymin < 0) ymin = 0;
    if (ymax >= H) ymax = H - 1;
    int xs[64];
    for (int y = ymin; y <= ymax; y++) {
        int k = 0;
        for (int i = 0, j = n - 1; i < n && k < 64; j = i++) {
            if ((py[i] > y) != (py[j] > y))
                xs[k++] = px[i] + (int)((long long)(y - py[i]) * (px[j] - px[i]) / (py[j] - py[i]));
        }
        for (int a = 1; a < k; a++) { int v = xs[a], b = a - 1; while (b >= 0 && xs[b] > v) { xs[b + 1] = xs[b]; b--; } xs[b + 1] = v; }
        for (int a = 0; a + 1 < k; a += 2) hspan(y, xs[a], xs[a + 1], c);
    }
}

/* ---------------- styles ---------------- */

typedef struct { uint16_t col, glow; float width; float min_zoom; } style_t;

static style_t style(int kind)
{
    switch (kind) {
    case AMV_MOTORWAY:  return (style_t){RGB(255, 70, 200), RGB(70, 18, 56), 4.5f, 0};
    case AMV_PRIMARY:   return (style_t){RGB(255, 200, 80), RGB(64, 48, 18), 3.5f, 0};
    case AMV_SECONDARY: return (style_t){RGB(150, 110, 255), RGB(36, 26, 64), 3.0f, 10};
    case AMV_TERTIARY:  return (style_t){RGB(60, 200, 240), RGB(14, 48, 60), 2.5f, 11.5f};
    case AMV_STREET:    return (style_t){RGB(50, 130, 160), 0, 2.0f, 13};
    case AMV_SERVICE:   return (style_t){RGB(60, 75, 90), 0, 1.4f, 14.5f};
    case AMV_PATH:      return (style_t){RGB(80, 80, 110), 0, 1.0f, 15};
    case AMV_RAIL:      return (style_t){RGB(110, 110, 130), 0, 1.5f, 11};
    case AMV_RIVER:     return (style_t){RGB(40, 120, 210), 0, 3.0f, 0};
    case AMV_STREAM:    return (style_t){RGB(30, 90, 160), 0, 1.0f, 14};
    case AMV_WATER:     return (style_t){RGB(6, 22, 52), RGB(30, 100, 180), 1, 0};
    case AMV_GREEN:     return (style_t){RGB(8, 30, 18), 0, 1, 0};
    default:            return (style_t){RGB(22, 22, 34), RGB(40, 40, 60), 1, 16};   // buildings
    }
}

/* ---------------- render ---------------- */

// the name is copied: the tile it came from may leave the cache before the labels are placed
typedef struct { char name[40]; uint32_t len; int x, y, prio; } cand_t;

bool vmap_render(uint16_t *buf, int w, int h, double lat, double lon, float zoom, float rot,
                 vmap_label_t *labels, int max_labels, int *n_labels)
{
    fb = buf; W = w; H = h;
    memset(buf, 0, (size_t)w * h * 2);
    *n_labels = 0;
    int level = zoom >= 13.5f ? 14 : zoom >= 10.5f ? 11 : 8;
    double cx, cy;
    map_project(lat, lon, level, &cx, &cy);
    cx /= 256; cy /= 256;   // in tiles
    double tile_px = 256 * pow(2, zoom - level);
    double radius = sqrt((double)w * w + (double)h * h) / 2 / tile_px + 0.05;
    double a = -rot * M_PI / 180, ca = cos(a), sa = sin(a);
    int tx0 = (int)floor(cx - radius), tx1 = (int)floor(cx + radius), ty0 = (int)floor(cy - radius), ty1 = (int)floor(cy + radius);
    bool any = false;
    static cand_t cand[64];
    int nc = 0;
    // three passes: areas, then lines from the smallest to the main roads (so they end on top)
    for (int pass = 0; pass < 3; pass++) {
        for (int fi = 0; fi < n_files; fi++)
            for (int tx = tx0; tx <= tx1; tx++)
                for (int ty = ty0; ty <= ty1; ty++) {
                    uint32_t len;
                    const uint8_t *b = blob(fi, level, (uint32_t)tx, (uint32_t)ty, &len);
                    if (!b) continue;
                    any = true;
                    amv_tile_t t;
                    amv_feature_t f;
                    if (!amv_tile_open(&t, b, len)) continue;
                    while (amv_next(&t, &f, pts, MAX_PTS)) {
                        bool area = f.area;
                        bool major = f.kind <= AMV_TERTIARY || f.kind == AMV_RIVER;
                        if (pass == 0 ? !area : area || (pass == 1) == major) continue;
                        style_t st = style(f.kind);
                        if (zoom < st.min_zoom) continue;
                        int n = f.n < MAX_PTS ? (int)f.n : MAX_PTS;
                        for (int i = 0; i < n; i++) {
                            double dx = (tx - cx + pts[2 * i] / (double)AMV_UNITS) * tile_px;
                            double dy = (ty - cy + pts[2 * i + 1] / (double)AMV_UNITS) * tile_px;
                            sx[i] = (int)lround(dx * ca - dy * sa) + w / 2;
                            sy[i] = (int)lround(dx * sa + dy * ca) + h / 2;
                        }
                        if (area) {
                            fill_poly(sx, sy, n, st.col);
                            if (st.glow) for (int i = 0; i < n; i++) line(sx[i], sy[i], sx[(i + 1) % n], sy[(i + 1) % n], 1, st.glow);
                            continue;
                        }
                        // wider when zoomed in, thinner far away
                        float lw = st.width * powf(2, (zoom - 15) * 0.5f);
                        if (lw < 1) lw = 1;
                        if (lw > 12) lw = 12;
                        int iw = (int)(lw + 0.5f);
                        if (st.glow) for (int i = 1; i < n; i++) line(sx[i - 1], sy[i - 1], sx[i], sy[i], iw + 4, st.glow);
                        for (int i = 1; i < n; i++) line(sx[i - 1], sy[i - 1], sx[i], sy[i], iw, st.col);
                        // a name: in the middle of the line, if it is on screen
                        // a name: on the line, in a ring around the position (not on the dot, not
                        // at the rim); vertices and segment middles are the places tried
                        if (f.named && zoom >= 14.5f && nc < 64) {
                            int best = -1, bx = 0, by = 0, bd = 1 << 30;
                            for (int i = 0; i < 2 * n - 1; i++) {
                                int x = i % 2 ? (sx[i / 2] + sx[i / 2 + 1]) / 2 : sx[i / 2];
                                int y = i % 2 ? (sy[i / 2] + sy[i / 2 + 1]) / 2 : sy[i / 2];
                                int r2 = (x - w / 2) * (x - w / 2) + (y - h / 2) * (y - h / 2);
                                if (r2 < 50 * 50 || r2 > 165 * 165) continue;
                                int d = abs(r2 - 115 * 115);
                                if (d < bd) { bd = d; best = i; bx = x; by = y; }
                            }
                            if (best >= 0) {
                                cand_t *cd = &cand[nc++];
                                uint32_t L = f.name_len < sizeof(cd->name) - 1 ? f.name_len : sizeof(cd->name) - 1;
                                while (L < f.name_len && L > 0 && ((uint8_t)f.name[L] & 0xC0) == 0x80) L--;   // whole UTF-8 characters
                                memcpy(cd->name, f.name, L);
                                cd->name[L] = 0;
                                cd->len = L;
                                cd->x = bx; cd->y = by; cd->prio = f.kind;
                            }
                        }
                    }
                }
    }
    if (!any) {   // no map here: a dim grid that moves and turns with the position
        uint16_t g = RGB(26, 26, 36);
        double step = 64, fx = fmod(cx * tile_px, step), fy = fmod(cy * tile_px, step);
        for (int i = -6; i <= 6; i++) {
            double u = i * step - fx, v = i * step - fy, L = 400;
            line((int)(w / 2 + u * ca + L * sa), (int)(h / 2 + u * sa - L * ca),
                 (int)(w / 2 + u * ca - L * sa), (int)(h / 2 + u * sa + L * ca), 1, g);
            line((int)(w / 2 - L * ca - v * sa), (int)(h / 2 - L * sa + v * ca),
                 (int)(w / 2 + L * ca - v * sa), (int)(h / 2 + L * sa + v * ca), 1, g);
        }
    }
    // names: the most important roads first, no two too close or with the same name
    for (int p = 0; p <= AMV_RIVER && *n_labels < max_labels; p++)
        for (int i = 0; i < nc && *n_labels < max_labels; i++) {
            if (cand[i].prio != p) continue;
            bool ok = true;
            for (int j = 0; j < *n_labels && ok; j++) {
                vmap_label_t *l = &labels[j];
                if (abs(l->x - cand[i].x) < 110 && abs(l->y - cand[i].y) < 26) ok = false;
                if (strlen(l->text) == (cand[i].len < 39 ? cand[i].len : 39) && !strncmp(l->text, cand[i].name, strlen(l->text))) ok = false;
            }
            if (!ok) continue;
            vmap_label_t *l = &labels[(*n_labels)++];
            uint32_t n = cand[i].len < sizeof(l->text) - 1 ? cand[i].len : sizeof(l->text) - 1;
            while (n < cand[i].len && n > 0 && ((uint8_t)cand[i].name[n] & 0xC0) == 0x80) n--;   // whole UTF-8 characters
            memcpy(l->text, cand[i].name, n);
            l->text[n] = 0;
            l->x = cand[i].x;
            l->y = cand[i].y;
        }
    return any;
}
