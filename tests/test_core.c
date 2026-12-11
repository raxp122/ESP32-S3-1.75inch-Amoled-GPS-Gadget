// Native tests of main/core.c:  cd tests && make
#include <math.h>
#include "core.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void test_kind(void)
{
    CHECK(media_kind("a.jpg") == MEDIA_IMAGE);
    CHECK(media_kind("A.JPEG") == MEDIA_IMAGE);
    CHECK(media_kind("clip.amj") == MEDIA_ANIM);
    CHECK(media_kind("clip.AMJ") == MEDIA_ANIM);
    CHECK(media_kind("x.png") == MEDIA_NONE);
    CHECK(media_kind("noext") == MEDIA_NONE);
    CHECK(media_kind(".jpg") == MEDIA_NONE);
    CHECK(media_kind("a.jpgxx") == MEDIA_NONE);
    CHECK(media_kind(NULL) == MEDIA_NONE);
}

static void test_amj(void)
{
    uint8_t b[16 + 2 * 12] = "AMJ1";
    b[4] = 466 & 0xFF; b[5] = 466 >> 8; b[6] = 466 & 0xFF; b[7] = 466 >> 8;
    put32(b + 8, 2);
    put32(b + 16, 40); put32(b + 20, 100); put32(b + 24, 66);
    put32(b + 28, 140); put32(b + 32, 60); put32(b + 36, 0);
    amj_info_t i;
    CHECK(amj_parse_header(b, sizeof(b), 200, &i));
    CHECK(i.width == 466 && i.height == 466 && i.frames == 2);
    CHECK(!amj_parse_header(b, sizeof(b), 30, &i));       // index does not fit the file
    CHECK(!amj_parse_header(b, 10, 200, &i));             // short buffer
    amj_frame_t f;
    CHECK(amj_entry(b + 16, 0, 200, &f) && f.offset == 40 && f.size == 100 && f.delay_ms == 66);
    CHECK(amj_entry(b + 16, 1, 200, &f) && f.delay_ms == 10);   // 0 ms -> 10 ms
    CHECK(!amj_entry(b + 16, 1, 150, &f));                      // frame past the end
    b[0] = 'X';
    CHECK(!amj_parse_header(b, sizeof(b), 200, &i));
    b[0] = 'A';
    put32(b + 8, 0);
    CHECK(!amj_parse_header(b, sizeof(b), 200, &i));
}

static void test_name(void)
{
    char o[48];
    CHECK(media_safe_name("My Photo.jpg", o, sizeof(o)) && !strcmp(o, "My_Photo"));
    CHECK(media_safe_name("a.b.c.gif", o, sizeof(o)) && !strcmp(o, "a_b_c"));
    CHECK(media_safe_name("caff\xc3\xa8 & amici", o, sizeof(o)) && !strcmp(o, "caff_amici"));
    CHECK(media_safe_name("../../etc/passwd", o, sizeof(o)) && !strcmp(o, "etc_passwd"));
    CHECK(!media_safe_name("...", o, sizeof(o)) && o[0] == 0);
    CHECK(!media_safe_name("", o, sizeof(o)));
    char longn[100];
    memset(longn, 'x', 99); longn[99] = 0;
    CHECK(media_safe_name(longn, o, sizeof(o)) && strlen(o) == MEDIA_NAME_MAX);
    char tiny[4];
    CHECK(media_safe_name("abcdef", tiny, sizeof(tiny)) && !strcmp(tiny, "abc"));
}

static void test_misc(void)
{
    CHECK(version_compare("0.1.10", "0.1.9") > 0);
    CHECK(version_compare("v0.2.0", "0.1.99") > 0);
    CHECK(version_compare("0.1.5", "0.1.5-3-gabc") == 0);
    CHECK(version_compare("0.1.4", "0.1.5") < 0);
    CHECK(night_active(23, 23, 7) && night_active(3, 23, 7) && !night_active(7, 23, 7) && !night_active(12, 23, 7));
    CHECK(night_active(14, 13, 15) && !night_active(15, 13, 15));
    CHECK(!night_active(5, 5, 5));
    char v[32];
    CHECK(query_param("name=My%20cat&kind=thumb", "name", v, sizeof(v)) && !strcmp(v, "My cat"));
    CHECK(query_param("name=My%20cat&kind=thumb", "kind", v, sizeof(v)) && !strcmp(v, "thumb"));
    CHECK(!query_param("name=x", "kin", v, sizeof(v)));
    CHECK(!query_param("names=x", "name", v, sizeof(v)));
    CHECK(query_param("a=1+2&b=%2", "b", v, sizeof(v)) && !strcmp(v, "%2"));
    CHECK(query_param("a=1+2", "a", v, sizeof(v)) && !strcmp(v, "1 2"));
    uint32_t seed = 1;
    for (int i = 0; i < 200; i++) {
        int n = shuffle_next(i % 5, 5, &seed);
        CHECK(n >= 0 && n < 5 && n != i % 5);
    }
    CHECK(shuffle_next(0, 1, &seed) == 0);
}

/* ---- dice ---- */
typedef struct { const uint32_t *v; int n, i; } seq_t;   // fixed sequence of "random" words
static uint32_t seq_rng(void *c) { seq_t *s = c; return s->v[s->i++ % s->n]; }
static uint32_t lcg_rng(void *c) { uint32_t *x = c; *x = *x * 1664525u + 1013904223u; return *x; }

