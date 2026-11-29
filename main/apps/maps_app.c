// maps_app.c - Settings › Maps: download the vector maps of an area and delete them.
//
// The catalog (catalog.txt of the "maps" release, built by .github/workflows/maps.yml from
// OpenStreetMap extracts) lists the areas by continent, country and area with their size. Each
// level is a round menu with a search on top (on-screen keyboard); an area opens a page with
// its size and the free space on the microSD, where a tap downloads it into /amulet/maps.
#include "ui.h"
#include "core.h"
#include "keyboard.h"
#include "ota.h"
#include "packs.h"
#include "sd.h"
#include "vmap.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"

#define MAPS_URL   "https://github.com/" OTA_REPO "/releases/download/maps/"
#define CATALOG    MAPS_DIR "/catalog.txt"
#define MAX_ENTRY  400
#define MAX_ITEMS  (MAX_ENTRY + 3)

static char *cat_text;
static map_entry_t entries[MAX_ENTRY];
static int n_entries;
static bool cat_loading;

static void free_space(char *b, int n)
{
    uint64_t t = 0, f = 0;
    if (!sd_space(&t, &f)) { snprintf(b, n, "%s", T(S_NO_SD)); return; }
    fmt_bytes(f, b, n);
}

static bool load_catalog(void)
{
    int len = 0;
    FILE *f = fopen(CATALOG, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    len = (int)ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > 256 * 1024) { fclose(f); return false; }
    char *t = heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM);
    if (!t) { fclose(f); return false; }
    bool ok = fread(t, 1, len, f) == (size_t)len;
    fclose(f);
    if (!ok) { heap_caps_free(t); return false; }
    t[len] = 0;
    heap_caps_free(cat_text);
    cat_text = t;
    n_entries = catalog_parse(cat_text, entries, MAX_ENTRY);
    return n_entries > 0;
}

/* ---------------- browsing: continent, country, area ---------------- */

static char filter[3][32];
static const char *chosen[2];                   // continent, country
static menu_item_t items[3][MAX_ITEMS];
static const char *names[3][MAX_ITEMS];
static int entry_of[MAX_ITEMS];                 // depth 2: item -> catalog entry
static menu_t menus[3] = {{S_MAPS_CONTINENT}, {S_MAPS_COUNTRY}, {S_MAPS_AREA}};
static char sizes[MAX_ITEMS][32];
static int depth_now;
static kb_arg_t kb;

static void on_search(const char *text, void *user)
{
    int d = (int)(intptr_t)user;
    if (text) strlcpy(filter[d], text, sizeof(filter[d]));
}

static void s_search(void)
{
    kb = (kb_arg_t){.title = T(S_MAPS_SEARCH), .initial = filter[depth_now], .maxlen = 30, .done = on_search,
                    .user = (void *)(intptr_t)depth_now};
    keyboard_open(&kb);
}

static void v_search(char *b, int n) { snprintf(b, n, "%s", filter[depth_now][0] ? filter[depth_now] : T(S_MAPS_ALL)); }
static void area_state(const map_entry_t *e, char *b, int n);
static void v_size(char *b, int n)
{
    menu_t *m = &menus[depth_now];
    if (m->sel >= 2 && m->sel < m->count) area_state(&entries[entry_of[m->sel]], sizes[m->sel], sizeof(sizes[m->sel]));
    snprintf(b, n, "%s", m->sel >= 2 && m->sel < m->count ? sizes[m->sel] : "");
}
static void s_pick(void)
{
    menu_t *m = &menus[depth_now];
    if (depth_now < 2 && m->sel >= 2) chosen[depth_now] = names[depth_now][m->sel];
}

