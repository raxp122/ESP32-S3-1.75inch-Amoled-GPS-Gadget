// audio.c - see audio.h. The codec setup is the one TamaPoke uses on this same board: the
// ES8311 takes its clock from BCLK, 16 kHz, 16-bit stereo (the same sample on both sides).
#include "audio.h"
#include "board.h"
#include "core.h"
#include "power.h"
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "audio";

#define RATE    16000
#define FRAMES  256

static i2s_chan_handle_t tx;
static TaskHandle_t task_h;
static bool codec_ok;
static volatile int req_tone, req_level, req_secs;
static volatile bool req_new, req_stop, playing;

static void wr(uint8_t reg, uint8_t val) { board_codec_write(reg, val); }
static void upd(uint8_t reg, uint8_t mask, uint8_t val)
{
    int v = board_codec_read(reg);
    if (v >= 0) wr(reg, (uint8_t)((v & ~mask) | (val & mask)));
}

static bool codec_init(void)
{
    if (board_codec_read(0xFD) < 0) {   // chip id: no answer, no codec
        ESP_LOGW(TAG, "ES8311 not answering");
        return false;
    }
    // open
    wr(0x0D, 0xFA); wr(0x44, 0x08); wr(0x44, 0x08);
    wr(0x01, 0x30); wr(0x02, 0x00); wr(0x03, 0x10); wr(0x16, 0x24); wr(0x04, 0x10);
    wr(0x05, 0x00); wr(0x0B, 0x00); wr(0x0C, 0x00); wr(0x10, 0x1F); wr(0x11, 0x7F);
    wr(0x00, 0x80); wr(0x00, 0x80);
    // clock from BCLK, internal reference to the DAC
    wr(0x01, 0xBF); upd(0x06, 0x20, 0x00);
    wr(0x13, 0x10); wr(0x1B, 0x0A); wr(0x1C, 0x6A); wr(0x44, 0x58);
    // 16 kHz
    wr(0x02, 0x18); wr(0x05, 0x00); wr(0x03, 0x10); wr(0x04, 0x20);
    upd(0x07, 0x3F, 0x00); wr(0x08, 0xFF); upd(0x06, 0x1F, 0x03);
    // I2S, 16 bit
    wr(0x09, 0x0C); wr(0x0A, 0x0C);
    // start
    wr(0x00, 0x80); wr(0x01, 0xBF); wr(0x09, 0x0C); wr(0x0A, 0x0C); wr(0x17, 0xBF);
    wr(0x0E, 0x02); wr(0x12, 0x00); wr(0x14, 0x1A); wr(0x0D, 0x01); wr(0x15, 0x40);
    wr(0x37, 0x08); wr(0x45, 0x00);
    wr(0x32, 0xBF);            // DAC volume 0 dB: the loudness is set on the samples
    upd(0x31, 0x60, 0x00);     // unmute
    return true;
}

static bool i2s_init(void)
{
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.auto_clear = true;
    if (i2s_new_channel(&cc, &tx, NULL) != ESP_OK) return false;
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK, .bclk = PIN_I2S_BCLK, .ws = PIN_I2S_WS,
            .dout = PIN_I2S_DOUT, .din = I2S_GPIO_UNUSED,
        },
    };
    if (i2s_channel_init_std_mode(tx, &sc) != ESP_OK) {
        i2s_del_channel(tx);
        tx = NULL;
        return false;
    }
    return true;
}

static void pa(bool on) { gpio_set_level(PIN_SPK_PA, on); }

static void play(int tone, int level, int secs)
{
    static int16_t mono[FRAMES], st[FRAMES * 2];
    int count;
    const note_t *notes = ringtone(tone, &count);
    int amp = sound_amp(level);
    int64_t until = esp_timer_get_time() + (int64_t)secs * 1000000;
    synth_t s;
    synth_start(&s, notes, count, RATE);
    power_hold(true);
    i2s_channel_enable(tx);
    // a little silence first: the codec and the amplifier settle without a pop
    memset(st, 0, sizeof(st));
    size_t w;
    i2s_channel_write(tx, st, sizeof(st), &w, portMAX_DELAY);
    pa(true);
    vTaskDelay(pdMS_TO_TICKS(8));
    while (!req_stop && !req_new) {
        int n = synth_fill(&s, mono, FRAMES, amp);
        if (n < FRAMES) {   // the melody ended: again, while there is time
            if (secs && esp_timer_get_time() < until) synth_start(&s, notes, count, RATE);
            if (!n) { if (s.idx < s.count) continue; else break; }
        }
        for (int i = 0; i < FRAMES; i++) st[2 * i] = st[2 * i + 1] = i < n ? mono[i] : 0;
        i2s_channel_write(tx, st, sizeof(st), &w, portMAX_DELAY);
    }
    memset(st, 0, sizeof(st));
    for (int i = 0; i < 3; i++) i2s_channel_write(tx, st, sizeof(st), &w, portMAX_DELAY);
    pa(false);
    i2s_channel_disable(tx);
    power_hold(false);
}

static void task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (req_new) {
            req_new = false;
            req_stop = false;
            int tone = req_tone, level = req_level, secs = req_secs;
            if (level <= 0) continue;
            if (!tx) {
                codec_ok = codec_init();
                if (!codec_ok || !i2s_init()) { ESP_LOGW(TAG, "no audio"); break; }
            }
            playing = true;
            play(tone, level, secs);
            playing = false;
        }
    }
}

void audio_init(void)
{
    gpio_config_t io = {.pin_bit_mask = 1ULL << PIN_SPK_PA, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    pa(false);
    xTaskCreatePinnedToCore(task, "audio", 4096, NULL, 6, &task_h, 1);
}

void audio_ring(int tone, int level, int secs)
{
    if (!task_h) return;
    req_tone = tone;
    req_level = level;
    req_secs = secs;
    req_new = true;
    xTaskNotifyGive(task_h);
}

void audio_stop(void) { req_stop = true; }

bool audio_playing(void) { return playing || req_new; }