static void test_dice(void)
{
    // dice_one: value % sides + 1, and the biased top range is rejected
    uint32_t v1[] = {0, 19, 20, UINT32_MAX, 5};
    seq_t q = {v1, 5, 0};
    CHECK(dice_one(20, seq_rng, &q) == 1);
    CHECK(dice_one(20, seq_rng, &q) == 20);
    CHECK(dice_one(20, seq_rng, &q) == 1);
    CHECK(dice_one(20, seq_rng, &q) == 6);   // UINT32_MAX skipped, then 5 -> 6
    // fairness: 120000 d6 rolls, every face 20000 +- 3 %
    uint32_t x = 7;
    int hist[7] = {0};
    for (int i = 0; i < 120000; i++) hist[dice_one(6, lcg_rng, &x)]++;
    for (int f = 1; f <= 6; f++) CHECK(hist[f] > 19400 && hist[f] < 20600);

    dice_result_t r;
    // advantage keeps the higher, disadvantage the lower
    uint32_t v2[] = {4, 16};   // -> 5 and 17
    seq_t a = {v2, 2, 0};
    dice_spec_t s = {1, 20, 2, DICE_ADV, 0};
    dice_roll(&s, seq_rng, &a, &r);
    CHECK(r.n == 2 && r.val[0] == 5 && r.val[1] == 17 && !r.kept[0] && r.kept[1] && r.total == 19);
    a.i = 0;
    s.mode = DICE_DIS;
    dice_roll(&s, seq_rng, &a, &r);
    CHECK(r.kept[0] && !r.kept[1] && r.total == 7);
    // natural 20 / natural 1
    uint32_t v3[] = {19};
    seq_t c = {v3, 1, 0};
    s = (dice_spec_t){1, 20, -5, DICE_NORMAL, 0};
    dice_roll(&s, seq_rng, &c, &r);
    CHECK(r.crit && !r.fumble && r.total == 15);
    uint32_t v4[] = {0};
    seq_t f = {v4, 1, 0};
    dice_roll(&s, seq_rng, &f, &r);
    CHECK(r.fumble && !r.crit && r.total == -4);
    // a d6 showing 1 or 6 is no crit
    s.sides = 6;
    f.i = 0;
    dice_roll(&s, seq_rng, &f, &r);
    CHECK(!r.fumble && !r.crit && r.n1 == 0);
    // several d20: every natural 20 and natural 1 is counted (the dropped ones are not)
    uint32_t v6[] = {19, 0, 19, 9, 0};   // 20 1 20 10 1
    seq_t m = {v6, 5, 0};
    s = (dice_spec_t){5, 20, 0, DICE_NORMAL, 0};
    dice_roll(&s, seq_rng, &m, &r);
    CHECK(r.n20 == 2 && r.n1 == 2 && r.kept_n == 5 && r.crit && !r.fumble);
    uint32_t v7[] = {0, 19};             // advantage: 1 and 20, the 20 kept
    seq_t m2 = {v7, 2, 0};
    s = (dice_spec_t){1, 20, 0, DICE_ADV, 0};
    dice_roll(&s, seq_rng, &m2, &r);
    CHECK(r.n20 == 1 && r.n1 == 0 && r.kept_n == 1);
    // 4d6 drop the lowest
    uint32_t v5[] = {2, 0, 5, 3};   // 3 1 6 4 -> 13
    seq_t d = {v5, 4, 0};
    s = (dice_spec_t){4, 6, 0, DICE_NORMAL, 1};
    dice_roll(&s, seq_rng, &d, &r);
    CHECK(r.total == 13 && !r.kept[1] && r.kept[0] && r.kept[2] && r.kept[3]);
    char b[64];
    dice_breakdown(&r, b, sizeof(b));
    CHECK(!strcmp(b, "3 (1) 6 4"));
    dice_format(&s, b, sizeof(b));
    CHECK(!strcmp(b, "4d6kh3"));
    s = (dice_spec_t){2, 20, 3, 0, 0};
    dice_format(&s, b, sizeof(b));
    CHECK(!strcmp(b, "2d20+3"));
    s = (dice_spec_t){1, 100, -1, 0, 0};
    dice_format(&s, b, sizeof(b));
    CHECK(!strcmp(b, "d100-1"));
    // clamping and the biggest roll
    s = dice_clamp((dice_spec_t){0, 1, 0, 9, 3});
    CHECK(s.count == 1 && s.sides == 2 && s.mode == 0 && s.drop_lowest == 0);
    s = (dice_spec_t){50, 20, 0, DICE_ADV, 0};
    x = 3;
    dice_roll(&s, lcg_rng, &x, &r);
    CHECK(r.n == 2 * DICE_MAX);
    int kept = 0;
    for (int i = 0; i < r.n; i++) kept += r.kept[i];
    CHECK(kept == DICE_MAX && r.total >= 20 && r.total <= 400);
    dice_breakdown(&r, b, 16);   // short buffer: stays terminated
    CHECK(strlen(b) < 16);
    CHECK(dice_ability_mod(10) == 0 && dice_ability_mod(18) == 4 && dice_ability_mod(9) == -1 &&
          dice_ability_mod(8) == -1 && dice_ability_mod(3) == -4 && dice_ability_mod(20) == 5);
}

static void test_daggerheart(void)
{
    dice_result_t r;
    char b[32];
    // hope 8, fear 3 (values % 12 + 1): with Hope
    uint32_t v1[] = {7, 2};
    seq_t a = {v1, 2, 0};
    dice_spec_t s = {1, 20, 2, DICE_DH, 0};
    CHECK(dice_is_dh(&s));
    dice_roll(&s, seq_rng, &a, &r);
    CHECK(r.hope == 8 && r.fear == 3 && r.dh == DH_HOPE && !r.crit && r.total == 13 && r.n == 2);
    // fear wins
    uint32_t v2[] = {0, 10};
    seq_t b2 = {v2, 2, 0};
    dice_roll(&s, seq_rng, &b2, &r);
    CHECK(r.dh == DH_FEAR && r.total == 1 + 11 + 2);
    // doubles: critical
    uint32_t v3[] = {5, 5};
    seq_t c = {v3, 2, 0};
    dice_roll(&s, seq_rng, &c, &r);
    CHECK(r.dh == DH_CRIT && r.crit && r.hope == 6 && r.fear == 6);
    // advantage adds a d6, disadvantage takes it away
    uint32_t v4[] = {7, 2, 3};   // 8, 3, d6 = 4
    seq_t d = {v4, 3, 0};
    s.mode = DICE_DH_ADV;
    dice_roll(&s, seq_rng, &d, &r);
    CHECK(r.d6 == 4 && r.n == 3 && r.total == 8 + 3 + 4 + 2);
    d.i = 0;
    s.mode = DICE_DH_DIS;
    dice_roll(&s, seq_rng, &d, &r);
    CHECK(r.total == 8 + 3 - 4 + 2 && r.dh == DH_HOPE);
    dice_format(&s, b, sizeof(b));
    CHECK(!strcmp(b, "2d12-d6+2"));
    s.mode = DICE_DH;
    s.mod = 0;
    dice_format(&s, b, sizeof(b));
    CHECK(!strcmp(b, "2d12"));
    // a normal roll says "no Daggerheart"
    s = (dice_spec_t){1, 20, 0, DICE_NORMAL, 0};
    dice_roll(&s, seq_rng, &d, &r);
    CHECK(r.dh == DH_NONE && !dice_is_dh(&s));
    s.mode = 9;
    CHECK(dice_clamp(s).mode == DICE_NORMAL);
}

static void test_battery(void)
{
    CHECK(battery_percent_from_volts(4.20f) == 100);
    CHECK(battery_percent_from_volts(4.09f) == 94);
    CHECK(battery_percent_from_volts(3.78f) == 50);
    CHECK(battery_percent_from_volts(3.30f) == 0 && battery_percent_from_volts(3.0f) == 0);
    CHECK(battery_percent_from_volts(0) == 0);
    for (float v = 3.2f; v < 4.25f; v += 0.01f)   // never goes down while the voltage goes up
        CHECK(battery_percent_from_volts(v + 0.01f) >= battery_percent_from_volts(v));
    CHECK(battery_percent_pick(0, 4.09f, false, NULL) == 94);    // new battery, gauge not learned yet
    CHECK(battery_percent_pick(-1, 3.78f, false, NULL) == 50);   // no gauge reading
    CHECK(battery_percent_pick(85, 4.09f, false, NULL) == 85);   // gauge plausible: the gauge wins
    CHECK(battery_percent_pick(40, 4.15f, true, NULL) == 40);    // charging: high voltage is expected
    CHECK(battery_percent_pick(5, 3.50f, false, NULL) == 5);     // really low: the gauge wins
    CHECK(battery_percent_pick(70, 0, false, NULL) == 70);       // no voltage
    CHECK(battery_percent_pick(0, 4.12f, true, NULL) == 97);     // charging, gauge stuck at zero
    CHECK(battery_percent_pick(0, 3.70f, false, NULL) == 34);    // stuck at zero, half empty: the voltage
    CHECK(battery_percent_pick(3, 3.60f, false, NULL) == 15);
    CHECK(battery_percent_pick(4, 3.50f, false, NULL) == 4);     // really almost empty: the gauge
    bool e = false;
    CHECK(battery_percent_pick(85, 4.09f, false, &e) == 85 && !e);   // the gauge: not estimated
    CHECK(battery_percent_pick(0, 4.09f, false, &e) == 94 && e);     // the estimate: flagged
    CHECK(battery_percent_pick(70, 4.09f, false, &e) == 94 && e);    // 24 apart: still the estimate
    CHECK(battery_percent_pick(82, 4.09f, false, &e) == 82 && !e);   // within 15: the gauge again
    e = false;
    CHECK(battery_percent_pick(70, 4.09f, false, &e) == 70 && !e);   // 24 apart from the gauge: kept
    e = true;
    CHECK(battery_percent_pick(40, 4.15f, true, &e) == 40 && !e);    // charging: the gauge
    CHECK(battery_percent_pick(-1, 3.78f, false, &e) == 50 && e);    // no gauge: estimated
    CHECK(battery_percent_pick(70, 0, false, &e) == 70 && !e);       // no voltage
}