// an area of the catalog: being downloaded, installed, incomplete or its size
static void area_state(const map_entry_t *e, char *b, int n)
{
    char p[150];
    snprintf(p, sizeof(p), MAPS_DIR "/%s", e->file);
    struct stat st;
    if (!strcmp(packs_fetch_path(), p)) { snprintf(b, n, T(S_MAPS_DOWNLOADING), packs_progress()); return; }
    if (stat(p, &st) == 0) { snprintf(b, n, "%s", T(S_MAPS_INSTALLED)); return; }
    strlcat(p, ".part", sizeof(p));
    if (stat(p, &st) == 0 && e->bytes) {
        snprintf(b, n, T(S_MAPS_PARTIAL_PCT), (int)((uint64_t)st.st_size * 100 / e->bytes));
        return;
    }
    fmt_bytes(e->bytes, b, n);
}

static bool seen_before(const char **list, int n, const char *s)
{
    for (int i = 0; i < n; i++) if (!strcmp(list[i], s)) return true;
    return false;
}

static void build(int d)
{
    menu_t *m = &menus[d];
    menu_item_t *it = items[d];
    int n = 0;
    it[n++] = (menu_item_t){.icon = IC_KEYBOARD, .str = S_MAPS_SEARCH, .value = v_search, .select = s_search};
    it[n++] = (menu_item_t){.icon = IC_SD, .str = S_MAPS_FREE, .value = free_space};
    if (cat_loading || !n_entries) {
        it[n++] = (menu_item_t){.icon = IC_DOWNLOAD, .str = cat_loading ? S_MAPS_LOADING : S_MAPS_NO_CATALOG};
        m->items = it;
        m->count = n;
        return;
    }
    for (int i = 0; i < n_entries && n < MAX_ITEMS; i++) {
        map_entry_t *e = &entries[i];
        if (d >= 1 && strcmp(e->continent, chosen[0])) continue;
        if (d >= 2 && strcmp(e->country, chosen[1])) continue;
        const char *name = d == 0 ? e->continent : d == 1 ? e->country : e->area;
        if (!text_match(name, filter[d]) || (d < 2 && seen_before(names[d] + 2, n - 2, name))) continue;
        names[d][n] = name;
        sizes[n][0] = 0;
        if (d == 2) { area_state(e, sizes[n], sizeof(sizes[n])); entry_of[n] = i; }
        it[n] = (menu_item_t){.icon = d == 2 ? IC_PIN : IC_GLOBE, .str = -1, .text = name, .value = d == 2 ? v_size : NULL,
                              .select = s_pick, .open = d < 2 ? &scr_maps_browse : &scr_maps_get,
                              .arg = d < 2 ? (void *)(intptr_t)(d + 1) : (void *)&entries[i]};
        n++;
    }
    m->items = it;
    m->count = n;
    if (m->sel >= n) m->sel = 0;
}

static void b_enter(lv_obj_t *root, void *arg)
{
    depth_now = (int)(intptr_t)arg;
    if (depth_now == 0 && !n_entries && !cat_loading && packs_job() != PACKJ_RUNNING) {
        // the catalog: fresh from the release each time the list opens, the copy on the card
        // while it comes (or without internet)
        load_catalog();
        cat_loading = true;
        packs_fetch(MAPS_URL "catalog.txt", CATALOG, NULL);
    }
    build(depth_now);
    scr_menu.enter(root, &menus[depth_now]);
}

static void b_tick(void)
{
    if (cat_loading && packs_job() != PACKJ_RUNNING) {
        cat_loading = false;
        load_catalog();
        ui_rebuild();
        return;
    }
    scr_menu.tick();
}

static void b_leave(void) { scr_menu.leave(); }
static bool b_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }

const screen_t scr_maps_browse = {"maps-browse", b_enter, b_leave, b_event, b_tick, 0};

/* ---------------- one area: size, free space, download ---------------- */

static map_entry_t *area;
static lv_obj_t *g_title, *g_info, *g_state;
static void path_of(const map_entry_t *e, char *b, int n) { snprintf(b, n, MAPS_DIR "/%s", e->file); }

