#include "chain_captain_hw.h"
#include "rg_system.h"
#include "rg_i2c.h"
#include "rg_audio.h"
#include "rg_storage.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <driver/gpio.h>
#include <driver/i2c.h>
#include <driver/uart.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// ---- I2C Addresses ----
#define M5PM1_ADDR              0x6E
#define M5IOE1_DEFAULT_ADDR     0x4F  // Fixed by IOEG7 strap on Chain Captain
#define ES8311_ADDR             0x18

// ---- M5PM1 Registers ----
#define M5PM1_REG_DEVICE_ID     0x00
#define M5PM1_REG_PWR_SRC       0x04
#define M5PM1_REG_WAKE_SRC      0x05
#define M5PM1_REG_PWR_CFG       0x06
#define M5PM1_REG_HOLD_CFG      0x07
#define M5PM1_REG_I2C_CFG       0x09
#define M5PM1_REG_WDT_CNT       0x0A
#define M5PM1_REG_SYS_CMD       0x0C
#define M5PM1_SYS_CMD_OFF       0xA1  // Key 0xA0 | CMD 0x01 (Shutdown)
#define M5PM1_REG_GPIO_MODE     0x10
#define M5PM1_REG_GPIO_OUT      0x11
#define M5PM1_REG_GPIO_IN       0x12
#define M5PM1_REG_GPIO_DRV      0x13
#define M5PM1_REG_GPIO_PUPD0    0x14
#define M5PM1_REG_GPIO_FUNC0    0x16
#define M5PM1_REG_VBAT_L        0x22
#define M5PM1_REG_VIN_L         0x24
#define M5PM1_REG_5VINOUT_L     0x26
#define M5PM1_PWR_CHG_EN        (1 << 0)
#define M5PM1_PWR_DCDC_EN       (1 << 1) // 3V3_L2: powers both the ESP32-S3 and the M5IOE1
#define M5PM1_PWR_LDO_EN        (1 << 2) // 3V3_L1: IMU
#define M5PM1_PWR_BOOST_EN      (1 << 3)
#define M5PM1_PIN_CHAIN5V_EN    3

// ---- M5IOE1 Registers ----
#define M5IOE1_REG_UID_L        0x00
#define M5IOE1_REG_REV          0x02
#define M5IOE1_REG_GPIO_MODE_L  0x03
#define M5IOE1_REG_GPIO_MODE_H  0x04
#define M5IOE1_REG_GPIO_OUT_L   0x05
#define M5IOE1_REG_GPIO_OUT_H   0x06
#define M5IOE1_REG_GPIO_IN_L    0x07
#define M5IOE1_REG_GPIO_IN_H    0x08
#define M5IOE1_REG_GPIO_DRV_L   0x13
#define M5IOE1_REG_GPIO_DRV_H   0x14
#define M5IOE1_REG_PWM3_DUTY_L  0x1F  // PWM_CH3 -> PYG11 (TFT_BL_EN)
#define M5IOE1_REG_PWM3_DUTY_H  0x20
#define M5IOE1_REG_I2C_CFG      0x23  // [5] WAKE | [4] SPD | [3:0] SLEEP
#define M5IOE1_REG_PWM_FREQ_L   0x25
#define M5IOE1_REG_PWM_FREQ_H   0x26

// M5IOE1 0-based pin indices (M5IOE1_PIN_1 = 0 .. M5IOE1_PIN_12 = 11)
#define IOE_PIN_TFT_RST         0   // PYG1
#define IOE_PIN_CHG_STA         2   // PYG3
#define IOE_PIN_BOOST_EN        3   // PYG4 (SY7088DGC 5V boost for PORT.CHAIN)
#define IOE_PIN_CODEC_PWR       4   // PYG5
#define IOE_PIN_TFT_BL          10  // PYG11 (PWM_CH3)
#define IOE_PIN_TFT_PWR         11  // PYG12

// ---- M5Chain UART Protocol ----
#define CHAIN_HEAD_H            0xAA
#define CHAIN_HEAD_L            0x55
#define CHAIN_END_H             0x55
#define CHAIN_END_L             0xAA
#define CHAIN_CMD_ENUM          0xFE
#define CHAIN_CMD_GET_TYPE      0xFB
#define CHAIN_CMD_JOY_MAP_INT8  0x35
#define CHAIN_CMD_BTN_STATUS    0xE1
#define CHAIN_CMD_ANGLE_8ADC    0x31
#define CHAIN_TYPE_ANGLE        0x0002
#define CHAIN_TYPE_JOYSTICK     0x0004
#define CHAIN_JOY_DEADZONE      45

#define M5_I2C_DELAY_US         500
#define M5_I2C_RETRIES          3
#define M5_I2C_RETRY_DELAY_MS   50    // Same as M5IOE1_I2C_RETRY_DELAY_MS
#define M5IOE1_BOOT_TIMEOUT_MS  2000  // Same as M5GFX pmic_ops::ioe1_boot_timeout_ms

