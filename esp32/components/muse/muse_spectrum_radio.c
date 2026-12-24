/*
 * The ESP32-S3's radio as a receiver of raw samples. The Wi-Fi MAC has a debug path that copies the receiver's I and Q to SRAM
 * at 80 MS/s. Espressif documents only which bank of SRAM it may write (SENSITIVE_INTERNAL_SRAM_MAC_DUMP_USAGE). The other
 * registers, their values and the order come from eSpDR (https://github.com/h0m3us3r/eSpDR, 0BSD), which tested them against
 * calibrated signals: docs/RADIO.md there explains them. ESP-IDF powers and calibrates the radio, as for Wi-Fi.
 */
#include "muse_spectrum_radio.h"

#include "esp_log.h"
#include "esp_phy_init.h"
#include "esp_private/phy.h"
#include "esp_private/regi2c_ctrl.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/sensitive_reg.h"
#include "soc/soc.h"
#include "soc/syscon_reg.h"

#include "muse_spectrum.h"

#define GAIN 24                       /* an entry of the vendor's gain table, about 1 dB each */

/* The copying of samples. */
#define DUMP_CTRL_REG 0x60033D5C
#define DUMP_RUN BIT(31)
#define DUMP_RING 0x00024000          /* I and Q at 80 MS/s, round and round in 16,384 words */
#define DUMP_INDEX_REG 0x60033D60     /* where the next goes */
#define DUMP_WORD_REG 0x60033D90
#define DUMP_WORD_IQ 0x000C2040       /* all four bytes of the word, in order */
#define DUMP_CLOCK BIT(6)             /* in SYSTEM_WIFI_CLK_EN_REG: the MAC's */

/* The baseband, its automatic gain and the front end. */
#define BB_REG 0x6002600C
#define BB_ON BIT(1)
#define BB_WIDTH 0xC
#define BB_WIDTH_40 0x4
#define BB_MAC BIT(28)
#define AGC_CTRL_REG 0x6001C01C
#define AGC_GAIN_REG 0x6001C02C
#define AGC_OFF_REG 0x6001C034
#define AGC_OFF BIT(7)
#define AGC_RX_REG 0x6001C080
#define AGC_RX_FORCE BIT(0)
#define AGC_FORCES 0xC1
#define FE_WIDTH_REG 0x60006100
#define FE_WIDTH 0x3F0000
#define FE_WIDTH_40 0x120000

/* The internal bus to the analog stages. */
#define PBUS_REG 0x60006104
#define PBUS_OURS BIT(0)
#define PBUS_WRITE BIT(1)
#define PBUS_MODE_REG 0x6000610C
#define PBUS_AUTO BIT(27)
#define PBUS_STATUS_REG 0x60006110
#define PBUS_BUSY BIT(31)
#define PBUS_RX_FORCE 0xC000
#define PBUS_FORCES 0xCF00
#define PBUS_BB_GAIN_REG 0x60006118
#define PBUS_RF_GAIN_REG 0x6000611C

/* The tuner, and the filter before the converter, behind the analog I2C. */
#define PLL_OWNER_REG 0x6000E0C4
#define PLL_OURS BIT(25)
#define PLL 0x62
#define PLL_WORD 0x63
#define PLL_CLOCKS 0x65
#define PLL_5_6 0x10                  /* of the frequency below, for lower bands */
#define FILTER 0x67
#define CAPACITORS 512

enum { RING = 16384, BANK = (MUSE_SPECTRUM_RAM - 0x3FCB0000) / MUSE_SPECTRUM_RAM_BYTES };
_Static_assert(MUSE_SPECTRUM_SAMPLES < RING, "one lap");

static const char *TAG = "spectrum";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static void set_bits(uint32_t reg, uint32_t mask, uint32_t value) { REG_WRITE(reg, (REG_READ(reg) & ~mask) | value); }

static uint8_t analog_read(uint8_t block, uint8_t reg) { return regi2c_ctrl_read_reg(block, 1, reg); }
static void analog_write(uint8_t block, uint8_t reg, uint8_t value) { regi2c_ctrl_write_reg(block, 1, reg, value); }

static void analog_bits(uint8_t block, uint8_t reg, uint8_t mask, uint8_t value)
{
    analog_write(block, reg, (analog_read(block, reg) & ~mask) | (value & mask));
}

static void set_capacitor(int capacitor)
{
    analog_write(PLL, 1, capacitor);
    analog_bits(PLL, 2, 0x10, capacitor >> 8 << 4);
}

/* The oscillator follows the crystal only with some of its capacitors: the middle of the longest run of them leaves the most
 * room as the chip warms up. */
