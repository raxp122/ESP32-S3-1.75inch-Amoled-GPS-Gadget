// settings.h - persistent settings (NVS namespace "amulet", one blob).
// New fields go at the END of the struct: an older blob is read over the defaults, so the
// fields it does not have keep their default values (no migration needed).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "core.h"

#define DICE_FAVS 6

typedef struct {
    // screen
    uint8_t  brightness;        // 5-100, menus
    uint8_t  rotation;          // 0-3: 0/90/180/270 degrees, how the board sits in the case
    uint8_t  accent;            // index in the accent palette (ui.c)
    uint8_t  lang;              // lang_t (i18n.h)
    uint16_t sleep_s;           // menus: screen off after this idle time (0 = never)
    // wi-fi
    uint8_t  wifi_on;
    char     wifi_ssid[33];
    char     wifi_pass[65];
    uint8_t  ota_auto;          // check for a new release when internet is available
    uint8_t  tz;                // index in the time-zone table (ui.c)
    // pendant (display mode)
    uint8_t  disp_brightness;   // 5-100
    uint16_t disp_interval_s;   // slideshow: time per media
    uint8_t  disp_shuffle;
    uint16_t disp_off_min;      // screen off after this many minutes (0 = always on)
    uint8_t  motion_wake;       // the timer counts from the last movement; moving wakes the screen
    uint8_t  night_on;
    uint8_t  night_from_h;      // 0-23
    uint8_t  night_to_h;        // 0-23
    uint8_t  night_mode;        // 0 = dim, 1 = screen off
    uint8_t  disp_slideshow;    // last display mode: 1 slideshow, 0 single media
    char     disp_last[48];     // last media shown (file name)
    uint8_t  gps_on;            // -G version: GPS powered (unused for now)
    // dice
    dice_spec_t dice;           // the current roll
    uint8_t  dice_shake;        // shake the pendant to roll
    dice_spec_t dice_fav[DICE_FAVS];   // saved rolls (count 0 = empty)
    // power (0.1.7)
    uint8_t  home_loop;         // home list: 1 goes round, 0 stops at the ends
    uint8_t  power_save;        // CPU frequency scaling + light sleep (not on USB power)
    uint8_t  wifi_save;         // Wi-Fi off in pendant mode and with the screen off
    uint16_t battery_mah;       // battery capacity: charge current, warnings
    uint8_t  battery_care;      // charge to 4.1 V (~90 %) instead of 4.2 V
    // 0.1.16
    uint8_t  home_shortcut;     // app on the fixed button at the bottom of the home ring (home.c order)
    // 0.1.21
    uint8_t  clock_on;          // the clock app keeps the screen on (dimmed when not touched)
    // 0.1.3x: what pendant mode plays and a slideshow interval for each choice
    // (disp_interval_s above is no longer used)
    uint8_t  disp_filter;       // MEDIA_FILTER_ALL / _IMAGES / _ANIM
    uint16_t disp_int_all_s;    // slideshow interval: everything
    uint16_t disp_int_img_s;    //                     images only
    uint16_t disp_int_anim_s;   //                     GIFs and videos only
    uint8_t  battery_off_pct;   // power off below this charge (0 = never; the PMU still cuts at 3.2 V)
    uint8_t  tarot_reversed;    // cards may come out reversed
    uint8_t  tarot_three;       // draw three cards (past, present, future) instead of one
    uint8_t  map_north_up;      // unused (the vector map is gone): kept for the saved layout
    uint8_t  map_zoom4;         // unused, as above
    // 0.1.4x. tarot_reversed above read 0 from the padding byte of older blobs: replaced by a
    // field whose 0 is the default. A new field is best one whose default is 0.
    uint8_t  tarot_no_reversed; // reversed tarot cards switched off
    // sound and timers (0 = the default for all of them)
    uint8_t  sound_quiet;       // volume steps under the top: 0 loudest .. 10 silent
    uint8_t  sound_tone;        // ringtone (core.c)
    uint8_t  ring_len;          // how long a timer rings: index in timers.c (0 = 1 min)
    uint8_t  pomo_work;         // pomodoro minutes: work (0 = 25)
    uint8_t  pomo_short;        //                   short break (0 = 5)
    uint8_t  pomo_long;         //                   long break, every 4 sessions (0 = 15)
    // optional hardware (hw.h)
    uint8_t  hw_no_speaker;     // 1: no speaker wired (apps that only make sound leave home)
    uint8_t  hw_gps;            // HW_GPS_AUTO / _YES / _NO (core.h)
    // dice
    uint8_t  dice_off_min;      // the dice screen goes off after this many idle minutes (0 = 5, 255 = never)
    uint8_t  dice_fw_init;      // dice firmware: its own defaults applied once (battery guard at 20 %)
} settings_t;

extern settings_t g_set;

// the bytes really used (no padding at the end): what is saved, so that a field added later
// never reads an old padding byte. Keep it on the last field.
#define SETTINGS_LEN (offsetof(settings_t, dice_fw_init) + sizeof(uint8_t))

void settings_load(void);
// other data kept in the NVS next to the settings (a blob of exactly len bytes; len 0 erases)
bool settings_blob_load(const char *key, void *buf, size_t len);
void settings_blob_save(const char *key, const void *buf, size_t len);
void settings_save(void);
void settings_mark(void);    // changed: saved at the next settings_flush() (menus leaving)
void settings_flush(void);
uint16_t *settings_interval(int filter);   // the slideshow interval (s) for a media filter
void settings_reset(void);