static bool board_initialized = false;
static uint8_t ioe_addr = M5IOE1_DEFAULT_ADDR;
static bool ioe_present = false;
static bool ioe_cfg_error = false;
static char diag_summary[120] = "M5IOE1 status unknown";

// FreeRTOS runs at 100 Hz here: pdMS_TO_TICKS(5) is 0, so always wait at least one tick.
static void m5_delay_ms(int ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}
static bool chain_task_started = false;
static volatile uint32_t chain_keys_state = 0;

// ---- I2C Helpers with 500us pacing & 50ms retries (matching M5PM1 / M5IOE1 official drivers) ----
static bool m5_i2c_write_bytes(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len)
{
    for (int attempt = 0; attempt < M5_I2C_RETRIES; attempt++)
    {
        if (rg_i2c_write(addr, reg, data, len))
        {
            esp_rom_delay_us(M5_I2C_DELAY_US);
            return true;
        }
        m5_delay_ms(M5_I2C_RETRY_DELAY_MS);
    }
    return false;
}

static bool m5_i2c_write_byte(uint8_t addr, uint8_t reg, uint8_t value)
{
    return m5_i2c_write_bytes(addr, reg, &value, 1);
}

static bool m5_i2c_read_bytes(uint8_t addr, uint8_t reg, uint8_t *data, size_t len)
{
    for (int attempt = 0; attempt < M5_I2C_RETRIES; attempt++)
    {
        if (rg_i2c_read(addr, reg, data, len))
        {
            esp_rom_delay_us(M5_I2C_DELAY_US);
            return true;
        }
        m5_delay_ms(M5_I2C_RETRY_DELAY_MS);
    }
    return false;
}

static int m5_i2c_read_byte(uint8_t addr, uint8_t reg)
{
    uint8_t val = 0;
    return m5_i2c_read_bytes(addr, reg, &val, 1) ? val : -1;
}

static void i2c_update_bits(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t value)
{
    int cur = m5_i2c_read_byte(addr, reg);
    if (cur < 0)
    {
        // Never write back a guess: assuming 0 would clear the other pins of the same
        // register (LCD reset shares a register with codec power) or PM1 rail enables.
        RG_LOGW("I2C read failed (addr=0x%02X reg=0x%02X), register left unchanged\n", addr, reg);
        if (addr == ioe_addr)
            ioe_cfg_error = true;
        return;
    }
    uint8_t next = ((uint8_t)cur & ~mask) | (value & mask);
    if (!m5_i2c_write_byte(addr, reg, next) && addr == ioe_addr)
        ioe_cfg_error = true;
}

static void ioe_set_pin_reg(uint8_t reg_l, uint8_t reg_h, int pin, bool set)
{
    if (!ioe_present)
        return;
    uint8_t reg = (pin < 8) ? reg_l : reg_h;
    uint8_t bit = 1 << ((pin < 8) ? pin : (pin - 8));
    i2c_update_bits(ioe_addr, reg, bit, set ? bit : 0);
}

static void ioe_pin_output(int pin, bool level)
{
    ioe_set_pin_reg(M5IOE1_REG_GPIO_DRV_L,  M5IOE1_REG_GPIO_DRV_H,  pin, false); // 0 = push-pull
    ioe_set_pin_reg(M5IOE1_REG_GPIO_MODE_L, M5IOE1_REG_GPIO_MODE_H, pin, true);  // 1 = output
    ioe_set_pin_reg(M5IOE1_REG_GPIO_OUT_L,  M5IOE1_REG_GPIO_OUT_H,  pin, level);
}

static void ioe_pin_write(int pin, bool level)
{
    ioe_set_pin_reg(M5IOE1_REG_GPIO_OUT_L, M5IOE1_REG_GPIO_OUT_H, pin, level);
}

static int ioe_pin_read(int pin)
{
    if (!ioe_present)
        return -1;
    uint8_t reg = (pin < 8) ? M5IOE1_REG_GPIO_IN_L : M5IOE1_REG_GPIO_IN_H;
    int val = m5_i2c_read_byte(ioe_addr, reg);
    if (val < 0)
        return -1;
    return (val >> ((pin < 8) ? pin : (pin - 8))) & 1;
}

// ---- Quiet single-shot I2C helpers for probing (no error log on NACK) ----
static esp_err_t m5_i2c_probe(uint8_t addr)
{
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    if (!cmd)
        return ESP_ERR_NO_MEM;
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(50));
    i2c_cmd_link_delete(cmd);
    return err;
}

static bool m5_i2c_quiet_read(uint8_t addr, uint8_t reg, uint8_t *data, size_t len)
{
    esp_err_t err = i2c_master_write_read_device(I2C_NUM_0, addr, &reg, 1, data, len, pdMS_TO_TICKS(50));
    if (err == ESP_OK)
        esp_rom_delay_us(M5_I2C_DELAY_US);
    return err == ESP_OK;
}

// Wake signal as in M5IOE1_I2C_LEGACY_SEND_WAKE: a dummy read of reg 0x00 puts a
// START (SDA falling edge) on the bus. A NACK is expected and ignored.
static void m5_i2c_send_wake(uint8_t addr)
{
    uint8_t dummy;
    m5_i2c_quiet_read(addr, 0x00, &dummy, 1);
}