#define D(y, m, d) ((date_t){y, m, d})
static bool same(date_t a, date_t b) { return a.y == b.y && a.m == b.m && a.d == b.d; }

static void test_calendar(void)
{
    CHECK(date_leap(2024) && !date_leap(2026) && !date_leap(1900) && date_leap(2000));
    CHECK(date_days_in_month(2024, 2) == 29 && date_days_in_month(2026, 2) == 28);
    CHECK(date_days_in_month(2026, 11) == 30 && date_days_in_month(2026, 12) == 31);
    CHECK(date_to_days(D(1970, 1, 1)) == 0 && date_to_days(D(2000, 3, 1)) == 11017);
    for (int32_t z = date_to_days(D(1900, 1, 1)); z < date_to_days(D(2200, 1, 1)); z += 37)
        CHECK(date_to_days(date_from_days(z)) == z);
    CHECK(date_weekday(D(2026, 11, 27)) == 4);   // Friday
    CHECK(date_weekday(D(2026, 11, 1)) == 6);    // Sunday
    CHECK(date_weekday(D(1970, 1, 1)) == 3);     // Thursday
    CHECK(date_yday(D(2026, 11, 27)) == 331 && date_yday(D(2024, 12, 31)) == 366);
    CHECK(date_iso_week(D(2026, 11, 27)) == 48);
    CHECK(date_iso_week(D(2026, 1, 1)) == 1);     // Thursday: week 1
    CHECK(date_iso_week(D(2027, 1, 1)) == 53);    // Friday: last week of 2026
    CHECK(date_iso_week(D(2024, 12, 30)) == 1);   // Monday: week 1 of 2025
    CHECK(same(date_add_days(D(2026, 11, 30), 1), D(2026, 12, 1)));
    CHECK(same(date_add_days(D(2026, 12, 31), 1), D(2027, 1, 1)));
    CHECK(same(date_add_days(D(2024, 3, 1), -1), D(2024, 2, 29)));
    CHECK(same(date_add_months(D(2026, 1, 31), 1), D(2026, 2, 28)));
    CHECK(same(date_add_months(D(2026, 12, 15), 1), D(2027, 1, 15)));
    CHECK(same(date_add_months(D(2026, 1, 15), -1), D(2025, 12, 15)));
    CHECK(same(date_add_years(D(2024, 2, 29), 1), D(2025, 2, 28)));
    CHECK(same(date_add_years(D(2199, 6, 1), 5), D(2199, 12, 31)));   // clamped
    CHECK(same(date_add_days(D(1900, 1, 1), -1), D(1900, 1, 1)));
    CHECK(same(date_easter(2026), D(2026, 4, 5)) && same(date_easter(2025), D(2025, 4, 20)));
    CHECK(same(date_easter(2024), D(2024, 3, 31)) && same(date_easter(2019), D(2019, 4, 21)));
    CHECK(date_holiday_it(D(2026, 4, 6)) && date_holiday_it(D(2026, 4, 5)));   // Easter Monday
    CHECK(date_holiday_it(D(2026, 6, 2)) && date_holiday_it(D(2026, 12, 26)));
    CHECK(date_holiday_it(D(2026, 10, 4)) && !date_holiday_it(D(2025, 10, 4)));
    CHECK(!date_holiday_it(D(2026, 11, 27)) && !date_holiday_it(D(2026, 11, 29)));   // a Sunday is not "holiday"
    CHECK(same(date_next_holiday_it(D(2026, 11, 27)), D(2026, 12, 8)));
    CHECK(same(date_next_holiday_it(D(2026, 12, 26)), D(2027, 1, 1)));
    CHECK(same(date_next_holiday_it(D(2026, 3, 1)), D(2026, 4, 5)));
}

static void test_media_filter(void)
{
    const uint8_t k[] = {MEDIA_IMAGE, MEDIA_ANIM, MEDIA_IMAGE, MEDIA_ANIM, MEDIA_ANIM};
    CHECK(media_filter_count(k, 5, MEDIA_FILTER_ALL) == 5);
    CHECK(media_filter_count(k, 5, MEDIA_FILTER_IMAGES) == 2);
    CHECK(media_filter_count(k, 5, MEDIA_FILTER_ANIM) == 3);
    CHECK(media_pick_first(k, 5, 0, MEDIA_FILTER_ANIM) == 1);
    CHECK(media_pick_first(k, 5, 4, MEDIA_FILTER_IMAGES) == 0);   // wraps round
    CHECK(media_pick_first(k, 5, 2, MEDIA_FILTER_IMAGES) == 2);
    CHECK(media_pick_first(k, 0, 0, MEDIA_FILTER_ALL) == -1);
    CHECK(media_pick_next(k, 5, 0, MEDIA_FILTER_IMAGES, false, NULL) == 2);
    CHECK(media_pick_next(k, 5, 2, MEDIA_FILTER_IMAGES, false, NULL) == 0);
    CHECK(media_pick_next(k, 5, 3, MEDIA_FILTER_ANIM, false, NULL) == 4);
    CHECK(media_pick_next(k, 5, 4, MEDIA_FILTER_ANIM, false, NULL) == 1);
    CHECK(media_pick_next(k, 5, 4, MEDIA_FILTER_ALL, false, NULL) == 0);
    const uint8_t only[] = {MEDIA_IMAGE, MEDIA_IMAGE};
    CHECK(media_pick_next(only, 2, 0, MEDIA_FILTER_ANIM, false, NULL) == -1);
    CHECK(media_pick_first(only, 2, 1, MEDIA_FILTER_ANIM) == -1);
    uint32_t seed = 7;
    for (int t = 0; t < 200; t++) {
        int cur = t % 5, n = media_pick_next(k, 5, cur, MEDIA_FILTER_ANIM, true, &seed);
        CHECK(n == 1 || n == 3 || n == 4);
        if (k[cur] == MEDIA_ANIM) CHECK(n != cur);
    }
    const uint8_t one[] = {MEDIA_IMAGE, MEDIA_ANIM};
    CHECK(media_pick_next(one, 2, 1, MEDIA_FILTER_ANIM, true, &seed) == 1);   // the only one
}

/* pack reader: collects what the callbacks get */
typedef struct { char names[8][64]; uint32_t sizes[8]; uint8_t data[8][64]; uint32_t got[8]; int n, closed; bool fail_open; } pk_t;
static bool pk_open(void *c, const char *name, uint32_t size)
{
    pk_t *p = c;
    if (p->fail_open || p->n >= 8) return false;
    snprintf(p->names[p->n], 64, "%s", name);
    p->sizes[p->n] = size;
    p->got[p->n] = 0;
    p->n++;
    return true;
}
static bool pk_write(void *c, const uint8_t *d, size_t n)
{
    pk_t *p = c;
    int k = p->n - 1;
    for (size_t i = 0; i < n && p->got[k] < 64; i++) p->data[k][p->got[k]++] = d[i];
    return true;
}
static bool pk_close(void *c) { ((pk_t *)c)->closed++; return true; }
static const pack_cb_t PK = {pk_open, pk_write, pk_close};

static size_t pk_put(uint8_t *b, const char *name, const char *data)
{
    size_t o = 0, nl = strlen(name), dl = strlen(data);
    b[o++] = nl & 255; b[o++] = nl >> 8;
    memcpy(b + o, name, nl); o += nl;
    b[o++] = dl & 255; b[o++] = (dl >> 8) & 255; b[o++] = 0; b[o++] = 0;
    memcpy(b + o, data, dl); o += dl;
    return o;
}