static bool tune(void)
{
    const uint32_t word = (MUSE_SPECTRUM_CENTRE_KHZ - 960000) * 65536LL / 30000;
    analog_bits(PLL_CLOCKS, 0, PLL_5_6, 0);
    REG_SET_BIT(PLL_OWNER_REG, PLL_OURS);
    analog_bits(PLL, 11, 0x40, 0);
    analog_write(PLL_WORD, 0, 0x07);
    analog_write(PLL_WORD, 3, word >> 16);
    analog_write(PLL_WORD, 4, word >> 8 & 255);
    analog_write(PLL_WORD, 5, word & 255);
    analog_write(PLL_WORD, 0, 0x17);

    analog_bits(PLL, 0, 0x40, 0x40);
    analog_bits(PLL, 0, 0x20, 0);
    analog_bits(PLL, 0, 0x20, 0x20);
    analog_bits(PLL, 0, 0x40, 0);
    bool ready = false;
    for (int i = 0; i < 100 && !ready; i++) {
        esp_rom_delay_us(20);
        ready = analog_read(PLL, 7) & 2;
    }
    if (!ready) return false;
    esp_rom_delay_us(5);

    analog_bits(PLL, 11, 0x40, 0x40);
    int length = 0, most = 0, last = 0;
    for (int i = 0; i < CAPACITORS; i++) {
        set_capacitor(i);
        esp_rom_delay_us(20);
        length = analog_read(PLL, 12) & 0xC ? 0 : length + 1;
        if (length > most) most = length, last = i;
    }
    ESP_LOGI(TAG, "tuner: capacitors %d to %d", last - most + 1, last);
    set_capacitor(last - most / 2);
    return most > 0;
}

static bool bus_write(unsigned block, unsigned index, unsigned value)
{
    REG_WRITE(PBUS_REG, (REG_READ(PBUS_REG) & 0xFFFE0001) | value << 6 | block << 2 | index << 15 | PBUS_WRITE);
    bool busy = true;
    for (int i = 0; i < 100 && busy; i++) {
        esp_rom_delay_us(1);
        busy = REG_READ(PBUS_STATUS_REG) & PBUS_BUSY;
    }
    REG_CLR_BIT(PBUS_REG, PBUS_WRITE);
    return !busy;
}

/* The widest filter, and the gain chosen once and held: a level then means the same all the time. */
static bool receive(void)
{
    REG_CLR_BIT(AGC_RX_REG, AGC_FORCES);   /* what the calibration left */
    REG_CLR_BIT(PBUS_STATUS_REG, PBUS_FORCES);
    REG_CLR_BIT(BB_REG, BB_ON);
    set_bits(FE_WIDTH_REG, FE_WIDTH, FE_WIDTH_40);   /* read as the baseband goes on */
    set_bits(BB_REG, BB_WIDTH, BB_WIDTH_40);
    REG_SET_BIT(BB_REG, BB_MAC);
    esp_rom_delay_us(1);
    REG_SET_BIT(BB_REG, BB_ON);
    set_bits(AGC_CTRL_REG, 0xFF0000, 0x7F0000);
    REG_SET_BIT(AGC_OFF_REG, AGC_OFF);
    REG_SET_BIT(AGC_RX_REG, AGC_RX_FORCE);
    set_bits(AGC_GAIN_REG, 0xFF800000, GAIN << 24 | BIT(23));
    REG_SET_BIT(PBUS_STATUS_REG, PBUS_RX_FORCE);
    analog_write(FILTER, 6, 0);
    analog_write(FILTER, 7, 0);
    esp_rom_delay_us(100);

    unsigned bb = REG_READ(PBUS_BB_GAIN_REG) >> 9 & 511, rf = REG_READ(PBUS_RF_GAIN_REG) >> 18 & 511;
    REG_CLR_BIT(PBUS_MODE_REG, PBUS_AUTO);
    REG_SET_BIT(PBUS_REG, PBUS_OURS);
    REG_CLR_BIT(BB_REG, BB_ON);
    return bus_write(4, 1, 0) && bus_write(5, 1, 0) &&   /* both transmitters off */
           bus_write(0, 1, 0x184) && bus_write(1, 1, 0x189) && bus_write(1, 2, rf) && bus_write(0, 1, bb);
}

bool muse_spectrum_radio_start(void)
{
    esp_wifi_bt_power_domain_on();
    esp_phy_enable(PHY_MODEM_WIFI);
    phy_track_pll_deinit();   /* it would retune for Wi-Fi */
    REG_SET_BIT(SYSTEM_WIFI_CLK_EN_REG, DUMP_CLOCK);
    if (!tune() || !receive()) return false;
    REG_WRITE(DUMP_WORD_REG, DUMP_WORD_IQ);
    REG_WRITE(DUMP_CTRL_REG, DUMP_RING);
    vTaskDelay(pdMS_TO_TICKS(3) + 1);   /* settled */
    return true;
}

const uint32_t *muse_spectrum_radio_capture(void)
{
    enum { MARGIN = 400 };   /* samples: 5 us for what is under way at either end */
    portENTER_CRITICAL(&s_lock);   /* a late stop would go on over the start */
    REG_SET_FIELD(SENSITIVE_INTERNAL_SRAM_USAGE_3_REG, SENSITIVE_INTERNAL_SRAM_MAC_DUMP_USAGE, 1 << BANK);
    REG_WRITE(DUMP_CTRL_REG, DUMP_RING | DUMP_RUN);
    esp_rom_delay_us((MUSE_SPECTRUM_SAMPLES + MARGIN) / (MUSE_SPECTRUM_RATE_KHZ / 1000));
    int taken = REG_READ(DUMP_INDEX_REG) & (RING - 1);   /* stopping clears it */
    REG_WRITE(DUMP_CTRL_REG, DUMP_RING);
    esp_rom_delay_us(1);
    REG_SET_FIELD(SENSITIVE_INTERNAL_SRAM_USAGE_3_REG, SENSITIVE_INTERNAL_SRAM_MAC_DUMP_USAGE, 0);
    portEXIT_CRITICAL(&s_lock);
    return taken >= MUSE_SPECTRUM_SAMPLES ? (const uint32_t *)MUSE_SPECTRUM_RAM : NULL;
}