static void m5_i2c_scan_bus(const char *when)
{
    char found[128] = {0};
    int pos = 0, timeouts = 0;
    for (uint8_t addr = 0x08; addr <= 0x77; addr++)
    {
        esp_err_t err = m5_i2c_probe(addr);
        if (err == ESP_OK)
        {
            if (pos < (int)sizeof(found) - 6)
                pos += snprintf(found + pos, sizeof(found) - pos, " 0x%02X", addr);
            esp_rom_delay_us(M5_I2C_DELAY_US);
        }
        else if (err == ESP_ERR_TIMEOUT && ++timeouts >= 4)
            break; // Bus stuck, don't stall the boot
    }
    RG_LOGI("M5IOE1 diag: I2C scan %s @ 100kHz (SDA=%d SCL=%d, t=%dms):%s%s\n", when,
            RG_GPIO_I2C_SDA, RG_GPIO_I2C_SCL, (int)(rg_system_timer() / 1000),
            pos ? found : " (none)", timeouts ? " [bus timeouts]" : "");
}

static int m5_reg_or_ff(uint8_t addr, uint8_t reg)
{
    return m5_i2c_read_byte(addr, reg) & 0xFF;
}

static int pm1_read_mv(uint8_t reg)
{
    uint8_t b[2];
    return m5_i2c_read_bytes(M5PM1_ADDR, reg, b, 2) ? (b[0] | (b[1] << 8)) : -1;
}

static void pm1_log_state(const char *when)
{
    int pwr = m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_PWR_CFG);
    RG_LOGI("M5IOE1 diag: M5PM1 %s PWR_CFG=0x%02X (CHG=%d DCDC_L2=%d LDO_L1=%d BOOST=%d LED=%d) SRC=0x%02X WAKE=0x%02X HOLD=0x%02X I2C_CFG=0x%02X WDT=0x%02X\n",
            when, pwr, pwr & 1, (pwr >> 1) & 1, (pwr >> 2) & 1, (pwr >> 3) & 1, (pwr >> 4) & 1,
            m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_PWR_SRC), m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_WAKE_SRC),
            m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_HOLD_CFG), m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_I2C_CFG),
            m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_WDT_CNT));
    RG_LOGI("M5IOE1 diag: M5PM1 %s VBAT=%dmV VIN=%dmV 5VINOUT=%dmV GPIO_IN=0x%02X\n", when,
            pm1_read_mv(M5PM1_REG_VBAT_L), pm1_read_mv(M5PM1_REG_VIN_L), pm1_read_mv(M5PM1_REG_5VINOUT_L),
            m5_reg_or_ff(M5PM1_ADDR, M5PM1_REG_GPIO_IN));
}

// Same check as M5IOE1::_initDevice(): UID and REV must both be readable.
static bool ioe_identify(uint8_t addr, uint8_t id[3])
{
    return m5_i2c_quiet_read(addr, M5IOE1_REG_UID_L, id, 2) &&
           m5_i2c_quiet_read(addr, M5IOE1_REG_REV, id + 2, 1);
}

// Alternate addresses and REV rules from the official M5IOE1 driver.
// Returns the first valid alternate address, or 0.
static uint8_t ioe_find_alternate(uint8_t id[3], bool verbose)
{
    static const uint8_t alts[] = {0x6F, 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x50};
    uint8_t chosen = 0;
    int acks = 0;
    for (size_t i = 0; i < sizeof(alts); i++)
    {
        uint8_t a = alts[i], tmp[3];
        if (m5_i2c_probe(a) != ESP_OK)
            continue;
        acks++;
        bool ok = ioe_identify(a, tmp);
        bool valid = ok && tmp[2] == (a == 0x50 ? 'W' : 'A');
        if (verbose || valid)
            RG_LOGW("M5IOE1 alternate address 0x%02X ACKed, REV=0x%02X (%s)\n", a, ok ? tmp[2] : 0xFF,
                    valid ? "accepted" : "ignored");
        if (valid && !chosen)
        {
            chosen = a;
            memcpy(id, tmp, 3);
        }
    }
    if (verbose && !acks)
        RG_LOGI("M5IOE1 alternate addresses 0x50, 0x6F-0x76: no ACK\n");
    return chosen;
}

