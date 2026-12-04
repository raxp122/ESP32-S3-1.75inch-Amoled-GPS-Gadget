// board.c - I2C bus and on-board chips. Register sequences follow the Waveshare BSP and the
// ones proven on the same board in raxp122/ESP32-Developement.
#include "board.h"
#include <string.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "board";

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t dev_tca, dev_rtc, dev_imu, dev_touch, dev_axp, dev_gps_w, dev_gps_r, dev_gps_d, dev_codec;
static bool imu_ok;

// The bus is shared; the GPS needs it to itself for a whole exchange (command, ~100 ms, answer):
// other chips talking in between seem to break it. Everyone on the bus takes this lock.
static SemaphoreHandle_t bus_mtx;

void board_i2c_lock(void) { if (bus_mtx) xSemaphoreTakeRecursive(bus_mtx, portMAX_DELAY); }
void board_i2c_unlock(void) { if (bus_mtx) xSemaphoreGiveRecursive(bus_mtx); }

static esp_err_t reg_write(i2c_master_dev_handle_t d, uint8_t reg, uint8_t val)
{
    uint8_t b[2] = {reg, val};
    board_i2c_lock();
    esp_err_t r = i2c_master_transmit(d, b, 2, 50);
    board_i2c_unlock();
    return r;
}

static esp_err_t reg_read(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *buf, size_t n)
{
    board_i2c_lock();
    esp_err_t r = i2c_master_transmit_receive(d, &reg, 1, buf, n, 50);
    board_i2c_unlock();
    return r;
}

static i2c_master_dev_handle_t add_dev_hz(uint8_t addr, uint32_t hz, uint32_t stretch_us)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = hz,
        .scl_wait_us = stretch_us,   // 0: the driver's 2 ms
    };
    i2c_master_dev_handle_t h = NULL;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &h));
    return h;
}

static i2c_master_dev_handle_t add_dev(uint8_t addr) { return add_dev_hz(addr, 300000, 0); }

// A chip left half-way through a transfer by a software reset can hold SDA low forever:
// up to 9 clock pulses let it finish the byte, then a STOP frees the bus.
static void bus_unstick(int sda, int scl)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << sda) | (1ULL << scl),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    gpio_set_level(sda, 1);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);
    if (gpio_get_level(sda)) return;
    for (int n = 0; n < 9 && !gpio_get_level(sda); n++) {
        gpio_set_level(scl, 0);
        esp_rom_delay_us(10);
        gpio_set_level(scl, 1);
        esp_rom_delay_us(10);
    }
    gpio_set_level(scl, 0);
    esp_rom_delay_us(10);
    gpio_set_level(sda, 0);
    esp_rom_delay_us(10);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);
    gpio_set_level(sda, 1);
    esp_rom_delay_us(10);
    ESP_LOGW(TAG, "I2C bus was stuck, released");
}

/* ---------------- AXP2101 ---------------- */

static uint8_t axp_get(uint8_t reg)
{
    uint8_t v = 0;
    reg_read(dev_axp, reg, &v, 1);
    return v;
}

static void axp_init(void)
{
    reg_write(dev_axp, 0x30, axp_get(0x30) | 0x01);   // battery voltage ADC on
    reg_write(dev_axp, 0x18, axp_get(0x18) | 0x08);   // fuel gauge on
    // PWR held: the PMU's own forced power-off only after 10 s. The firmware shuts down
    // cleanly at 5 s (see input.c), the 10 s one is the last resort if the firmware hangs.
    reg_write(dev_axp, 0x27, axp_get(0x27) | 0x0C);
}

/* ---------------- TCA9554 ---------------- */

static void tca_init(void)
{
    // everything input except the GPS reset (-G version)
    uint8_t out = 0xFF, cfg = 0xFF;
    reg_read(dev_tca, 0x01, &out, 1);
    reg_read(dev_tca, 0x03, &cfg, 1);
    cfg &= ~(1 << EXIO_GPS_RST);
    if (reg_write(dev_tca, 0x01, out) != ESP_OK || reg_write(dev_tca, 0x03, cfg) != ESP_OK)
        ESP_LOGW(TAG, "TCA9554 not responding");
}

void board_gps_enable(bool on)
{
    // on: the pin back to an input, as after power-up (Waveshare's own GPS example never drives
    // it); off: held low. Whatever the pin's polarity, "on" is the state the module runs in.
    uint8_t out = 0xFF, cfg = 0xFF;
    if (reg_read(dev_tca, 0x01, &out, 1) != ESP_OK || reg_read(dev_tca, 0x03, &cfg, 1) != ESP_OK) return;
    if (on) {
        reg_write(dev_tca, 0x03, cfg | (1 << EXIO_GPS_RST));
    } else {
        reg_write(dev_tca, 0x01, out & ~(1 << EXIO_GPS_RST));
        reg_write(dev_tca, 0x03, cfg & ~(1 << EXIO_GPS_RST));
    }
}