static void g_update(void)
{
    char b[160], sz[16], fr[16];
    fmt_bytes(area->bytes, sz, sizeof(sz));
    free_space(fr, sizeof(fr));
    snprintf(b, sizeof(b), T(S_MAPS_SIZE_FREE), sz, fr);
    ui_set_text(g_info, b);
    char p[140];
    path_of(area, p, sizeof(p));
    struct stat st;
    bool have = stat(p, &st) == 0;
    uint64_t t = 0, f = 0;
    sd_space(&t, &f);
    char part[150];
    snprintf(part, sizeof(part), "%s.part", p);
    if (!strcmp(packs_fetch_path(), p)) {
        int n = snprintf(b, sizeof(b), T(S_MAPS_DOWNLOADING), packs_progress());
        if (packs_speed_kbs() && n > 0 && n < (int)sizeof(b))
            snprintf(b + n, sizeof(b) - n, "\n%d KB/s", packs_speed_kbs());
    }
    else if (have) snprintf(b, sizeof(b), "%s", T(S_MAPS_INSTALLED));
    else if (stat(part, &st) == 0) snprintf(b, sizeof(b), "%s", T(S_MAPS_TAP_RESUME));
    else if (f < area->bytes + 20000000ULL) snprintf(b, sizeof(b), "%s", T(S_MAPS_NO_SPACE));
    else snprintf(b, sizeof(b), "%s", T(S_MAPS_TAP_DOWNLOAD));
    ui_set_text(g_state, b);
}