// After a cold power-on the M5IOE1 answers hundreds of ms after the other devices
// (M5GFX: about 700 ms after app start). Wait for it before touching any rail.
static bool ioe_wake_and_detect(void)
{
    uint8_t id[3] = {0};
    uint8_t found = 0;
    int64_t start = rg_system_timer();
    int waited = 0, attempt = 0, backoff = 50;

    while (true)
    {
        attempt++;
        m5_i2c_send_wake(M5IOE1_DEFAULT_ADDR);
        m5_delay_ms(10);
        if (ioe_identify(M5IOE1_DEFAULT_ADDR, id))
        {
            found = M5IOE1_DEFAULT_ADDR;
            break;
        }
        waited = (int)((rg_system_timer() - start) / 1000);
        bool last = waited >= M5IOE1_BOOT_TIMEOUT_MS;
        if (waited >= 800 || last)
        {
            m5_i2c_send_wake(0x6F);
            m5_delay_ms(10);
            found = ioe_find_alternate(id, last);
            if (found || last)
                break;
        }
        if (attempt == 1 || attempt % 5 == 0)
            RG_LOGI("M5IOE1 not ready at 0x4F (attempt %d, waited %dms)\n", attempt, waited);
        m5_delay_ms(backoff);
        if (backoff < 200)
            backoff *= 2;
    }
    waited = (int)((rg_system_timer() - start) / 1000);
    int now = (int)(rg_system_timer() / 1000);

    if (!found)
    {
        snprintf(diag_summary, sizeof(diag_summary),
                 "M5IOE1 ABSENT after wake - likely hardware/power (waited %dms, %d tries)", waited, attempt);
        RG_LOGE("%s\n", diag_summary);
        return false;
    }

    ioe_addr = found;
    ioe_present = true;
    snprintf(diag_summary, sizeof(diag_summary),
             "M5IOE1 OK at 0x%02X (UID=0x%04X REV=0x%02X, waited %dms, t=%dms, rst=%d)",
             found, id[0] | (id[1] << 8), id[2], waited, now, (int)esp_reset_reason());
    RG_LOGI("%s\n", diag_summary);

    // Disable I2C idle sleep, 100 kHz, falling-edge wake (M5GFX / M5Unified do the same).
    int cfg = m5_reg_or_ff(ioe_addr, M5IOE1_REG_I2C_CFG);
    m5_i2c_write_byte(ioe_addr, M5IOE1_REG_I2C_CFG, 0x00);
    m5_delay_ms(10);
    RG_LOGI("M5IOE1 I2C_CFG 0x%02X -> 0x%02X (auto-sleep off)\n", cfg, m5_reg_or_ff(ioe_addr, M5IOE1_REG_I2C_CFG));
    return true;
}

void m5_chain_captain_set_backlight(float level_0_to_1)
{
    if (!board_initialized || !ioe_present)
        return;
    if (level_0_to_1 < 0.0f) level_0_to_1 = 0.0f;
    if (level_0_to_1 > 1.0f) level_0_to_1 = 1.0f;

    uint16_t duty12 = (uint16_t)(level_0_to_1 * 4095.0f);
    bool enable = (duty12 > 0);
    uint8_t buf[2] = {
        (uint8_t)(duty12 & 0xFF),
        (uint8_t)((enable ? 0x80 : 0x00) | ((duty12 >> 8) & 0x0F)),
    };
    m5_i2c_write_bytes(ioe_addr, M5IOE1_REG_PWM3_DUTY_L, buf, 2);
    if (enable)
        ioe_set_pin_reg(M5IOE1_REG_GPIO_MODE_L, M5IOE1_REG_GPIO_MODE_H, IOE_PIN_TFT_BL, true);
}

static void aw8737a_set_mode(int pulses)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << M5_AW8737A_PA_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);

    gpio_set_level(M5_AW8737A_PA_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(2));

    for (int i = 0; i < pulses; i++)
    {
        gpio_set_level(M5_AW8737A_PA_GPIO, 1);
        esp_rom_delay_us(5);
        if (i < pulses - 1)
        {
            gpio_set_level(M5_AW8737A_PA_GPIO, 0);
            esp_rom_delay_us(5);
        }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
}

void m5_chain_captain_audio_enable(void)
{
    static const uint8_t es8311_init_regs[][2] = {
        {0x00, 0x80}, // RESET / CSM POWER ON
        {0x01, 0xB5}, // CLOCK_MANAGER / MCLK = BCLK
        {0x02, 0x18}, // CLOCK_MANAGER / MULT_PRE = 3
        {0x0D, 0x01}, // SYSTEM / Power up analog circuitry
        {0x12, 0x00}, // SYSTEM / Power-up DAC
        {0x13, 0x10}, // SYSTEM / Enable output to HP drive
        {0x32, 0xBF}, // DAC / Volume 0 dB
        {0x37, 0x08}, // DAC / Bypass DAC equalizer
    };

    if (!ioe_present)
        RG_LOGW("M5IOE1 late check at audio init: 0x4F %s\n",
                m5_i2c_probe(M5IOE1_DEFAULT_ADDR) == ESP_OK ? "now ACKs (too late for LCD)" : "still absent");

    int failed = 0;
    for (size_t i = 0; i < sizeof(es8311_init_regs) / sizeof(es8311_init_regs[0]); i++)
    {
        if (!m5_i2c_write_byte(ES8311_ADDR, es8311_init_regs[i][0], es8311_init_regs[i][1]))
            failed++;
    }
    aw8737a_set_mode(4);
    RG_LOGI("M5IOE1 diag: ES8311 + AW8737A audio init done, %d failed writes.\n", failed);
}