static void test_pack(void)
{
    CHECK(pack_name_ok("cards/00.jpg") && pack_name_ok("cards.txt") && pack_name_ok("thumbs/a-b_c.jpg"));
    CHECK(!pack_name_ok("") && !pack_name_ok("/abs") && !pack_name_ok("../x") && !pack_name_ok("a/../b"));
    CHECK(!pack_name_ok(".hidden") && !pack_name_ok("a//b") && !pack_name_ok("dir/") && !pack_name_ok("A.jpg"));
    CHECK(!pack_name_ok("a b") && !pack_name_ok("a\\b"));
    uint8_t b[256];
    size_t o = 0;
    memcpy(b, "AMP1", 4); o = 4;
    o += pk_put(b + o, "cards.txt", "hello");
    o += pk_put(b + o, "cards/00.jpg", "");
    o += pk_put(b + o, "back.jpg", "0123456789");
    b[o++] = 0; b[o++] = 0;
    for (size_t step = 1; step <= o; step++) {   // any split of the stream gives the same files
        pk_t p = {0};
        pack_reader_t r;
        pack_reader_init(&r);
        bool ok = true;
        for (size_t i = 0; i < o && ok; i += step) ok = pack_feed(&r, b + i, i + step <= o ? step : o - i, &PK, &p);
        CHECK(ok && r.done && r.files == 3 && p.n == 3 && p.closed == 3);
        CHECK(!strcmp(p.names[0], "cards.txt") && p.got[0] == 5 && !memcmp(p.data[0], "hello", 5));
        CHECK(!strcmp(p.names[1], "cards/00.jpg") && p.sizes[1] == 0);
        CHECK(p.got[2] == 10 && !memcmp(p.data[2], "0123456789", 10));
    }
    {   // not a pack
        pk_t p = {0}; pack_reader_t r; pack_reader_init(&r);
        CHECK(!pack_feed(&r, (const uint8_t *)"PK\3\4xxxx", 8, &PK, &p));
    }
    {   // a bad name stops it before any file is opened
        uint8_t c[64]; size_t k = 4; memcpy(c, "AMP1", 4);
        k += pk_put(c + k, "../evil", "x");
        pk_t p = {0}; pack_reader_t r; pack_reader_init(&r);
        CHECK(!pack_feed(&r, c, k, &PK, &p) && p.n == 0);
    }
    {   // a callback failure stops it
        pk_t p = {0}; p.fail_open = true; pack_reader_t r; pack_reader_init(&r);
        CHECK(!pack_feed(&r, b, o, &PK, &p));
    }
    {   // truncated: no error, but not done
        pk_t p = {0}; pack_reader_t r; pack_reader_init(&r);
        CHECK(pack_feed(&r, b, o - 5, &PK, &p) && !r.done);
    }
}

/* ---- GPS ---- */
static void nmea_put(char *out, const char *body)   // appends "$body*HH\r\n"
{
    unsigned char sum = 0;
    for (const char *c = body; *c; c++) sum ^= (unsigned char)*c;
    sprintf(out + strlen(out), "$%s*%02X\r\n", body, sum);
}
#define NEAR(a, b, e) (fabs((double)(a) - (double)(b)) < (e))

static void test_gps(void)
{
    CHECK(nmea_checksum_ok("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47"));
    CHECK(!nmea_checksum_ok("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*48"));
    CHECK(NEAR(nmea_coord("4807.038", "N"), 48.1173, 1e-4));
    char cmd[40];
    nmea_build("PAIR002", cmd, sizeof(cmd));
    CHECK(!strcmp(cmd, "$PAIR002*38\r\n"));
    nmea_build("PAIR003", cmd, sizeof(cmd));
    CHECK(!strcmp(cmd, "$PAIR003*39\r\n"));
    cmd[strlen(cmd) - 2] = 0;
    CHECK(nmea_checksum_ok(cmd));
    CHECK(NEAR(nmea_coord("01131.000", "W"), -11.516667, 1e-5));
    char s[1024];
    nmea_t p;
    // no fix yet: satellites in view, time known
    s[0] = 0;
    nmea_put(s, "GNGGA,101530.000,,,,,0,00,99.0,,M,,M,,");
    nmea_put(s, "GPGSV,2,1,07,01,40,083,,02,17,308,,03,13,172,,04,09,034,");
    nmea_put(s, "GPGSV,2,2,07,05,40,083,,06,17,308,,07,13,172,");
    nmea_put(s, "GNRMC,101530.000,V,,,,,,,231126,,,N");
    nmea_init(&p);
    nmea_feed(&p, s, strlen(s));
    CHECK(!p.info.fix && p.info.sats_view == 7 && p.info.sentences == 4 && p.info.snr_max == 0 &&
          p.info.sats_heard == 0);
    // two constellations with signals: counts add up, the strongest signal is kept
    s[0] = 0;
    nmea_put(s, "GPGSV,1,1,03,01,40,083,32,02,17,308,,03,13,172,41,1");
    nmea_put(s, "GLGSV,1,1,02,65,40,083,28,66,17,308,19,1");
    nmea_put(s, "GNRMC,101530.000,V,,,,,,,231126,,,N");
    nmea_feed(&p, s, strlen(s));
    CHECK(p.info.sats_view == 5 && p.info.snr_max == 41 && p.info.sats_heard == 4);
    s[0] = 0;
    nmea_put(s, "GBGSV,1,1,00,1");
    nmea_put(s, "GNRMC,101530.000,V,,,,,,,231126,,,N");
    nmea_feed(&p, s, strlen(s));
    CHECK(p.info.sats_view == 0 && p.info.snr_max == 0 && p.info.sats_heard == 0);
    CHECK(p.info.time_ok && p.info.hh == 10 && p.info.mm == 15 && p.info.ss == 30);
    CHECK(p.info.date_ok && p.info.day == 23 && p.info.mon == 11 && p.info.year == 2026);
    CHECK(!p.info.course_ok);
    // a fix, walking north-east, fed in odd chunks with noise between sentences
    strcpy(s, "garbage");
    nmea_put(s, "GNGGA,101531.000,4527.9420,N,00911.4100,E,1,09,0.8,122.5,M,47.0,M,,");
    strcat(s, "\r\n");
    nmea_put(s, "GNRMC,101531.000,A,4527.9420,N,00911.4100,E,2.70,45.5,231126,,,A");
    nmea_init(&p);
    for (size_t i = 0; i < strlen(s); i += 5) nmea_feed(&p, s + i, strlen(s) - i < 5 ? strlen(s) - i : 5);
    CHECK(p.info.fix && NEAR(p.info.lat, 45.4657, 1e-3) && NEAR(p.info.lon, 9.1902, 1e-3));
    CHECK(NEAR(p.info.alt_m, 122.5, 1e-3) && p.info.sats_used == 9 && NEAR(p.info.hdop, 0.8, 1e-3));
    CHECK(p.info.course_ok && NEAR(p.info.course, 45.5, 1e-3) && NEAR(p.info.speed_kmh, 5.0, 0.01));
    // southern / western hemisphere, a corrupted sentence is counted and ignored
    s[0] = 0;
    nmea_put(s, "GNRMC,120000.000,A,3352.0000,S,15112.0000,E,0,0,010126,,,A");
    s[20] = 'X';
    nmea_put(s, "GPRMC,120000.000,A,3352.0000,S,07000.0000,W,0,0,010126,,,A");
    nmea_init(&p);
    nmea_feed(&p, s, strlen(s));
    CHECK(p.info.bad == 1 && NEAR(p.info.lat, -33.8667, 1e-3) && NEAR(p.info.lon, -70.0, 1e-3));

    CHECK(NEAR(wrap360(-10), 350, 1e-4) && NEAR(wrap360(725), 5, 1e-4) && NEAR(wrap180(350), -10, 1e-4));
    // the vertical from gravity, whatever the pendant's orientation
    float up_z[3] = {0, 0, 1}, gz[3] = {0, 0, 10};
    CHECK(NEAR(heading_rate(gz, up_z), -10, 1e-4));
    float up_y[3] = {0, 1, 0}, gy[3] = {0, 10, 0};   // hanging: the screen upright
    CHECK(NEAR(heading_rate(gy, up_y), -10, 1e-4));
    float jolt[3] = {0, 0, 2.5f};
    CHECK(heading_rate(gz, jolt) == 0);

    heading_t h;
    heading_init(&h);
    heading_gyro(&h, 30, 1);   // no direction yet: nothing to turn
    CHECK(!h.known);
    heading_course(&h, 90, 1.0f);   // too slow: ignored
    CHECK(!h.known);
    heading_course(&h, 90, 5);
    CHECK(h.known && NEAR(h.yaw, 90, 1e-3));
    heading_gyro(&h, 10, 2);   // turns right 20 degrees between two GPS readings
    CHECK(NEAR(h.yaw, 110, 1e-3));
    // a constant drift: walking straight north-east, the gyroscope says it turns 2 deg/s
    heading_init(&h);
    heading_course(&h, 45, 5);
    for (int t = 0; t < 600; t++) {
        for (int k = 0; k < 25; k++) heading_gyro(&h, 2.0f, 0.04f);
        heading_course(&h, 45, 5);
    }
    CHECK(NEAR(h.bias, 2.0, 0.1));
    for (int k = 0; k < 250; k++) heading_gyro(&h, 2.0f, 0.04f);   // 10 s without GPS
    CHECK(fabsf(wrap180(h.yaw - 45)) < 3);
    // a gyroscope mounted the other way round: found out after a few turns
    heading_init(&h);
    float course = 0;
    heading_course(&h, course, 5);
    for (int turn = 0; turn < 6; turn++) {
        for (int k = 0; k < 25; k++) heading_gyro(&h, -30.0f, 0.04f);   // turns right 30 deg, gyro says left
        course = wrap360(course + 30);
        heading_course(&h, course, 5);
    }
    CHECK(h.sign < 0);
    for (int k = 0; k < 25; k++) heading_gyro(&h, -30.0f, 0.04f);
    CHECK(fabsf(wrap180(h.yaw - wrap360(course + 30))) < 8);
    // standing still: the drift is learned from the gyroscope
    heading_init(&h);
    for (int k = 0; k < 500; k++) heading_still(&h, 0.7f, 0.04f);
    CHECK(NEAR(h.bias, 0.7, 0.02));

    CHECK(NEAR(geo_distance_m(45.0, 9.0, 45.0, 9.01), 786.7, 1.0));
    CHECK(NEAR(geo_distance_m(45.0, 9.0, 46.0, 9.0), 111195, 10));
}

