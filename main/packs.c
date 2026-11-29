// packs.c - see packs.h
#include "packs.h"
#include "core.h"
#include "i18n.h"
#include "ota.h"
#include "power.h"
#include "wifi_mgr.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include "esp_timer.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "ui.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "packs";

static volatile pack_job_t job = PACKJ_IDLE;
static volatile int progress;
static volatile int speed_kbs;   // of the running download

// what a download was doing, kept over a crash (not over a power off): see packs_crumb()
#define CRUMB_MAGIC 0x414D4443u
typedef struct { uint32_t magic; int progress, heap_min_kb; } crumb_t;
static RTC_NOINIT_ATTR crumb_t crumb;

bool packs_crumb(int *progress_pct, int *heap_min_kb)
{
    static int8_t had = -1;   // read once: the first download of this boot overwrites it
    static int p, h;
    if (had < 0) {
        had = crumb.magic == CRUMB_MAGIC;
        p = crumb.progress;
        h = crumb.heap_min_kb;
    }
    *progress_pct = p;
    *heap_min_kb = h;
    return had > 0;
}

static void crumb_set(bool on)
{
    int p, h;
    packs_crumb(&p, &h);   // keep the one of the last boot
    crumb.magic = on ? CRUMB_MAGIC : 0;
    crumb.progress = progress;
    crumb.heap_min_kb = (int)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
}
static char err[80];
static char job_name[24], job_ver[16];

pack_job_t packs_job(void) { return job; }
int packs_progress(void) { return progress; }
int packs_speed_kbs(void) { return job == PACKJ_RUNNING ? speed_kbs : 0; }
const char *packs_error(void) { return err; }

void packs_path(const char *name, const char *file, char *out, int n)
{
    snprintf(out, n, PACKS_DIR "/%s/%s", name, file);
}

bool packs_ready(const char *name, const char *version)
{
    char p[96], v[16] = {0};
    packs_path(name, ".version", p, sizeof(p));
    FILE *f = fopen(p, "r");
    if (!f) return false;
    size_t n = fread(v, 1, sizeof(v) - 1, f);
    fclose(f);
    v[n] = 0;
    char *nl = strpbrk(v, "\r\n");
    if (nl) *nl = 0;
    return !strcmp(v, version);
}

/* ---------------- unpacking ---------------- */

typedef struct { char base[64]; FILE *f; } unpack_t;

// mkdir -p for the folders of a file path
static void make_dirs(char *path)
{
    for (char *p = path + strlen(SD_MOUNT) + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        mkdir(path, 0775);
        *p = '/';
    }
}

static bool u_open(void *c, const char *name, uint32_t size)
{
    unpack_t *u = c;
    char p[160];
    snprintf(p, sizeof(p), "%s/%s", u->base, name);
    make_dirs(p);
    u->f = fopen(p, "wb");
    if (!u->f) ESP_LOGW(TAG, "cannot write %s (%d)", p, errno);
    return u->f != NULL;
}

static bool u_write(void *c, const uint8_t *d, size_t n)
{
    unpack_t *u = c;
    return fwrite(d, 1, n, u->f) == n;
}

static bool u_close(void *c)
{
    unpack_t *u = c;
    bool ok = fclose(u->f) == 0;
    u->f = NULL;
    return ok;
}

static const pack_cb_t UNPACK = {u_open, u_write, u_close};

static void fail(const char *m)
{
    strlcpy(err, m, sizeof(err));
    ESP_LOGW(TAG, "%s: %s", job_name, m);
    job = PACKJ_FAILED;
}

// GitHub answers with redirects to its storage: follow them by hand to read the body ourselves
// from: resume at this byte (Range); *status: 200 (whole file) or 206 (the rest)
static esp_http_client_handle_t open_url_from(const char *url, int64_t *len, int64_t from, int *status)
{
    esp_http_client_config_t c = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        .buffer_size = 16384,       // bigger reads: faster downloads
        .buffer_size_tx = 4096,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return NULL;
    char range[40];
    if (from > 0) {
        snprintf(range, sizeof(range), "bytes=%lld-", (long long)from);
        esp_http_client_set_header(h, "Range", range);
    }
    for (int hop = 0; hop < 6; hop++) {
        if (esp_http_client_open(h, 0) != ESP_OK) break;
        *len = esp_http_client_fetch_headers(h);
        int st = esp_http_client_get_status_code(h);
        if (status) *status = st;
        if (st == 200 || (st == 206 && from > 0)) return h;
        if (st >= 301 && st <= 308) {
            esp_http_client_flush_response(h, NULL);
            esp_http_client_set_redirection(h);
            esp_http_client_close(h);
            continue;
        }
        ESP_LOGW(TAG, "HTTP %d", st);
        break;
    }
    esp_http_client_cleanup(h);
    return NULL;
}