// Enable 5V boost rail (PYG4), LCD power (PYG12), reset (PYG1), backlight (PYG11), codec power (PYG5)
static bool ioe_enable_rails(void)
{
    ioe_cfg_error = false;
    ioe_pin_output(IOE_PIN_BOOST_EN, true);
    ioe_pin_output(IOE_PIN_TFT_PWR, true);

    ioe_pin_output(IOE_PIN_TFT_RST, false);
    m5_delay_ms(10);
    ioe_pin_write(IOE_PIN_TFT_RST, true);
    m5_delay_ms(20);

    // Backlight PWM on PYG11 (PWM_CH3 @ 1000 Hz, 2-byte burst write matching M5IOE1.cpp)
    ioe_pin_output(IOE_PIN_TFT_BL, true);
    uint8_t pwm_freq[2] = { 1000 & 0xFF, (1000 >> 8) & 0xFF };
    if (!m5_i2c_write_bytes(ioe_addr, M5IOE1_REG_PWM_FREQ_L, pwm_freq, 2))
        ioe_cfg_error = true;

    // Codec power
    ioe_pin_output(IOE_PIN_CODEC_PWR, true);
    vTaskDelay(pdMS_TO_TICKS(100));

    // Read back MODE_L, MODE_H, OUT_L, OUT_H
    uint8_t r[4] = {0};
    const uint8_t lo = (1 << IOE_PIN_TFT_RST) | (1 << IOE_PIN_BOOST_EN) | (1 << IOE_PIN_CODEC_PWR);
    const uint8_t hi = 1 << (IOE_PIN_TFT_PWR - 8); // Backlight pin is PWM, not checked
    bool ok = m5_i2c_read_bytes(ioe_addr, M5IOE1_REG_GPIO_MODE_L, r, 2) &&
              m5_i2c_read_bytes(ioe_addr, M5IOE1_REG_GPIO_OUT_L, r + 2, 2) && !ioe_cfg_error &&
              (r[0] & lo) == lo && (r[1] & hi) == hi && (r[2] & lo) == lo && (r[3] & hi) == hi;
    RG_LOGI("M5IOE1 rails %s: MODE=0x%02X%02X OUT=0x%02X%02X\n", ok ? "verified" : "NOT verified",
            r[1], r[0], r[3], r[2]);
    return ok;
}

void m5_chain_captain_board_init(void)
{
    if (board_initialized)
        return;

    RG_LOGI("M5IOE1 diag: firmware v1.0.1-rc1, reset reason %d\n", (int)esp_reset_reason());
    rg_i2c_init();
    vTaskDelay(pdMS_TO_TICKS(20));

    // Expected: RTC 0x32, IMU 0x68, M5PM1 0x6E, M5IOE1 0x4F. ES8311 0x18 only after PYG5 is on.
    m5_i2c_scan_bus("before wake");

    // 1. M5PM1 (0x6E): wake it and apply the M5GFX chaincaptain_power_on preamble.
    m5_i2c_send_wake(M5PM1_ADDR);
    m5_delay_ms(10);
    int pm1_id = m5_i2c_read_byte(M5PM1_ADDR, M5PM1_REG_DEVICE_ID);
    RG_LOGI("M5PM1 ID=0x%02X\n", pm1_id & 0xFF);
    if (pm1_id >= 0)
    {
        pm1_log_state("before");
        m5_i2c_write_byte(M5PM1_ADDR, M5PM1_REG_I2C_CFG, 0x00); // No I2C idle sleep, 100 kHz
        m5_i2c_write_byte(M5PM1_ADDR, M5PM1_REG_WDT_CNT, 0x00); // No watchdog
        // The M5IOE1 shares the 3V3_L2 (DCDC) rail with the ESP32-S3; there is no separate
        // enable or reset line. Only set the bit if it somehow reads back as off.
        int pwr = m5_i2c_read_byte(M5PM1_ADDR, M5PM1_REG_PWR_CFG);
        if (pwr >= 0 && !(pwr & M5PM1_PWR_DCDC_EN))
        {
            RG_LOGW("M5IOE1 diag: M5PM1 DCDC (3V3_L2) bit off, enabling it\n");
            m5_i2c_write_byte(M5PM1_ADDR, M5PM1_REG_PWR_CFG, pwr | M5PM1_PWR_DCDC_EN);
            m5_delay_ms(50);
        }
    }

    // 2. M5IOE1: wake and wait for it to finish booting.
    bool ioe_ok = ioe_wake_and_detect();
    m5_i2c_scan_bus("after wake");

    // 3. M5IOE1 rails, retried as a whole if the readback doesn't match.
    if (ioe_ok)
    {
        bool rails_ok = false;
        for (int i = 0; i < 3 && !rails_ok; i++)
        {
            if (i > 0)
                m5_delay_ms(100);
            rails_ok = ioe_enable_rails();
        }
        if (!rails_ok)
        {
            size_t n = strlen(diag_summary);
            snprintf(diag_summary + n, sizeof(diag_summary) - n, " RAILS?");
        }
    }

    // 4. M5PM1: enable boost, battery charging, and PORT.CHAIN 5V output (GPIO3).
    //    Done after the IOE1 boost rail, as in the official docs and factory firmware.
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_PWR_CFG, M5PM1_PWR_BOOST_EN | M5PM1_PWR_CHG_EN,
                    M5PM1_PWR_BOOST_EN | M5PM1_PWR_CHG_EN);
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_GPIO_FUNC0, (0x3 << (M5PM1_PIN_CHAIN5V_EN * 2)), 0);
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_GPIO_PUPD0, (0x3 << (M5PM1_PIN_CHAIN5V_EN * 2)), 0);
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_GPIO_DRV,   (1 << M5PM1_PIN_CHAIN5V_EN), 0);
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_GPIO_MODE,  (1 << M5PM1_PIN_CHAIN5V_EN), (1 << M5PM1_PIN_CHAIN5V_EN));
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_GPIO_OUT,   (1 << M5PM1_PIN_CHAIN5V_EN), (1 << M5PM1_PIN_CHAIN5V_EN));
    RG_LOGI("M5PM1 GPIO readback: MODE=0x%02X OUT=0x%02X DRV=0x%02X FUNC0=0x%02X\n",
            m5_i2c_read_byte(M5PM1_ADDR, M5PM1_REG_GPIO_MODE) & 0xFF,
            m5_i2c_read_byte(M5PM1_ADDR, M5PM1_REG_GPIO_OUT) & 0xFF,
            m5_i2c_read_byte(M5PM1_ADDR, M5PM1_REG_GPIO_DRV) & 0xFF,
            m5_i2c_read_byte(M5PM1_ADDR, M5PM1_REG_GPIO_FUNC0) & 0xFF);
    if (pm1_id >= 0)
        pm1_log_state("after");

    board_initialized = true;
    m5_chain_captain_set_backlight(0.85f);
    m5_i2c_scan_bus("after init");
    RG_LOGI("M5Stack Chain Captain power rails (M5PM1 + M5IOE1) initialized.\n");
}