/* ---- trail: track points, places, going back ---- */
static void test_trail(void)
{
    // bearings: north, east, south, west
    CHECK(NEAR(geo_bearing_deg(45, 9, 45.01, 9), 0, 0.01));
    CHECK(NEAR(geo_bearing_deg(45, 9, 45, 9.01), 90, 0.1));
    CHECK(NEAR(geo_bearing_deg(45, 9, 44.99, 9), 180, 0.01));
    CHECK(NEAR(geo_bearing_deg(45, 9, 45, 8.99), 270, 0.1));

    char b[96], name[PLACE_NAME];
    geo_pt_t p = {45.4642, 9.19, 1764500000}, q;
    geo_pt_format(&p, NULL, b, sizeof(b));
    CHECK(!strcmp(b, "45.464200,9.190000,1764500000\n"));
    CHECK(geo_pt_parse(b, &q, name, sizeof(name)) && NEAR(q.lat, 45.4642, 1e-7) && q.t == 1764500000 && !name[0]);
    geo_pt_format(&p, "Auto, piano -2\n", b, sizeof(b));
    CHECK(!strcmp(b, "45.464200,9.190000,1764500000,Auto  piano -2 \n"));
    CHECK(geo_pt_parse(b, &q, name, sizeof(name)) && !strcmp(name, "Auto  piano -2 "));
    CHECK(geo_pt_parse("-33.86,151.21", &q, NULL, 0) && q.t == 0 && NEAR(q.lon, 151.21, 1e-9));
    CHECK(!geo_pt_parse("", &q, NULL, 0) && !geo_pt_parse("abc,1,2", &q, NULL, 0));
    CHECK(!geo_pt_parse("95,9,0", &q, NULL, 0) && !geo_pt_parse("45", &q, NULL, 0) && !geo_pt_parse(NULL, &q, NULL, 0));

    // a new point: 30 s later and at least 8 m away
    geo_pt_t last = {45, 9, 1000};
    CHECK(trail_should_add(NULL, 45, 9, 0, 30, 8));
    CHECK(!trail_should_add(&last, 45.001, 9, 1020, 30, 8));   // too soon
    CHECK(!trail_should_add(&last, 45.00005, 9, 1040, 30, 8)); // 5.6 m: standing still
    CHECK(trail_should_add(&last, 45.0002, 9, 1040, 30, 8));   // 22 m

    // a track north, a point every ~111 m (0.001 degrees)
    geo_pt_t t[6];
    for (int i = 0; i < 6; i++) t[i] = (geo_pt_t){45 + i * 0.001, 9, (uint32_t)i * 30};
    CHECK(geo_nearest(t, 6, 45.0031, 9) == 3 && geo_nearest(t, 0, 45, 9) == -1);
    CHECK(NEAR(track_length_m(t, 0, 5), 556, 2) && track_length_m(t, 2, 2) == 0);
    // at the end: point 5 reached, walk to 4
    CHECK(backtrack_next(t, 6, 5, 45.005, 9, 20) == 4);
    // halfway between 4 and 3: nothing in reach, keep going to 4... then 3
    CHECK(backtrack_next(t, 6, 4, 45.0045, 9, 20) == 4);
    CHECK(backtrack_next(t, 6, 4, 45.00401, 9, 20) == 3);
    // a shortcut to point 1: the target jumps to 0
    CHECK(backtrack_next(t, 6, 3, 45.001, 9.0001, 20) == 0);
    // at the start: done
    CHECK(backtrack_next(t, 6, 0, 45.0, 9, 20) == -1);

    fmt_distance(4.2, b, sizeof(b)); CHECK(!strcmp(b, "4 m"));
    fmt_distance(847, b, sizeof(b)); CHECK(!strcmp(b, "850 m"));
    fmt_distance(996, b, sizeof(b)); CHECK(!strcmp(b, "1.0 km"));
    fmt_distance(1240, b, sizeof(b)); CHECK(!strcmp(b, "1.2 km"));
    fmt_distance(12400, b, sizeof(b)); CHECK(!strcmp(b, "12 km"));
    fmt_bytes(312000000ULL, b, sizeof(b)); CHECK(!strcmp(b, "312 MB"));
    fmt_bytes(1400000000ULL, b, sizeof(b)); CHECK(!strcmp(b, "1.4 GB"));
}

/* ---- dice statistics ---- */
static uint32_t xs_rng(void *c) { uint32_t *x = c; *x ^= *x << 13; *x ^= *x >> 17; *x ^= *x << 5; return *x; }