static esp_http_client_handle_t open_url(const char *url, int64_t *len) { return open_url_from(url, len, 0, NULL); }

static void install(void)
{
    if (!sd_ok()) { fail(T(S_NO_SD)); return; }
    if (wifi_mgr_state() != WIFI_CONNECTED) { fail(T(S_ERR_NO_INTERNET)); return; }
    char url[160];
    snprintf(url, sizeof(url), "https://github.com/" OTA_REPO "/releases/latest/download/%s.amp", job_name);
    int64_t total = 0;
    esp_http_client_handle_t h = NULL;
    for (int attempt = 0; attempt < 3 && !h; attempt++) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(2000));
        h = open_url(url, &total);
    }
    if (!h) { fail(T(S_ERR_DOWNLOAD)); return; }
    unpack_t u = {0};
    mkdir(PACKS_DIR, 0775);
    snprintf(u.base, sizeof(u.base), PACKS_DIR "/%s", job_name);
    mkdir(u.base, 0775);
    char vp[96];
    packs_path(job_name, ".version", vp, sizeof(vp));
    remove(vp);   // not ready until the whole pack is in
    pack_reader_t r;
    pack_reader_init(&r);
    uint8_t *buf = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM);
    bool ok = buf != NULL;
    int64_t got = 0;
    while (ok && !r.done) {
        int n = esp_http_client_read(h, (char *)buf, 8192);
        if (n <= 0) { ok = false; break; }
        got += n;
        if (total > 0) progress = (int)(got * 100 / total);
        ok = pack_feed(&r, buf, n, &UNPACK, &u);
    }
    if (u.f) fclose(u.f);
    heap_caps_free(buf);
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    if (!ok || !r.done) { fail(T(S_ERR_DOWNLOAD)); return; }
    FILE *f = fopen(vp, "w");
    if (!f || fputs(job_ver, f) < 0) { if (f) fclose(f); fail(T(S_ERR_DOWNLOAD)); return; }
    fclose(f);
    ESP_LOGI(TAG, "%s %s: %u files", job_name, job_ver, (unsigned)r.files);
    progress = 100;
    job = PACKJ_DONE;
}

#define FETCH_BUF 16384

static char fetch_url[200], fetch_path[128], fetch_label[64];
static bool fetching;

const char *packs_fetch_path(void) { return job == PACKJ_RUNNING && fetching ? fetch_path : ""; }
const char *packs_fetch_label(void) { return fetch_label; }

// one try: from where the .part file got to; false on a network error (the .part stays)
static bool fetch_once(const char *part, int64_t *got, int64_t *total)
{
    struct stat st;
    int64_t have = stat(part, &st) == 0 ? st.st_size : 0, len = 0;
    int status = 0;
    esp_http_client_handle_t h = open_url_from(fetch_url, &len, have, &status);
    if (!h) return false;
    if (status == 200) have = 0;   // the server sends it all again: start over
    if (len > 0) *total = have + len;
    int fd = open(part, have ? O_WRONLY | O_APPEND : O_WRONLY | O_CREAT | O_TRUNC, 0664);
    // internal DMA memory: the SD card takes it in one go (from PSRAM FATFS copies it one
    // 512-byte sector at a time, several times slower); only with plenty left for Wi-Fi and TLS
    size_t bs = FETCH_BUF;
    uint8_t *buf = heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) > 4 * FETCH_BUF
                   ? heap_caps_malloc(bs, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) : NULL;
    if (!buf) { bs = 32768; buf = heap_caps_malloc(bs, MALLOC_CAP_SPIRAM); }
    bool ok = fd >= 0 && buf;
    *got = have;
    int64_t t0 = esp_timer_get_time(), b0 = have, synced = have;
    while (ok) {
        // fill the whole buffer: whole clusters to the card
        size_t fill = 0;
        while (fill < bs) {
            int n = esp_http_client_read(h, (char *)buf + fill, bs - fill);
            if (n < 0) { ok = false; break; }
            if (n == 0) break;
            fill += n;
        }
        if (fill && write(fd, buf, fill) != (ssize_t)fill) ok = false;
        *got += fill;
        // the file size reaches the card only on a sync: without it a crash or a power off
        // would leave an empty .part and the download would start over
        if (*got - synced >= 1024 * 1024) { fsync(fd); synced = *got; }
        if (*total > 0) progress = (int)(*got * 100 / *total);
        int64_t now = esp_timer_get_time();
        if (now - t0 > 2000000) {   // the speed over the last couple of seconds
            speed_kbs = (int)((*got - b0) * 1000000 / (now - t0) / 1024);
            ESP_LOGI(TAG, "%d%% %d KB/s, RAM %u KB (min %u)", progress, speed_kbs,
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
            crumb_set(true);
            t0 = now;
            b0 = *got;
        }
        if (fill < bs) break;   // the end (or an error)
    }
    if (fd >= 0 && close(fd)) ok = false;
    heap_caps_free(buf);
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return ok && (*total <= 0 || *got == *total);
}