bool m5_chain_captain_read_battery(rg_battery_t *out)
{
    if (!board_initialized)
        return false;

    // Repeat the verdict for the first minute, in case the serial capture missed the boot.
    static int64_t next_diag = 5000000;
    int64_t now = rg_system_timer();
    if (now >= next_diag && now < 60000000)
    {
        next_diag = now + 10000000;
        RG_LOGI("%s\n", diag_summary);
    }

    uint8_t buf[2] = {0};
    if (!m5_i2c_read_bytes(M5PM1_ADDR, M5PM1_REG_VBAT_L, buf, 2))
        return false;

    uint16_t mv = (uint16_t)buf[0] | ((uint16_t)buf[1] << 8);
    int chg = ioe_pin_read(IOE_PIN_CHG_STA);

    if (out)
    {
        float pct = RG_BATTERY_CALC_PERCENT((float)mv);
        *out = (rg_battery_t){
            .level = RG_MAX(0.f, RG_MIN(100.f, pct)),
            .volts = RG_BATTERY_CALC_VOLTAGE((float)mv),
            .present = (mv > 1000),
            .charging = (chg == 0),
        };
    }
    return true;
}

void m5_chain_captain_storage_first_boot(void)
{
    if (!rg_storage_ready())
        return;

    static const char *dirs[] = {
        RG_STORAGE_ROOT "/retro-go",
        RG_STORAGE_ROOT "/retro-go/config",
        RG_STORAGE_ROOT "/roms",
        RG_STORAGE_ROOT "/roms/nes",
        RG_STORAGE_ROOT "/roms/gb",
        RG_STORAGE_ROOT "/roms/gbc",
        RG_STORAGE_ROOT "/roms/sms",
        RG_STORAGE_ROOT "/roms/gg",
        RG_STORAGE_ROOT "/roms/pce",
        RG_STORAGE_ROOT "/roms/gw",
        RG_STORAGE_ROOT "/roms/doom",
    };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
    {
        mkdir(dirs[i], 0777);
    }

    const char *wifi_cfg_path = RG_STORAGE_ROOT "/retro-go/config/wifi.json";
    struct stat st;
    if (stat(wifi_cfg_path, &st) != 0)
    {
        FILE *f = fopen(wifi_cfg_path, "w");
        if (f)
        {
            fputs("{\n"
                  "  \"ssid0\": \"RetroGo-Captain\",\n"
                  "  \"password0\": \"retrogo123\",\n"
                  "  \"mode0\": 1\n"
                  "}\n", f);
            fclose(f);
            RG_LOGI("Created default SoftAP wifi.json (SSID: RetroGo-Captain / retrogo123)\n");
        }
    }
}

// ---- M5Chain UART1 Protocol Implementation ----
static uint8_t chain_crc8(const uint8_t *buf, size_t size)
{
    uint8_t sum = 0;
    for (size_t i = 4; i < size - 3; i++)
        sum += buf[i];
    return sum;
}