static void test_dstat(void)
{
    static dice_stats_t st;
    memset(&st, 0, sizeof(st));
    CHECK(dstat_type(20) == 5 && dstat_type(100) == 6 && dstat_type(7) == -1);
    CHECK(dstat_count(&st, 0) == 0 && dstat_mean(&st, 20) == 0 && dstat_luck(&st) == 50);
    CHECK(dstat_fair_p(&st, 20) < 0 && dstat_fair_p(&st, 7) < 0);
    // one of each face: exactly the expected mean, average luck
    for (int v = 1; v <= 6; v++) dstat_add(&st, 6, v);
    dstat_add(&st, 6, 0);    // out of range: ignored
    dstat_add(&st, 6, 7);
    dstat_add(&st, 7, 3);    // not a counted die
    CHECK(dstat_count(&st, 6) == 6 && dstat_count(&st, 0) == 6);
    CHECK(NEAR(dstat_mean(&st, 6), 3.5, 1e-9) && NEAR(dstat_z(&st, 6), 0, 1e-9));
    // high rolls: luck up; low rolls: luck down
    for (int i = 0; i < 20; i++) dstat_add(&st, 20, 20);
    CHECK(dstat_z(&st, 20) > 3 && dstat_luck(&st) > 95);
    for (int i = 0; i < 60; i++) dstat_add(&st, 20, 1);
    CHECK(dstat_z(&st, 0) < -3 && dstat_luck(&st) < 5);
    CHECK(dstat_mean(&st, 20) == (20.0 * 20 + 60) / 80);
    // a whole roll: dropped dice count too; Daggerheart: two d12 and the d6
    memset(&st, 0, sizeof(st));
    dice_spec_t sp = {2, 20, 0, DICE_ADV, 0};
    uint32_t x = 7;
    dice_result_t r;
    dice_roll(&sp, xs_rng, &x, &r);
    dstat_add_roll(&st, &sp, &r);
    CHECK(dstat_count(&st, 20) == 4);
    sp = (dice_spec_t){1, 20, 0, DICE_DH_ADV, 0};
    dice_roll(&sp, xs_rng, &x, &r);
    dstat_add_roll(&st, &sp, &r);
    CHECK(dstat_count(&st, 12) == 2 && dstat_count(&st, 6) == 1 && dstat_count(&st, 0) == 7);
    // a fair generator passes, a die stuck low fails
    memset(&st, 0, sizeof(st));
    for (int i = 0; i < 60000; i++) dstat_add(&st, 20, dice_one(20, xs_rng, &x));
    double p = dstat_fair_p(&st, 20);
    CHECK(p > 0.001 && p <= 1);
    CHECK(fabs(dstat_z(&st, 20)) < 4 && dstat_luck(&st) > 1 && dstat_luck(&st) < 99);
    for (int i = 0; i < 3000; i++) dstat_add(&st, 20, 1 + i % 10);
    CHECK(dstat_fair_p(&st, 20) < 0.001);
    // too few rolls to tell: fewer than 5 per face
    memset(&st, 0, sizeof(st));
    for (int i = 0; i < 99; i++) dstat_add(&st, 20, 1 + i % 20);
    CHECK(dstat_fair_p(&st, 20) < 0);
    dstat_add(&st, 20, 20);
    CHECK(dstat_fair_p(&st, 20) > 0.99);
}

static void test_timers(void)
{
    tmr_t t[3];
    memset(t, 0, sizeof(t));
    pomo_cfg_t pc = {25, 5, 15, 4};
    char b[32];
    // the bezel: fine under a minute, coarse over two hours, never below 0 or past 24 h
    CHECK(tmr_dial(0, 1) == 10 && tmr_dial(50, 1) == 60 && tmr_dial(60, 1) == 90);
    CHECK(tmr_dial(300, 1) == 360 && tmr_dial(1200, 1) == 1500 && tmr_dial(7200, 1) == 8100);
    CHECK(tmr_dial(60, -1) == 50 && tmr_dial(300, -1) == 270 && tmr_dial(0, -1) == 0 && tmr_dial(10, -1) == 0);
    CHECK(tmr_dial(TMR_MAX_S, 1) == TMR_MAX_S);
    CHECK(tmr_dial(37, 1) == 40 && tmr_dial(37, -1) == 30);   // off the grid: back on it
    uint32_t s = 0;
    for (int i = 0; i < 200; i++) s = tmr_dial(s, 1);
    for (int i = 0; i < 200; i++) s = tmr_dial(s, -1);
    CHECK(s == 0);
    // formatting: seconds rounded up
    tmr_fmt(0, b, sizeof(b)); CHECK(!strcmp(b, "0:00"));
    tmr_fmt(1, b, sizeof(b)); CHECK(!strcmp(b, "0:01"));
    tmr_fmt(65000, b, sizeof(b)); CHECK(!strcmp(b, "1:05"));
    tmr_fmt(3723000, b, sizeof(b)); CHECK(!strcmp(b, "1:02:03"));
    tmr_fmt_dur(45, b, sizeof(b)); CHECK(!strcmp(b, "45 s"));
    tmr_fmt_dur(1500, b, sizeof(b)); CHECK(!strcmp(b, "25 min"));
    tmr_fmt_dur(90, b, sizeof(b)); CHECK(!strcmp(b, "1 min 30 s"));
    tmr_fmt_dur(5400, b, sizeof(b)); CHECK(!strcmp(b, "1 h 30 min"));
    tmr_fmt_dur(7200, b, sizeof(b)); CHECK(!strcmp(b, "2 h"));
    // run, pause, resume, ring
    int a = tmr_new(t, 3, 60, TMR_PLAIN, &pc, 1000);
    CHECK(a == 0 && t[0].state == TMR_RUNNING && tmr_left_ms(&t[0], 1000) == 60000);
    CHECK(tmr_progress(&t[0], 31000) == 500);
    tmr_pause(&t[0], 11000);
    CHECK(t[0].state == TMR_PAUSED && tmr_left_ms(&t[0], 99999) == 50000);
    tmr_add(&t[0], 60, 0);
    CHECK(tmr_left_ms(&t[0], 0) == 110000 && tmr_progress(&t[0], 0) == 0);
    tmr_resume(&t[0], 20000);
    CHECK(t[0].state == TMR_RUNNING && tmr_left_ms(&t[0], 20000) == 110000);
    CHECK(tmr_expire(t, 3, 129999) == 0 && tmr_expire(t, 3, 130000) == 1 && t[0].state == TMR_RINGING);
    CHECK(tmr_expire(t, 3, 140000) == 0);   // only once
    tmr_add(&t[0], 60, 140000);   // snooze
    CHECK(t[0].state == TMR_RUNNING && tmr_left_ms(&t[0], 140000) == 60000);
    // a timer with no name goes away, a saved one stays (idle, full time) and starts again
    tmr_stop(&t[0]);
    CHECK(t[0].state == TMR_FREE);
    a = tmr_new(t, 3, 300, TMR_PLAIN, &pc, 0);
    t[a].saved = 1;
    tmr_stop(&t[a]);
    CHECK(t[a].state == TMR_IDLE && tmr_left_ms(&t[a], 0) == 300000);
    tmr_start(&t[a], &pc, 5000);
    CHECK(t[a].state == TMR_RUNNING && t[a].end_ms == 305000);
    // a full list
    CHECK(tmr_new(t, 3, 10, TMR_PLAIN, &pc, 0) == 1 && tmr_new(t, 3, 20, TMR_PLAIN, &pc, 0) == 2);
    CHECK(tmr_new(t, 3, 30, TMR_PLAIN, &pc, 0) == -1 && tmr_count(t, 3, -1) == 3);
    // the order: ringing, then by time left, then idle
    tmr_stop(&t[0]);                       // saved: idle
    tmr_expire(t, 3, 15000);               // the 10 s one rings
    int o[3];
    CHECK(tmr_order(t, 3, 15000, o) == 3 && o[0] == 1 && o[1] == 2 && o[2] == 0);
    CHECK(tmr_soonest(t, 3, 15000) == 2 && tmr_first(t, 3, TMR_RINGING) == 1);
    CHECK(tmr_count(t, 3, TMR_RUNNING) == 1);
    // pomodoro: work, short break, ... the 4th break is the long one
    memset(t, 0, sizeof(t));
    a = tmr_new(t, 3, 0, TMR_POMO, &pc, 0);
    CHECK(t[a].total_s == 25 * 60 && t[a].phase == POMO_WORK);
    int64_t now = 0;
    int longs = 0, shorts = 0;
    for (int i = 0; i < 8; i++) {
        now = t[a].end_ms;
        tmr_expire(t, 3, now);
        CHECK(t[a].state == TMR_RINGING);
        tmr_next(&t[a], &pc, now);
        if (t[a].phase == POMO_LONG) { longs++; CHECK(t[a].total_s == 15 * 60 && t[a].round == 4); }
        if (t[a].phase == POMO_SHORT) { shorts++; CHECK(t[a].total_s == 5 * 60); }
        if (t[a].phase == POMO_WORK) CHECK(t[a].total_s == 25 * 60);
    }
    CHECK(longs == 1 && shorts == 3);
    t[a].saved = 1;
    tmr_stop(&t[a]);   // a saved pomodoro starts again from the first session
    CHECK(t[a].state == TMR_IDLE && t[a].round == 0 && t[a].phase == POMO_WORK);
    tmr_start(&t[a], &pc, 0);
    CHECK(t[a].total_s == 25 * 60);
}