static void fetch(void)
{
    if (!sd_ok()) { fail(T(S_NO_SD)); return; }
    if (wifi_mgr_state() != WIFI_CONNECTED) { fail(T(S_ERR_NO_INTERNET)); return; }
    char part[140], dir[128];
    snprintf(part, sizeof(part), "%s.part", fetch_path);
    strlcpy(dir, fetch_path, sizeof(dir));
    make_dirs(dir);
    if (fetch_label[0]) {   // the name, also for an incomplete download (Settings › Maps)
        char p[160];
        snprintf(p, sizeof(p), "%s.txt", fetch_path);
        FILE *f = fopen(p, "w");
        if (f) { fputs(fetch_label, f); fclose(f); }
    }
    crumb_set(true);
    // full speed while downloading: no Wi-Fi power saving (it halves the throughput)
    esp_wifi_set_ps(WIFI_PS_NONE);
    int64_t got = 0, total = 0;
    bool ok = false;
    for (int attempt = 0; attempt < 8 && !ok; attempt++) {   // a dropped connection resumes
        if (attempt) {
            ESP_LOGW(TAG, "download interrupted at %lld: resuming", (long long)got);
            vTaskDelay(pdMS_TO_TICKS(3000));
            if (wifi_mgr_state() != WIFI_CONNECTED) vTaskDelay(pdMS_TO_TICKS(7000));
        }
        speed_kbs = 0;
        ok = fetch_once(part, &got, &total);
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    crumb_set(false);
    if (!ok) { fail(T(S_ERR_DOWNLOAD)); return; }   // the .part stays: the next try goes on from there
    remove(fetch_path);
    if (rename(part, fetch_path)) { remove(part); fail(T(S_ERR_DOWNLOAD)); return; }
    if (fetch_label[0]) {
        char t[96];
        snprintf(t, sizeof(t), T(S_MAPS_DONE_TOAST), fetch_label);
        ui_toast_async(t);
    }
    progress = 100;
    job = PACKJ_DONE;
}

static void task(void *arg)
{
    power_hold(true);
    power_boost_begin();
    if (fetching) fetch(); else install();
    power_boost_end();
    power_hold(false);
    vTaskDelete(NULL);
}

void packs_fetch(const char *url, const char *path, const char *label)
{
    if (job == PACKJ_RUNNING) return;
    strlcpy(fetch_url, url, sizeof(fetch_url));
    strlcpy(fetch_path, path, sizeof(fetch_path));
    strlcpy(fetch_label, label ? label : "", sizeof(fetch_label));
    strlcpy(job_name, "fetch", sizeof(job_name));
    fetching = true;
    progress = 0;
    err[0] = 0;
    job = PACKJ_RUNNING;
    // TLS handshakes (one per retry) run on this stack
    if (xTaskCreatePinnedToCore(task, "packs", 12288, NULL, 3, NULL, 0) != pdPASS) fail(T(S_ERR_MEMORY));
}

void packs_install(const char *name, const char *version)
{
    if (job == PACKJ_RUNNING) return;
    fetching = false;
    strlcpy(job_name, name, sizeof(job_name));
    strlcpy(job_ver, version, sizeof(job_ver));
    progress = 0;
    err[0] = 0;
    job = PACKJ_RUNNING;
    if (xTaskCreatePinnedToCore(task, "packs", 8192, NULL, 3, NULL, 0) != pdPASS) fail(T(S_ERR_MEMORY));
}