static int chain_transact(uint8_t id, uint8_t cmd, const uint8_t *tx_data, uint16_t tx_len,
                          uint8_t *rx_data, uint16_t rx_max, int timeout_ms)
{
    uint8_t tx_buf[32];
    if (tx_len + 9 > sizeof(tx_buf))
        return -1;

    uint16_t cmd_size = 3 + tx_len;
    size_t pkt_len = tx_len + 9;
    tx_buf[0] = CHAIN_HEAD_H;
    tx_buf[1] = CHAIN_HEAD_L;
    tx_buf[2] = cmd_size & 0xFF;
    tx_buf[3] = (cmd_size >> 8) & 0xFF;
    tx_buf[4] = id;
    tx_buf[5] = cmd;
    if (tx_len > 0 && tx_data)
        memcpy(tx_buf + 6, tx_data, tx_len);
    tx_buf[pkt_len - 3] = chain_crc8(tx_buf, pkt_len);
    tx_buf[pkt_len - 2] = CHAIN_END_H;
    tx_buf[pkt_len - 1] = CHAIN_END_L;

    uart_flush_input(M5_CHAIN_UART_NUM);
    uart_write_bytes(M5_CHAIN_UART_NUM, (const char *)tx_buf, pkt_len);

    uint8_t rx_buf[64];
    int rx_total = 0;
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);

    while (xTaskGetTickCount() < deadline && rx_total < (int)sizeof(rx_buf))
    {
        int n = uart_read_bytes(M5_CHAIN_UART_NUM, rx_buf + rx_total, sizeof(rx_buf) - rx_total, pdMS_TO_TICKS(5));
        if (n > 0)
        {
            rx_total += n;
            for (int i = 0; i <= rx_total - 9; i++)
            {
                if (rx_buf[i] != CHAIN_HEAD_H || rx_buf[i + 1] != CHAIN_HEAD_L)
                    continue;
                uint16_t plen = ((uint16_t)rx_buf[i + 3] << 8) | rx_buf[i + 2];
                int full_len = (int)plen + 6;
                if (full_len < 9 || i + full_len > rx_total)
                    continue;
                if (rx_buf[i + full_len - 2] != CHAIN_END_H || rx_buf[i + full_len - 1] != CHAIN_END_L)
                    continue;
                if (chain_crc8(rx_buf + i, full_len) != rx_buf[i + full_len - 3])
                    continue;
                if (rx_buf[i + 4] == id && rx_buf[i + 5] == cmd)
                {
                    int payload_len = full_len - 9;
                    if (rx_data && payload_len > 0)
                    {
                        int copy_len = (payload_len < rx_max) ? payload_len : rx_max;
                        memcpy(rx_data, rx_buf + i + 6, copy_len);
                    }
                    return payload_len;
                }
            }
        }
    }
    return -1;
}