static void test_sound(void)
{
    CHECK(ringtone_count() >= 4);
    CHECK(sound_amp(0) == 0 && sound_amp(10) <= 16000 && sound_amp(5) < sound_amp(6) && sound_amp(11) == sound_amp(10));
    for (int i = 0; i < ringtone_count(); i++) {
        int c;
        const note_t *n = ringtone(i, &c);
        uint32_t ms = ringtone_ms(i);
        CHECK(c > 0 && ms > 500 && ms < 6000);
        synth_t s;
        synth_start(&s, n, c, 16000);
        static int16_t buf[16000 * 6];
        int got = 0, k, peak = 0;
        while ((k = synth_fill(&s, buf + got, 256, sound_amp(10))) > 0 && got < 16000 * 5) got += k;
        CHECK(got == (int)(ms * 16));   // every note, exactly
        for (int j = 0; j < got; j++) {
            int v = abs(buf[j]);
            if (v > peak) peak = v;
        }
        CHECK(peak > 3000 && peak <= sound_amp(10));
        CHECK(buf[got - 1] == 0 && abs(buf[0]) < 200);   // starts and ends quietly (no click)
        CHECK(synth_fill(&s, buf, 256, 1000) == 0);
    }
}

static uint32_t koch_rng(void) { static uint32_t x = 7; x = x * 1103515245u + 12345u; return x >> 8; }

// keys a text into the decoder with timing that wobbles by +-jitter
static void key_text(morse_dec_t *d, const char *msg, int wpm, double jitter)
{
    int16_t tl[600];
    int n = morse_timeline(msg, wpm, wpm, tl, 600);
    for (int k = 0; k < n; k++) {
        double j = 1 + jitter * (2.0 * (koch_rng() % 1000) / 1000.0 - 1);
        int ms = (int)(abs(tl[k]) * j);
        if (tl[k] > 0) md_mark(d, ms);
        else for (int t = 10; t <= ms; t += 10) md_gap(d, t);
    }
    md_gap(d, 3000);
}

static void test_morse(void)
{
    CHECK(!strcmp(morse_code('a'), ".-") && !strcmp(morse_code('0'), "-----") && !morse_code('#'));
    CHECK(morse_char("-.-") == 'K' && morse_char("........") == 0 && morse_char("") == 0);
    CHECK(strlen(MORSE_KOCH) == KOCH_N);
    for (int i = 0; i < KOCH_N; i++) CHECK(morse_code(MORSE_KOCH[i]) != NULL);
    for (int i = 0; i < morse_count(); i++) CHECK(morse_char(morse_code(morse_nth(i))) == morse_nth(i));
    char b[64];
    morse_pretty(".-", b, sizeof(b));
    CHECK(!strcmp(b, "\xE2\x80\xA2 \xE2\x80\x94"));
    // timing: 20 wpm, a dot is 60 ms; E = dot + letter gap
    int16_t tl[64];
    int n = morse_timeline("E", 20, 20, tl, 64);
    CHECK(n == 2 && tl[0] == 60 && tl[1] == -180);
    n = morse_timeline("A", 20, 20, tl, 64);
    CHECK(n == 4 && tl[0] == 60 && tl[1] == -60 && tl[2] == 180 && tl[3] == -180);
    n = morse_timeline("E E", 20, 20, tl, 64);   // a word gap is 7 units
    CHECK(n == 4 && tl[1] == -420 && tl[3] == -180);
    n = morse_timeline("E", 20, 5, tl, 64);      // Farnsworth: same dot, longer gaps
    CHECK(tl[0] == 60 && tl[1] < -180 * 3);
    n = morse_timeline("È#a", 20, 20, tl, 64);   // accent dropped, unknown skipped
    CHECK(n == 2 + 4);
    note_t nt[64];
    n = morse_notes("A", 20, 20, 700, nt, 64);
    CHECK(n == 4 && nt[0].hz == 700 && nt[0].ms == 60 && nt[1].hz == 0 && nt[2].ms == 180);
    // decoding: steady keying at several speeds, and a shaky hand
    const int speeds[] = {5, 10, 15, 20, 30};
    for (int i = 0; i < 5; i++) {
        morse_dec_t d;
        md_init(&d, 12);   // the receiver does not know the speed
        key_text(&d, "PARIS CQ SOS 73", speeds[i], 0);
        CHECK(!strncmp(d.text, "PARIS CQ SOS 73", 15));
        CHECK(abs(md_wpm(&d) - speeds[i]) <= speeds[i] / 4 + 1);
    }
    morse_dec_t d;
    md_init(&d, 15);
    key_text(&d, "PARIS PARIS", 14, 0.25);
    CHECK(!strncmp(d.text, "PARIS PARIS", 11));
    md_init(&d, 15);
    md_mark(&d, 80);
    md_mark(&d, 240);
    md_signs(&d, b, sizeof(b));
    CHECK(!strcmp(b, ".-"));
    md_gap(&d, 400);
    CHECK(d.got && d.last == 'A');
    md_mark(&d, 5);   // a click is not a sign
    CHECK(d.n == 0);
    md_clear(&d);
    CHECK(d.len == 0 && !d.got);
    // the Koch course: a new letter at 90 % of the last 20
    koch_t k;
    koch_init(&k);
    CHECK(k.level == 2);
    int prev = -1, same = 0;
    for (int i = 0; i < 200; i++) {
        int p = koch_pick(&k, prev, koch_rng);
        CHECK(p >= 0 && p < k.level);
        same += p == prev;
        prev = p;
    }
    CHECK(same == 0);
    for (int i = 0; i < 17; i++) CHECK(!koch_answer(&k, 0, true));
    CHECK(!koch_answer(&k, 1, false) && !koch_answer(&k, 1, true));
    CHECK(koch_recent_pct(&k) == 94 && k.recent_n == 19);
    CHECK(koch_answer(&k, 1, true) && k.level == 3 && k.recent_n == 0);
    CHECK(k.tot[1] == 3 && k.ok[1] == 2);
    for (int i = 0; i < 20; i++) koch_answer(&k, 0, i % 2);   // 50 %: no new letter
    CHECK(k.level == 3);
}