/* ---------------- IMU ---------------- */

static void imu_init(void)
{
    uint8_t id = 0;
    if (reg_read(dev_imu, 0x00, &id, 1) != ESP_OK || id != 0x05) {
        ESP_LOGW(TAG, "QMI8658 not found (id=0x%02x)", id);
        return;
    }
    reg_write(dev_imu, 0x02, 0x40);   // CTRL1: register auto-increment
    reg_write(dev_imu, 0x03, 0x15);   // CTRL2: +-4 g
    reg_write(dev_imu, 0x08, 0x01);   // CTRL7: accelerometer on
    imu_ok = true;
}

void board_init(void)
{
    bus_mtx = xSemaphoreCreateRecursiveMutex();
    bus_unstick(PIN_I2C_SDA, PIN_I2C_SCL);
    i2c_master_bus_config_t bc = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_I2C_SCL,
        .sda_io_num = PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &bus));
    dev_axp = add_dev(ADDR_AXP2101);
    dev_tca = add_dev(ADDR_TCA9554);
    dev_rtc = add_dev(ADDR_RTC);
    dev_imu = add_dev(ADDR_IMU);
    dev_touch = add_dev(ADDR_TOUCH);
    dev_codec = add_dev(ADDR_CODEC);
    // -G: the LC76G answers on two addresses (commands / data), at 100 kHz like Waveshare's example
    // it holds the clock low while it prepares an answer (clock stretching) for longer than the
    // driver's default 2 ms: up to ~100 ms allowed, like the old driver's maximum
    dev_gps_w = add_dev_hz(0x50, 100000, 100000);
    dev_gps_r = add_dev_hz(0x54, 100000, 100000);
    dev_gps_d = add_dev_hz(0x58, 100000, 100000);   // commands to the module
    axp_init();
    tca_init();

    gpio_config_t rst = {.pin_bit_mask = 1ULL << PIN_TP_RST, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&rst);
    gpio_set_level(PIN_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TP_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    imu_init();
    gpio_config_t io = {.pin_bit_mask = 1ULL << PIN_BTN_BOOT, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
}

i2c_master_dev_handle_t board_touch_dev(void) { return dev_touch; }

bool board_codec_write(uint8_t reg, uint8_t val) { return reg_write(dev_codec, reg, val) == ESP_OK; }

int board_codec_read(uint8_t reg)
{
    uint8_t v;
    return reg_read(dev_codec, reg, &v, 1) == ESP_OK ? v : -1;
}

bool board_touch_recover(void)
{
    board_i2c_lock();
    i2c_master_bus_reset(bus);
    board_i2c_unlock();
    gpio_set_level(PIN_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TP_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_LOGW(TAG, "touch: bus reset and controller restarted");
    return true;
}

void board_battery_setup(int mah, bool care)
{
    // constant charge current at about 0.5 C: 0x62 bits 4:0, 100-200 mA in 25 mA steps
    // (codes 4-8), then 300, 400, 500... mA (codes 9, 10, 11...)
    int ma = mah / 2;
    uint8_t code = ma >= 500 ? 11 : ma >= 400 ? 10 : ma >= 300 ? 9 : ma >= 200 ? 8 : ma >= 175 ? 7 : ma >= 150 ? 6 : ma >= 125 ? 5 : 4;
    reg_write(dev_axp, 0x62, (axp_get(0x62) & 0xE0) | code);
    // charge voltage: 0x64 bits 2:0, 2 = 4.1 V, 3 = 4.2 V
    reg_write(dev_axp, 0x64, (axp_get(0x64) & 0xF8) | (care ? 2 : 3));
    // VSYS power-off threshold: 0x24 bits 2:0, 2.6 V + n x 100 mV -> 3.2 V
    reg_write(dev_axp, 0x24, (axp_get(0x24) & 0xF8) | 6);
    ESP_LOGI(TAG, "battery %d mAh: charge %d mA%s", mah, code <= 8 ? 100 + (code - 4) * 25 : 300 + (code - 9) * 100,
             care ? ", up to 4.1 V" : "");
}

void board_power_off(void) { reg_write(dev_axp, 0x10, axp_get(0x10) | 0x01); }

bool board_charging(void) { return ((axp_get(0x01) >> 5) & 0x03) == 0x01; }
bool board_usb_power(void) { return (axp_get(0x00) >> 5) & 1; }

float board_battery_volts(void)
{
    if (!(axp_get(0x00) & 0x08)) return 0;   // no battery
    uint8_t r[2] = {0};
    if (reg_read(dev_axp, 0x34, r, 2) != ESP_OK) return 0;
    return (((r[0] & 0x3F) << 8) | r[1]) / 1000.0f;
}

bool board_battery_present(void) { return axp_get(0x00) & 0x08; }

void board_gauge_reset(void)
{
    // switching the gauge off and on drops what it had learned about the old cell; it starts
    // again from the open-circuit voltage
    reg_write(dev_axp, 0x18, axp_get(0x18) & ~0x08);
    vTaskDelay(pdMS_TO_TICKS(20));
    reg_write(dev_axp, 0x18, axp_get(0x18) | 0x08);
    ESP_LOGI(TAG, "fuel gauge reset");
}

int board_battery_percent(void)
{
    if (!(axp_get(0x00) & 0x08)) return -1;
    uint8_t p = axp_get(0xA4);
    return p <= 100 ? p : -1;
}

/* ---------------- RTC PCF85063 (keeps UTC) ---------------- */

static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t bin2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

rtc_status_t board_rtc_get(struct tm *t)
{
    uint8_t r[7];
    if (reg_read(dev_rtc, 0x04, r, 7) != ESP_OK) return RTC_NO_CHIP;
    if (r[0] & 0x80) return RTC_STOPPED;   // oscillator stopped: time not reliable
    memset(t, 0, sizeof(*t));
    t->tm_sec = bcd2bin(r[0] & 0x7F);
    t->tm_min = bcd2bin(r[1] & 0x7F);
    t->tm_hour = bcd2bin(r[2] & 0x3F);
    t->tm_mday = bcd2bin(r[3] & 0x3F);
    t->tm_mon = bcd2bin(r[5] & 0x1F) - 1;
    t->tm_year = bcd2bin(r[6]) + 100;
    return t->tm_year >= 125 ? RTC_OK : RTC_UNSET;
}

bool board_rtc_write(const struct tm *t)
{
    uint8_t b[8] = {
        0x04,
        bin2bcd(t->tm_sec), bin2bcd(t->tm_min), bin2bcd(t->tm_hour),
        bin2bcd(t->tm_mday), (uint8_t)t->tm_wday, bin2bcd(t->tm_mon + 1),
        bin2bcd((t->tm_year - 100) % 100),
    };
    for (int tries = 0; tries < 3; tries++) {
        board_i2c_lock();
        esp_err_t w = i2c_master_transmit(dev_rtc, b, sizeof(b), 50);
        board_i2c_unlock();
        if (w != ESP_OK) continue;
        struct tm r;
        if (board_rtc_get(&r) == RTC_OK && r.tm_mday == t->tm_mday && r.tm_year == t->tm_year) return true;
    }
    return false;
}

/* ---------------- IMU / buttons ---------------- */

bool board_imu_ok(void) { return imu_ok; }

void board_imu_gyro(bool on)
{
    if (!imu_ok) return;
    // CTRL3: +-256 dps (128 LSB/dps), 112 Hz; CTRL7: accelerometer, plus the gyroscope when on
    if (on) reg_write(dev_imu, 0x04, 0x46);
    reg_write(dev_imu, 0x08, on ? 0x03 : 0x01);
}

bool board_imu_read(vec3_t *a, vec3_t *g)
{
    if (!imu_ok) return false;
    uint8_t r[12];
    if (reg_read(dev_imu, 0x35, r, 12) != ESP_OK) return false;
    const float ka = 1.0f / 8192.0f, kg = 1.0f / 128.0f;
    a->x = (int16_t)(r[0] | r[1] << 8) * ka;
    a->y = (int16_t)(r[2] | r[3] << 8) * ka;
    a->z = (int16_t)(r[4] | r[5] << 8) * ka;
    g->x = (int16_t)(r[6] | r[7] << 8) * kg;
    g->y = (int16_t)(r[8] | r[9] << 8) * kg;
    g->z = (int16_t)(r[10] | r[11] << 8) * kg;
    return true;
}

/* ---------------- GPS (LC76G, -G only) ---------------- */

bool board_gps_probe(void)
{
    uint8_t ask[8] = {0x08, 0x00, 0x51, 0xAA, 0x04, 0x00, 0x00, 0x00};
    board_i2c_lock();
    bool ok = i2c_master_transmit(dev_gps_w, ask, sizeof(ask), 1000) == ESP_OK;
    board_i2c_unlock();
    return ok;
}

static esp_err_t gps_err;   // the last I2C error of the GPS (diagnostics)
static uint32_t gps_len;    // the last length the module announced

uint32_t board_gps_last_len(void) { return gps_len; }

int board_gps_last_error(void) { return gps_err; }

// the module may refuse (NACK) while it is busy: try again a few times, as Quectel suggests
static bool gps_rx(uint8_t *b, size_t n, int tries, int timeout_ms)
{
    for (int i = 0; i < tries; i++) {
        if (i) vTaskDelay(pdMS_TO_TICKS(30));
        gps_err = i2c_master_receive(dev_gps_r, b, n, timeout_ms);
        if (gps_err == ESP_OK) return true;
    }
    return false;
}

static int gps_read(char *buf, int max);

int board_gps_read(char *buf, int max)
{
    board_i2c_lock();   // the whole exchange without other traffic on the bus
    int r = gps_read(buf, max);
    board_i2c_unlock();
    return r;
}

static int gps_read(char *buf, int max)
{
    // ask how many bytes are waiting, then ask for them: the module needs ~100 ms each time
    uint8_t ask[8] = {0x08, 0x00, 0x51, 0xAA, 0x04, 0x00, 0x00, 0x00};
    if ((gps_err = i2c_master_transmit(dev_gps_w, ask, sizeof(ask), 1000)) != ESP_OK) return -1;
    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t b[4] = {0};
    if (!gps_rx(b, 4, 5, 1000)) {
        // from the start once more
        if ((gps_err = i2c_master_transmit(dev_gps_w, ask, sizeof(ask), 1000)) != ESP_OK) return -1;
        vTaskDelay(pdMS_TO_TICKS(150));
        if (!gps_rx(b, 4, 5, 1000)) return -2;
    }
    uint32_t n = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
    gps_len = n;
    if (n == 0 || n > 65536) return 0;
    // as in Waveshare's example: a pause before asking for the data too, and always for all of
    // it (the length the module gave, the same 4 bytes back)
    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t req[8] = {0x00, 0x20, 0x51, 0xAA, b[0], b[1], b[2], b[3]};
    int tries = 0;
    while ((gps_err = i2c_master_transmit(dev_gps_w, req, sizeof(req), 1000)) != ESP_OK) {
        if (++tries == 5) return -3;
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t *data = n <= (uint32_t)max ? (uint8_t *)buf : heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!data) return -4;
    bool ok = gps_rx(data, n, 5, 3000);
    if (data != (uint8_t *)buf) {
        if (ok) memcpy(buf, data + n - max, max);   // the newest part
        heap_caps_free(data);
        n = max;
    }
    return ok ? (int)n : -4;
}

// a command to the module (Quectel LC76G I2C note: ask the free room, announce the length at
// register 0xAA531000, then the bytes to 0x58); the answer ($PAIR001) comes with the NMEA
int board_gps_write(const char *cmd, int len)
{
    board_i2c_lock();
    int r = 0;
    uint8_t ask[8] = {0x04, 0x00, 0x51, 0xAA, 0x04, 0x00, 0x00, 0x00};
    uint8_t b[4] = {0};
    if ((gps_err = i2c_master_transmit(dev_gps_w, ask, sizeof(ask), 1000)) != ESP_OK) r = -5;
    if (!r) { vTaskDelay(pdMS_TO_TICKS(20)); if (!gps_rx(b, 4, 5, 1000)) r = -6; }
    uint32_t room = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
    if (!r && room < (uint32_t)len) r = -7;
    if (!r) {
        uint8_t cr[8] = {0x00, 0x10, 0x53, 0xAA, (uint8_t)len, (uint8_t)(len >> 8), 0, 0};
        vTaskDelay(pdMS_TO_TICKS(20));
        if ((gps_err = i2c_master_transmit(dev_gps_w, cr, sizeof(cr), 1000)) != ESP_OK) r = -8;
    }
    if (!r) {
        vTaskDelay(pdMS_TO_TICKS(20));
        if ((gps_err = i2c_master_transmit(dev_gps_d, (const uint8_t *)cmd, len, 1000)) != ESP_OK) r = -9;
    }
    board_i2c_unlock();
    return r;
}

bool board_imu_accel(vec3_t *g)
{
    if (!imu_ok) return false;
    uint8_t r[6];
    if (reg_read(dev_imu, 0x35, r, 6) != ESP_OK) return false;
    const float k = 1.0f / 8192.0f;   // +-4 g
    g->x = (int16_t)(r[0] | r[1] << 8) * k;
    g->y = (int16_t)(r[2] | r[3] << 8) * k;
    g->z = (int16_t)(r[4] | r[5] << 8) * k;
    return true;
}

bool board_btn_boot(void) { return gpio_get_level(PIN_BTN_BOOT) == 0; }

bool board_btn_pwr(void)
{
    uint8_t in = 0;
    if (reg_read(dev_tca, 0x00, &in, 1) != ESP_OK) return false;
    return (in >> EXIO_PWR) & 1;
}