static void g_enter(lv_obj_t *root, void *arg)
{
    area = arg;
    char b[96];
    snprintf(b, sizeof(b), "%s \xC2\xB7 %s", area->country, area->area);
    g_title = ui_label(root, &font_m, C_TEXT, b);
    ui_one_line(g_title, 360);
    lv_obj_set_style_text_align(g_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_title, LV_ALIGN_CENTER, 0, -70);
    g_info = ui_label(root, &font_s, C_DIM, "");
    lv_obj_align(g_info, LV_ALIGN_CENTER, 0, -18);
    g_state = ui_label(root, &font_s, ui_accent(), "");
    lv_obj_set_width(g_state, 340);
    lv_label_set_long_mode(g_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(g_state, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_state, LV_ALIGN_CENTER, 0, 50);
    lv_obj_t *credit = ui_label(root, &font_xs, C_FAINT, "\xC2\xA9 OpenStreetMap contributors, ODbL");
    lv_obj_align(credit, LV_ALIGN_CENTER, 0, 150);
    g_update();
}

// the download goes on in the background (packs.c writes the name file and shows a toast)
static void g_tick(void) { g_update(); }

static bool g_event(ev_t e, int x, int y)
{
    if (e != EV_TAP) return false;
    char p[140];
    path_of(area, p, sizeof(p));
    struct stat st;
    uint64_t t = 0, f = 0;
    sd_space(&t, &f);
    if (packs_job() == PACKJ_RUNNING || stat(p, &st) == 0 || f < area->bytes + 20000000ULL) return true;
    char url[200];
    snprintf(url, sizeof(url), MAPS_URL "%s", area->file);
    char label[64];
    snprintf(label, sizeof(label), "%s \xC2\xB7 %s", area->country, area->area);
    packs_fetch(url, p, label);
    g_update();
    return true;
}

const screen_t scr_maps_get = {"maps-get", g_enter, NULL, g_event, g_tick, 0};

/* ---------------- Settings › Maps: download, free space, installed maps ---------------- */

#define MAX_INST 16
static menu_item_t top[4 + MAX_INST];
static int inst_base;      // the index of the first installed map
static bool shown_dl;      // a download was listed: rescan when it ends
static char inst_name[MAX_INST][48], inst_file[MAX_INST][64], inst_size[MAX_INST][40];
static bool inst_part[MAX_INST];   // an incomplete download (<file>.part)
static menu_t top_menu = {S_SET_MAPS, top, 0, 0};

static void v_inst(char *b, int n)
{
    int k = top_menu.sel - inst_base;
    snprintf(b, n, "%s", k >= 0 && k < MAX_INST ? inst_size[k] : "");
}

static void s_delete(void)
{
    int k = top_menu.sel - inst_base;
    if (k < 0 || k >= MAX_INST) return;
    char p[160];
    snprintf(p, sizeof(p), MAPS_DIR "/%s%s", inst_file[k], inst_part[k] ? ".part" : "");
    remove(p);
    snprintf(p, sizeof(p), MAPS_DIR "/%s.txt", inst_file[k]);
    remove(p);
    ui_toast(T(S_DELETED));
    ui_rebuild();
}

static void v_dl(char *b, int n)
{
    int s = packs_speed_kbs();
    if (s) snprintf(b, n, "%d%% \xC2\xB7 %d KB/s", packs_progress(), s);
    else snprintf(b, n, "%d%%", packs_progress());
}

static bool is_map_download(void)
{
    const char *p = packs_fetch_path();
    size_t l = strlen(p);
    return l > 4 && !strcasecmp(p + l - 4, ".amv");
}

static void scan(void)
{
    int n = 0;
    shown_dl = is_map_download();
    if (shown_dl)
        top[n++] = (menu_item_t){.icon = IC_DOWNLOAD, .str = -1, .text = packs_fetch_label(), .value = v_dl};
    top[n++] = (menu_item_t){.icon = IC_DOWNLOAD, .str = S_MAPS_DOWNLOAD, .open = &scr_maps_browse, .arg = (void *)0};
    top[n++] = (menu_item_t){.icon = IC_SD, .str = S_MAPS_FREE, .value = free_space};
    inst_base = n;
    DIR *d = opendir(MAPS_DIR);
    struct dirent *e;
    int k = 0;
    while (d && (e = readdir(d)) && k < MAX_INST) {
        size_t l = strlen(e->d_name);
        bool part = l > 9 && !strcasecmp(e->d_name + l - 9, ".amv.part");
        if (!part && (l < 5 || strcasecmp(e->d_name + l - 4, ".amv"))) continue;
        char p[160];
        snprintf(p, sizeof(p), MAPS_DIR "/%s", e->d_name);
        if (part) {   // the one downloading now is already on top
            char run[160];
            snprintf(run, sizeof(run), "%s.part", packs_fetch_path());
            if (!strcmp(p, run)) continue;
        }
        strlcpy(inst_file[k], e->d_name, sizeof(inst_file[k]));
        if (part) inst_file[k][l - 5] = 0;   // the map file name, without .part
        inst_part[k] = part;
        struct stat st;
        char sz[16];
        fmt_bytes(stat(p, &st) == 0 ? (uint64_t)st.st_size : 0, sz, sizeof(sz));
        if (part) snprintf(inst_size[k], sizeof(inst_size[k]), T(S_MAPS_PARTIAL), sz);
        else strlcpy(inst_size[k], sz, sizeof(inst_size[k]));
        strlcpy(inst_name[k], inst_file[k], sizeof(inst_name[k]));
        snprintf(p, sizeof(p), MAPS_DIR "/%s.txt", inst_file[k]);
        FILE *f = fopen(p, "r");
        if (f) {
            size_t r = fread(inst_name[k], 1, sizeof(inst_name[k]) - 1, f);
            inst_name[k][r] = 0;
            fclose(f);
        }
        top[n++] = (menu_item_t){.icon = IC_TRASH, .str = -1, .text = inst_name[k], .value = v_inst, .select = s_delete, .confirm = true};
        k++;
    }
    if (d) closedir(d);
    top_menu.count = n;
    if (top_menu.sel >= n) top_menu.sel = 0;
}

static void m_enter(lv_obj_t *root, void *arg) { scan(); scr_menu.enter(root, &top_menu); }
static void m_leave(void) { scr_menu.leave(); }
static bool m_event(ev_t e, int x, int y) { return scr_menu.event(e, x, y); }
static void m_tick(void)
{
    if (shown_dl != is_map_download()) { ui_rebuild(); return; }   // started or finished
    scr_menu.tick();
}

const screen_t scr_maps = {"maps", m_enter, m_leave, m_event, m_tick, 0};