static void test_hw(void)
{
    // the speaker: only the setting
    CHECK(hw_present(false, HW_GPS_AUTO, HW_FOUND_UNKNOWN) == (HW_SPEAKER | HW_GPS));
    CHECK(hw_present(true, HW_GPS_AUTO, HW_FOUND_YES) == HW_GPS);
    // the GPS: automatic follows the detection (not checked yet: there), forced either way
    CHECK(hw_present(false, HW_GPS_AUTO, HW_FOUND_NO) == HW_SPEAKER);
    CHECK(hw_present(false, HW_GPS_YES, HW_FOUND_NO) == (HW_SPEAKER | HW_GPS));
    CHECK(hw_present(false, HW_GPS_NO, HW_FOUND_YES) == HW_SPEAKER);
    CHECK(hw_present(true, HW_GPS_NO, HW_FOUND_YES) == 0);
    // apps: shown when everything they need is there
    CHECK(hw_app_shown(0, 0));
    CHECK(hw_app_shown(HW_SPEAKER, HW_SPEAKER | HW_GPS));
    CHECK(!hw_app_shown(HW_SPEAKER, HW_GPS));
    CHECK(!hw_app_shown(HW_GPS, HW_SPEAKER));
    CHECK(!hw_app_shown(HW_SPEAKER | HW_GPS, HW_SPEAKER));
}

static void test_logring(void)
{
    char buf[16], out[32];
    logring_t r;
    memset(&r, 0x5A, sizeof(r));   // noise after a power on
    CHECK(!logring_valid(&r, sizeof(buf)));
    logring_init(&r, sizeof(buf));
    CHECK(logring_valid(&r, sizeof(buf)) && !logring_valid(&r, 32));
    CHECK(logring_copy(&r, buf, out, sizeof(out)) == 0);
    logring_add(&r, buf, "ab\ncd\n", 6);
    size_t n = logring_copy(&r, buf, out, sizeof(out));
    CHECK(n == 6 && !memcmp(out, "ab\ncd\n", 6));
    // wrapping: the oldest bytes go, and the cut line with them
    logring_add(&r, buf, "efgh\nijklm\n", 11);   // 17 bytes in a ring of 16
    n = logring_copy(&r, buf, out, sizeof(out));
    CHECK(n == 14 && !memcmp(out, "cd\nefgh\nijklm\n", 14));
    // more than the ring at once: only the end
    logring_add(&r, buf, "0123456789abcdefghij\n", 21);
    CHECK(logring_valid(&r, sizeof(buf)) && r.len == 16);
    n = logring_copy(&r, buf, out, sizeof(out));
    CHECK(n == 15 && !memcmp(out, "6789abcdefghij\n", 15));
    // a short output keeps the newest bytes
    logring_init(&r, sizeof(buf));
    logring_add(&r, buf, "hello\nworld\n", 12);
    n = logring_copy(&r, buf, out, 6);
    CHECK(n == 6 && !memcmp(out, "world\n", 6));
}

static void test_dice_saved(void)
{
    dice_saved_list_t l;
    memset(&l, 0, sizeof(l));
    dice_spec_t fb = {8, 6, 0, DICE_NORMAL, 0}, ls = {1, 8, 3, DICE_NORMAL, 0}, dh = {1, 20, 2, DICE_DH, 0};
    CHECK(dsaved_add(&l, "  Fireball ", &fb) == 0 && !strcmp(l.e[0].name, "Fireball"));
    CHECK(dsaved_add(&l, "", &ls) == 1 && !strcmp(l.e[1].name, "d8+3"));   // no name: the roll
    CHECK(dsaved_add(&l, NULL, &dh) == 2 && !strcmp(l.e[2].name, "2d12+2"));
    CHECK(l.n == 3 && dsaved_find(&l, &ls) == 1 && dsaved_find(&l, &dh) == 2);
    dice_spec_t dh2 = {2, 12, 2, DICE_DH, 0};   // Daggerheart ignores count and sides
    CHECK(dsaved_find(&l, &dh2) == 2);
    dice_spec_t other = {2, 6, 0, DICE_NORMAL, 0};
    CHECK(dsaved_find(&l, &other) < 0);
    // moving and deleting
    CHECK(dsaved_move(&l, 0, 1) == 1 && !strcmp(l.e[1].name, "Fireball") && !strcmp(l.e[0].name, "d8+3"));
    CHECK(dsaved_move(&l, 0, -1) == 0 && dsaved_move(&l, 2, 1) == 2);   // at the ends: stays
    dsaved_del(&l, 0);
    CHECK(l.n == 2 && !strcmp(l.e[0].name, "Fireball") && l.e[2].name[0] == 0);
    dsaved_del(&l, 5);
    CHECK(l.n == 2);
    // long names: cut on a character boundary (a 2-byte UTF-8 letter at the end)
    char nm[DSAVED_NAME];
    dsaved_name(nm, "Palla di fuoco potenziat\xC3\xA0 ancora", &fb);
    CHECK(strlen(nm) <= DSAVED_NAME - 1 && ((unsigned char)nm[strlen(nm) - 1] & 0xC0) != 0xC0);
    dsaved_name(nm, "abcdefghijklmnopqrstuv\xC3\xA8", &fb);   // 22 + 2 bytes: the letter would not fit
    CHECK(!strcmp(nm, "abcdefghijklmnopqrstuv"));
    dsaved_name(nm, "a\nb", &fb);
    CHECK(!strcmp(nm, "a b"));
    // full
    for (int i = l.n; i < DSAVED_MAX; i++) CHECK(dsaved_add(&l, "x", &fb) == i);
    CHECK(dsaved_add(&l, "y", &fb) < 0 && l.n == DSAVED_MAX);
    // a damaged blob
    l.n = 200;
    dsaved_fix(&l);
    CHECK(l.n == 0);
    l.n = 1;
    memset(l.e[0].name, 0, sizeof(l.e[0].name));
    l.e[0].spec = (dice_spec_t){0, 0, 0, 0, 0};
    dsaved_fix(&l);
    CHECK(l.e[0].name[0] != 0 && l.e[0].spec.count >= 1);
}

static void test_dice_hist_taps(void)
{
    dice_hist_t h;
    memset(&h, 0, sizeof(h));
    dice_result_t r;
    memset(&r, 0, sizeof(r));
    dice_spec_t s = {1, 20, 0, DICE_NORMAL, 0};
    for (int i = 1; i <= DHIST_MAX + 5; i++) {
        r.total = i;
        dhist_push(&h, &s, &r);
    }
    CHECK(h.n == DHIST_MAX && h.e[0].res.total == DHIST_MAX + 5 && h.e[DHIST_MAX - 1].res.total == 6);
    h.n = 99;   // damaged
    dhist_push(&h, &s, &r);
    CHECK(h.n == 1);
    // taps: three in a row on the same spot
    tap_burst_t b = {0};
    CHECK(tap_burst_add(&b, 1000, 200, 200) == 1);
    CHECK(tap_burst_add(&b, 1300, 210, 190) == 2);
    CHECK(tap_burst_add(&b, 1700, 205, 205) == 3);
    CHECK(tap_burst_add(&b, 2300, 205, 205) == 1);              // too late
    CHECK(tap_burst_add(&b, 2400, 400, 205) == 1);              // too far
    CHECK(tap_burst_add(&b, 2500, 400, 205) == 2);
    // the screen of a game
    CHECK(game_screen_state(0, GAME_DIM_MS, 300000) == GAME_BRIGHT);
    CHECK(game_screen_state(GAME_DIM_MS, GAME_DIM_MS, 300000) == GAME_DIM);
    CHECK(game_screen_state(300000, GAME_DIM_MS, 300000) == GAME_OFF);
    CHECK(game_screen_state(9000000, GAME_DIM_MS, 0) == GAME_DIM);
    CHECK(game_off_ms(0) == 300000 && game_off_ms(2) == 120000 && game_off_ms(255) == 0);
}

int main(void)
{
    test_dice_saved();
    test_dice_hist_taps();
    test_hw();
    test_logring();
    test_morse();
    test_timers();
    test_sound();
    test_trail();
    test_gps();
    test_pack();
    test_media_filter();
    test_calendar();
    test_battery();
    test_daggerheart();
    test_dice();
    test_dstat();
    test_kind();
    test_amj();
    test_name();
    test_misc();
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