static void chain_input_task(void *arg)
{
    uint8_t joystick_id = 0;
    uint8_t angle_id = 0;
    int fail_count = 0;
    int loop_cnt = 0;
    int last_angle = -100;
    TickType_t last_enum = 0;

    vTaskDelay(pdMS_TO_TICKS(250));

    while (1)
    {
        if (joystick_id == 0 && (xTaskGetTickCount() - last_enum >= pdMS_TO_TICKS(2000) || last_enum == 0))
        {
            last_enum = xTaskGetTickCount();
            uint8_t zero = 0x00;
            uint8_t resp[4] = {0};
            if (chain_transact(0xFF, CHAIN_CMD_ENUM, &zero, 1, resp, sizeof(resp), 80) >= 1)
            {
                uint8_t num = resp[0];
                if (num > 16) num = 16;
                for (uint8_t id = 1; id <= num; id++)
                {
                    uint8_t tresp[4] = {0};
                    if (chain_transact(id, CHAIN_CMD_GET_TYPE, NULL, 0, tresp, sizeof(tresp), 50) >= 2)
                    {
                        uint16_t dtype = (uint16_t)tresp[0] | ((uint16_t)tresp[1] << 8);
                        if (dtype == CHAIN_TYPE_JOYSTICK)
                        {
                            joystick_id = id;
                            RG_LOGI("Chain Joystick (U205) detected at ID %u\n", id);
                        }
                        else if (dtype == CHAIN_TYPE_ANGLE)
                        {
                            angle_id = id;
                            RG_LOGI("Chain Angle (U208) detected at ID %u\n", id);
                        }
                    }
                }
            }
        }

        if (joystick_id > 0)
        {
            uint32_t keys = 0;
            uint8_t xy[4] = {0};
            if (chain_transact(joystick_id, CHAIN_CMD_JOY_MAP_INT8, NULL, 0, xy, sizeof(xy), 30) >= 2)
            {
                int8_t x = (int8_t)xy[0];
                int8_t y = (int8_t)xy[1];
                if (x < -CHAIN_JOY_DEADZONE)      keys |= RG_KEY_LEFT;
                else if (x > CHAIN_JOY_DEADZONE)  keys |= RG_KEY_RIGHT;
                if (y < -CHAIN_JOY_DEADZONE)      keys |= RG_KEY_UP;
                else if (y > CHAIN_JOY_DEADZONE)  keys |= RG_KEY_DOWN;
                fail_count = 0;
            }
            else
            {
                fail_count++;
            }

            uint8_t btn[2] = {0};
            if (chain_transact(joystick_id, CHAIN_CMD_BTN_STATUS, NULL, 0, btn, sizeof(btn), 30) >= 1)
            {
                if (btn[0] != 0)
                    keys |= RG_KEY_SELECT;
            }

            chain_keys_state = keys;

            if (fail_count >= 15)
            {
                RG_LOGW("Chain Joystick lost, will re-enumerate...\n");
                joystick_id = 0;
                angle_id = 0;
                chain_keys_state = 0;
                fail_count = 0;
            }
        }

        if (angle_id > 0 && (++loop_cnt % 5 == 0))
        {
            uint8_t aval[2] = {0};
            if (chain_transact(angle_id, CHAIN_CMD_ANGLE_8ADC, NULL, 0, aval, sizeof(aval), 30) >= 1)
            {
                int v = aval[0];
                if (last_angle < 0)
                {
                    last_angle = v;
                }
                else if (abs(v - last_angle) >= 6)
                {
                    last_angle = v;
                    int vol = (v * 100) / 255;
                    rg_audio_set_volume(vol);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(16));
    }
}

void m5_chain_captain_input_init(void)
{
    if (chain_task_started)
        return;

    const uart_config_t uart_cfg = {
        .baud_rate = M5_CHAIN_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_driver_install(M5_CHAIN_UART_NUM, 512, 256, 0, NULL, 0);
    uart_param_config(M5_CHAIN_UART_NUM, &uart_cfg);
    uart_set_pin(M5_CHAIN_UART_NUM, M5_CHAIN_UART_TX, M5_CHAIN_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

    chain_task_started = true;
    xTaskCreatePinnedToCore(chain_input_task, "m5_chain", 3072, NULL, 5, NULL, 0);
    RG_LOGI("M5Chain UART1 initialized (TX:%d RX:%d @ %d).\n", M5_CHAIN_UART_TX, M5_CHAIN_UART_RX, M5_CHAIN_UART_BAUD);
}

uint32_t m5_chain_captain_read_chain_keys(void)
{
    return chain_keys_state;
}

void m5_chain_captain_power_off(void)
{
    RG_LOGI("M5Stack Chain Captain powering off via M5PM1...\n");

    // Re-init I2C in case shutdown_cleanup() already called rg_i2c_deinit()
    rg_i2c_init();
    board_initialized = true;

    // 1. Mute / disable AW8737A speaker amplifier
    gpio_set_level(M5_AW8737A_PA_GPIO, 0);

    // 2. Turn off LCD backlight (PWM3 = 0) and cut LCD 3.3V power + codec power
    m5_chain_captain_set_backlight(0.0f);
    ioe_pin_write(IOE_PIN_TFT_BL, false);
    ioe_pin_write(IOE_PIN_TFT_PWR, false);
    ioe_pin_write(IOE_PIN_CODEC_PWR, false);

    // 3. Cut PORT.CHAIN 5V (M5PM1 GPIO3 low + M5IOE1 PYG4 BOOST_EN low + M5PM1 BOOST_EN off, keep CHG_EN on)
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_GPIO_OUT, (1 << M5PM1_PIN_CHAIN5V_EN), 0);
    ioe_pin_write(IOE_PIN_BOOST_EN, false);
    i2c_update_bits(M5PM1_ADDR, M5PM1_REG_PWR_CFG, M5PM1_PWR_BOOST_EN, 0);

    // 4. Clear M5PM1 hold config so no rails/GPIOs stay latched on shutdown
    m5_i2c_write_byte(M5PM1_ADDR, M5PM1_REG_HOLD_CFG, 0x00);

    // 5. Official M5PM1::shutdown() sequence: 120ms settle + write 0xA1 to M5PM1_REG_SYS_CMD (0x0C)
    vTaskDelay(pdMS_TO_TICKS(120));
    m5_i2c_write_byte(M5PM1_ADDR, M5PM1_REG_SYS_CMD, M5PM1_SYS_CMD_OFF);

    // On battery, M5PM1 cuts 3V3_L2 within ~100ms; single short click on red power button wakes it.
    vTaskDelay(pdMS_TO_TICKS(500));

    // If still running (e.g. USB-C VBUS keeps power up), fall back cleanly to ESP32-S3 deep sleep
    // with KEYA (GPIO1, active-low) as ext0 wake source (and red power button single-click still resets/wakes).
    RG_LOGI("Still powered (USB-C); entering deep sleep with KEYA (GPIO1) wake.\n");
    rg_i2c_deinit();
    rtc_gpio_init(GPIO_NUM_1);
    rtc_gpio_set_direction(GPIO_NUM_1, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pullup_en(GPIO_NUM_1);
    rtc_gpio_pulldown_dis(GPIO_NUM_1);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_1, 0);
    esp_deep_sleep_start();
}
