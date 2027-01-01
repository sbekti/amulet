/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Waveshare ESP32-S3-Touch-AMOLED-2.16: 480x480 CO5300 AMOLED with CST9220
 * touch, ES8311 speaker + ES7210 dual mic, AXP2101 PMU, PCF85063 RTC.
 * KEY3 (GPIO18, active low, board pull-up) is talk; BOOT (GPIO0) is aux.
 * PWR reaches only the PMU, so its key edges are latched over I2C and mapped
 * to power on the charm and talk on the standard profile. Schematic-checked: the PMU IRQ line is not wired to the
 * ESP32 (I2C polling still works), DCDC1=VCC3V3, ALDO1=A3V3 (codecs).
 */

#include "esp_err.h" /* this BSP's display.h uses esp_err_t without including it */

#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_lv_adapter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "muse_audio.h"
#include "muse_audio_dma.h"
#include "muse_board.h"
#include "muse_input.h"
#include "muse_lcd_bands.h"
#include "muse_mem.h"
#include "muse_mic_ring.h"
#include "muse_pmu.h"
#include "muse_qspi_io.h"
#include "muse_settings.h"
#include "muse_state.h"
#include "pcf85063.h"
#include "muse_lvgl_hold.h"

#if CONFIG_MUSE_MOTION_GESTURES
#include "qmi8658_motion.h"

/* The QMI8658 (0x6b) on the shared I2C bus. */
static esp_err_t motion_enable(bool enable)
{
    return muse_qmi8658_enable(bsp_i2c_get_handle(), enable);
}
#endif

static const char *TAG = "board";

#define DRAW_BUF_LINES 120 /* four bands to the screen (muse_lcd_bands.h) */
#define LCD_CHUNK_BYTES (BSP_LCD_H_RES * 8 * 2)

#define KEY_GPIO GPIO_NUM_18 /* KEY3, active low with the board's pull-up */
#define AMP_SETTLE_MS 100    /* the ES8311's output settling after it powers up, before the amp goes on */
#define PMU_KEY_EVERY 2      /* poll the PMU over I2C every 20 ms */

/* The buttons are on the top edge: BOOT, PWR, KEY3 from the left, seen from
 * the front. Icons sit between the edge and the ring, under KEY3 and BOOT. */
#define TALK_HINT { LV_ALIGN_TOP_MID, 113, 6 }
#define AUX_HINT { LV_ALIGN_TOP_MID, -113, 6 }

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_touch_handle_t s_tp;
static muse_gpio_button_t s_key, s_boot;

static esp_err_t on_light_sleep_end(int64_t slept_us, void *arg);

static esp_err_t init(void)
{
    ESP_RETURN_ON_ERROR(bsp_i2c_init(), TAG, "i2c init");
    ESP_RETURN_ON_ERROR(muse_gpio_button_init(&s_key, KEY_GPIO), TAG, "key button");
    ESP_RETURN_ON_ERROR(muse_gpio_button_init(&s_boot, GPIO_NUM_0), TAG, "boot button");
    esp_pm_sleep_cbs_register_config_t sleep = { .exit_cb = on_light_sleep_end };
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_pm_light_sleep_register_cbs(&sleep));   /* without it, some taps are missed */

    esp_err_t clock = muse_pcf85063_init(bsp_i2c_get_handle());
    if (clock != ESP_OK) {
        ESP_LOGW(TAG, "no clock chip: %s", esp_err_to_name(clock));
    }

    /* PWR reaches only the PMU: latch its key IRQs and poll them over I2C.
     * Drain the latch; the press that turned the board on may still be held. */
    esp_err_t err = muse_pmu_init(bsp_i2c_get_handle(), true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "PMU unavailable (%s): battery status disabled", esp_err_to_name(err));
        return ESP_OK;
    }
    (void)muse_pmu_poll_key();
#if CONFIG_MUSE_CHARM_UI
    ESP_RETURN_ON_ERROR(muse_pmu_charm_power_key(), TAG, "power key");
    (void)muse_pmu_charger_init();   /* logs if it can't: the AXP2101's own 300 mA stays */
#else
    /* PWR talks: the 10 s hold-off back on, whatever a reset in a held talk
     * left (a 16 s shutdown cleared then stays off, the datasheet default). */
    (void)muse_pmu_set_key_shutdown(true);   /* logs if it can't */
#endif

    /* Only DCDC1 (VCC3V3) and ALDO1 (A3V3, for the codecs) feed anything; the
     * schematic leaves the rest unconnected. Waveshare's AXP2101 example and
     * xiaozhi's board turn them off too. */
    err = muse_pmu_keep_rails(BIT(0), BIT(0));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "unused rails left on (%s)", esp_err_to_name(err));
    }
    return ESP_OK;
}

/* The CO5300 needs even-aligned update windows. */
static void round_area(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

/* The BSP's init (bsp_display_new()), less brightness and display on: those
 * follow once the panel's memory is black, so its random picture never shows. */
static const co5300_lcd_init_cmd_t LCD_INIT[] = {
    { 0x11, NULL, 0, 600 },   /* sleep out */
    { 0xFE, (uint8_t[]){ 0x20 }, 1, 0 },
    { 0x19, (uint8_t[]){ 0x10 }, 1, 0 },
    { 0x1C, (uint8_t[]){ 0xA0 }, 1, 0 },
    { 0xFE, (uint8_t[]){ 0x00 }, 1, 0 },
    { 0xC4, (uint8_t[]){ 0x80 }, 1, 0 },
    { 0x3A, (uint8_t[]){ 0x55 }, 1, 0 },
    { 0x35, (uint8_t[]){ 0x00 }, 1, 0 },
    { 0x53, (uint8_t[]){ 0x20 }, 1, 0 },
    { 0x63, (uint8_t[]){ 0xFF }, 1, 0 },
    { 0x2A, (uint8_t[]){ 0x00, 0x00, 0x01, 0xDF }, 4, 0 },
    { 0x2B, (uint8_t[]){ 0x00, 0x00, 0x01, 0xDF }, 4, 0 },
    { 0x36, (uint8_t[]){ 0xA0 }, 1, 0 },
};

/* bsp_display_new() with LCD_INIT: black over the panel's memory before the display goes on. */
static esp_err_t panel_new(void)
{
    const spi_bus_config_t bus = CO5300_PANEL_BUS_QSPI_CONFIG(BSP_LCD_PCLK, BSP_LCD_DATA0, BSP_LCD_DATA1,
                                                              BSP_LCD_DATA2, BSP_LCD_DATA3, LCD_CHUNK_BYTES);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(BSP_LCD_SPI_NUM, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");
    int hz = 40 * 1000 * 1000;
#if CONFIG_MUSE_CHARM_UI
    /* The CO5300's datasheet allows 50 MHz (6.4), and the chip divides its 80 MHz clock by whole numbers. */
    if (muse_settings_fast_screen()) {
        hz = 80 * 1000 * 1000;
    }
#endif
    ESP_LOGI(TAG, "panel clock: %d MHz", hz / 1000000);
    ESP_RETURN_ON_ERROR(muse_qspi_io_new(BSP_LCD_SPI_NUM, BSP_LCD_CS, hz, &s_io), TAG, "panel io");
    co5300_vendor_config_t vendor_cfg = {
        .init_cmds = LCD_INIT,
        .init_cmds_size = sizeof(LCD_INIT) / sizeof(LCD_INIT[0]),
        .flags.use_qspi_interface = 1,
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BSP_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = BSP_LCD_BITS_PER_PIXEL,
        .vendor_config = &vendor_cfg,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_co5300(s_io, &panel_cfg, &s_panel), TAG, "co5300");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "panel init");

    uint8_t *black = heap_caps_calloc(1, LCD_CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (black) {
        for (int y = 0; y < BSP_LCD_V_RES; y += 8) {
            ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(s_panel, 0, y, BSP_LCD_H_RES, y + 8, black), TAG, "black");
        }
    }
    /* Brightness as the BSP sets it, until the UI sets its own; a command waits for the queued rows. */
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, (0x02 << 24) | (0x51 << 8), (uint8_t[]){ 0xFF }, 1), TAG, "brightness");
    free(black);   /* (never while the panel may still read it: the errors above keep it) */
    return esp_lcd_panel_disp_on_off(s_panel, true);
}

/*
 * bsp_display_start(), less its draw buffers: the BSP's are PSRAM, and every
 * flush from them needs a fresh 46 KB internal DMA bounce buffer, which can't
 * be had once Wi-Fi and BLE are up. The bands go out through two fixed 7 KB
 * internal buffers instead; 9 KB ones left 1 KB free while Wi-Fi joined.
 */
static lv_display_t *display_start(lv_indev_t **touch)
{
    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_cfg.task_core_id = MUSE_UI_CORE;
    adapter_cfg.task_priority = MUSE_UI_PRIORITY;
    if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
        return NULL;
    }

    if (panel_new() != ESP_OK) {
        return NULL;
    }

    const esp_lv_adapter_display_config_t disp_cfg = {
        .panel = s_panel,
        .panel_io = s_io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    muse_lcd_bands_one_window();
    muse_lcd_bands_queue_pieces();
    lv_display_t *disp = muse_lcd_bands_register(disp_cfg, DRAW_BUF_LINES, LCD_CHUNK_BYTES);
    if (!disp) {
        return NULL;
    }
    lv_display_add_event_cb(disp, round_area, LV_EVENT_INVALIDATE_AREA, NULL);
    if (!touch) return esp_lv_adapter_start() == ESP_OK ? disp : NULL;

    /* As the BSP's own bsp_display_start() maps touch at ROTATE_0. */
    const bsp_display_cfg_t touch_cfg = {
        .touch_flags = { .swap_xy = 1, .mirror_y = 1 },
    };
    if (bsp_touch_new(&touch_cfg, &s_tp) != ESP_OK) {   /* the buttons still work */
        ESP_LOGE(TAG, "no touch");
        return esp_lv_adapter_start() == ESP_OK ? disp : NULL;
    }

    const esp_lv_adapter_touch_config_t tp_cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, s_tp);
    *touch = esp_lv_adapter_register_touch(&tp_cfg);
    if (!*touch || esp_lv_adapter_start() != ESP_OK) {
        return NULL;
    }
    return disp;
}

/*
 * Settings > Display > Rotation. The CO5300 turns its own addressing (MADCTL),
 * so LVGL and video follow; the 480x480 panel needs no gap. Upright is already
 * a quarter turn of the glass: the BSP's MADCTL (0xA0) exchanges rows and
 * columns and mirrors Y, as its touch flags do (board_seeed_xiao_amoled.c, the
 * same module). Panel and touch share the glass, so each turn sets both alike.
 */
static const struct {
    bool swap, mirror_x, mirror_y;
} TURNS[4] = {
    { true, false, true },
    { false, true, true },
    { true, true, false },
    { false, false, false },
};

typedef struct {
    int q;
    esp_err_t err;
} turn_job_t;

static void turn_panel(void *arg)
{
    turn_job_t *j = arg;
    j->err = esp_lcd_panel_swap_xy(s_panel, TURNS[j->q].swap);
    if (j->err == ESP_OK) {
        j->err = esp_lcd_panel_mirror(s_panel, TURNS[j->q].mirror_x, TURNS[j->q].mirror_y);
    }
}

/* The CST9217's report, of which its driver reads one finger. */
static int touch_points(int16_t at[2][2])
{
    uint8_t report[12];
    if (esp_lcd_panel_io_tx_param(s_tp->io, 0xD0, (uint8_t[]){ 0x00 }, 1) != ESP_OK ||
        esp_lcd_panel_io_rx_param(s_tp->io, -1, report, sizeof(report)) != ESP_OK || report[6] != 0xAB) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < 2 && i < (report[5] & 0x7F); i++) {
        const uint8_t *finger = &report[i ? 7 : 0];
        if ((finger[0] & 0x0F) != 0x06) {
            continue;   /* lifted */
        }
        int x = finger[1] << 4 | finger[3] >> 4, y = finger[2] << 4 | (finger[3] & 0x0F);
        if (s_tp->config.flags.mirror_x) x = BSP_LCD_H_RES - 1 - x;
        if (s_tp->config.flags.mirror_y) y = BSP_LCD_V_RES - 1 - y;
        at[n][0] = s_tp->config.flags.swap_xy ? y : x;
        at[n++][1] = s_tp->config.flags.swap_xy ? x : y;
    }
    return n;
}

/* An upright TOP_MID hint, moved to the edge the buttons are on once turned. */
static muse_button_hint_t turn_hint(muse_button_hint_t h, int q)
{
    static const lv_align_t EDGE[4] = { LV_ALIGN_TOP_MID, LV_ALIGN_RIGHT_MID, LV_ALIGN_BOTTOM_MID, LV_ALIGN_LEFT_MID };
    const int16_t x = h.x, y = h.y;
    switch (q) {
    case 1: h.x = -y; h.y = x;  break;
    case 2: h.x = -x; h.y = -y; break;
    case 3: h.x = y;  h.y = -x; break;
    default: break;
    }
    h.align = EDGE[q];
    return h;
}

static muse_board_t s_board;

/* Under the display lock, before the UI is built (muse_board_t.set_rotation). */
static bool set_rotation(int quarter_turns)
{
    if (quarter_turns < 0 || quarter_turns > 3) {
        return false;
    }
    turn_job_t job = { .q = quarter_turns, .err = ESP_FAIL };   /* a job the bands never ran turned nothing */
    muse_lcd_bands_run(turn_panel, &job);
    if (job.err != ESP_OK) {
        ESP_LOGW(TAG, "screen not turned %d degrees: %s", quarter_turns * 90, esp_err_to_name(job.err));
        job = (turn_job_t){ .q = 0, .err = ESP_FAIL };
        muse_lcd_bands_run(turn_panel, &job);   /* upright again, to match touch and the hints */
        return false;
    }
    esp_lcd_touch_set_swap_xy(s_tp, TURNS[quarter_turns].swap);
    esp_lcd_touch_set_mirror_x(s_tp, TURNS[quarter_turns].mirror_x);
    esp_lcd_touch_set_mirror_y(s_tp, TURNS[quarter_turns].mirror_y);
    s_board.talk_hint = turn_hint((muse_button_hint_t)TALK_HINT, quarter_turns);
    s_board.aux_hint = turn_hint((muse_button_hint_t)AUX_HINT, quarter_turns);
    if (quarter_turns) {
        ESP_LOGI(TAG, "screen turned %d degrees", quarter_turns * 90);
    }
    return true;
}

static bool display_lock(int timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

static void send_brightness(void *level)
{
    /* CO5300 "write display brightness" (0x51), as the BSP sends it. */
    esp_lcd_panel_io_tx_param(s_io, (0x02 << 24) | (0x51 << 8), level, 1);
}

static void set_brightness(int pct)
{
    uint8_t level = (uint8_t)(pct * 255 / 100);
    muse_lcd_bands_run(send_brightness, &level);
}

static void send_sleep(void *sleep)
{
    esp_lcd_panel_io_tx_param(s_io, (0x02 << 24) | ((*(bool *)sleep ? 0x10 : 0x11) << 8), NULL, 0);
}

/* Plain SLPIN/SLPOUT over the QSPI command path. The driver's own sleep also
 * enters deep standby, whose wake pulses the reset line; panel (GPIO39) and
 * touch (GPIO40) resets are separate lines here. */
static void panel_sleep(bool sleep)
{
    muse_lcd_bands_run(send_sleep, &sleep);
    vTaskDelay(pdMS_TO_TICKS(120)); /* settle before the next command */
}

static volatile bool s_tapped;
static volatile TaskHandle_t s_tap_waiter;   /* the input task, while a tap wakes the charm */

/* The touch controller's INT, low for a tap with the screen off. Level-triggered, so off until armed again. */
static void on_tap(void *input_task)
{
    gpio_intr_disable(BSP_LCD_TOUCH_INT);
    s_tapped = true;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(input_task, &woken);
    portYIELD_FROM_ISR(woken);
}

/* The idle task, after each light sleep, in a critical section. INT is often high again before the chip is awake, and then on_tap
 * never runs. So a wake by a GPIO is a tap too, unless a button was held, whose release wakes the chip. */
static esp_err_t IRAM_ATTR on_light_sleep_end(int64_t slept_us, void *arg)
{
    (void)arg;
    TaskHandle_t waiter = s_tap_waiter;
    if (!waiter || slept_us <= 0 || !(esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_GPIO)) ||
        s_key.pressed || s_boot.pressed) {
        return ESP_OK;
    }
    s_tapped = true;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(waiter, &woken);
    return ESP_OK;
}

/*
 * Screen off: LVGL stops, and the touch controller is put to sleep with the
 * CST9217's deep-sleep command (0xD1 0x05, as on the 1.75C), where it only
 * answers its reset line (GPIO40). With Tap to Wake on Battery it goes into
 * low power instead (0xD1 0x07; its gesture mode, 0x04, costs milliamps), and
 * its INT, LVGL's while the screen is on, wakes the input task.
 */
static void display_pause(bool pause)
{
    if (pause) {
        bool tap = muse_settings_tap_wake();
        muse_lvgl_hold(MUSE_LVGL_HOLD_SCREEN, true);   /* bounded, shared with video */
        esp_lcd_panel_io_tx_param(s_tp->io, 0xD1, (uint8_t[]){ tap ? 0x07 : 0x05 }, 1);
        if (tap) {
            s_tapped = false;
            s_tap_waiter = xTaskGetCurrentTaskHandle();
            gpio_isr_handler_add(BSP_LCD_TOUCH_INT, on_tap, s_tap_waiter);
            gpio_wakeup_enable(BSP_LCD_TOUCH_INT, GPIO_INTR_LOW_LEVEL);
        }
    } else {
        s_tap_waiter = NULL;
        gpio_wakeup_disable(BSP_LCD_TOUCH_INT);
        gpio_set_intr_type(BSP_LCD_TOUCH_INT, GPIO_INTR_NEGEDGE);
        gpio_isr_handler_add(BSP_LCD_TOUCH_INT, (gpio_isr_t)s_tp->config.interrupt_callback, s_tp);
        gpio_set_level(BSP_LCD_TOUCH_RST, 0);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(BSP_LCD_TOUCH_RST, 1);
        vTaskDelay(pdMS_TO_TICKS(50)); /* as the driver waits after its reset */
        muse_lvgl_hold(MUSE_LVGL_HOLD_SCREEN, false);
    }
}

static esp_codec_dev_handle_t s_mic;
static const audio_codec_if_t *s_dac;

/* The amp (GPIO46) on once the codecs are open and their output has settled, off before they close. */
static void audio_power(bool on)
{
    if (on) {
        vTaskDelay(pdMS_TO_TICKS(AMP_SETTLE_MS));
    }
    gpio_set_level(BSP_POWER_AMP_IO, on);
    if (!on) {
        /* The ES7210's digital part in reset (RST_DIG, which keeps its settings) until the driver starts it again:
         * after the driver's power-down alone it often went on drawing 5 mA. */
        esp_codec_dev_write_reg(s_mic, 0x00, 0x42);
    }
}

/* The ES8311 alone: the I2S clocks, which the ES7210 needs, go on. */
static bool speaker_power(bool on)
{
    if (!on) gpio_set_level(BSP_POWER_AMP_IO, 0);
    bool ok = s_dac->enable(s_dac, on) == ESP_CODEC_DEV_OK;
    if (on && ok) {
        vTaskDelay(pdMS_TO_TICKS(AMP_SETTLE_MS));
        gpio_set_level(BSP_POWER_AMP_IO, 1);
    }
    return ok;
}

static volatile uint32_t s_mic_lost;

static bool on_mic_full(i2s_chan_handle_t rx, i2s_event_data_t *event, void *ctx)
{
    (void)rx, (void)event, (void)ctx;
    s_mic_lost += muse_mic_ring_on();
    return false;
}

static uint32_t mic_lost(void)
{
    return s_mic_lost;
}

/*
 * The BSP's bsp_audio_codec_speaker_init() / _microphone_init(), less the
 * ES8311 driver's amp pin: the driver turns the amp on the moment the DAC
 * powers up, and the amp plays its settling as a pop; audio_power waits it
 * out. The channels are set up as muse_audio opens them, as on the 1.75C.
 */
static esp_err_t audio_init(esp_codec_dev_handle_t *spk, esp_codec_dev_handle_t *mic)
{
    gpio_set_level(BSP_POWER_AMP_IO, 0);
    const gpio_config_t amp = { .pin_bit_mask = BIT64(BSP_POWER_AMP_IO), .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&amp), TAG, "amp pin");

    i2s_chan_handle_t tx, rx;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(CONFIG_BSP_I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    /* Live reply audio: 30 ms of DMA each way, not ESP-IDF's 90 (muse_audio_dma.h). */
    chan_cfg.dma_desc_num = MUSE_AUDIO_DMA_LIVE_DESC;
    chan_cfg.dma_frame_num = MUSE_AUDIO_DMA_LIVE_FRAMES;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &tx, &rx), TAG, "i2s channel");
    const i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MUSE_AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BSP_I2S_MCLK,
            .bclk = BSP_I2S_SCLK,
            .ws = BSP_I2S_LCLK,
            .dout = BSP_I2S_DOUT,
            .din = BSP_I2S_DSIN,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &std_cfg), TAG, "i2s tx");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &std_cfg), TAG, "i2s rx");
    ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(rx, &(i2s_event_callbacks_t){ .on_recv_q_ovf = on_mic_full }, NULL),
                        TAG, "i2s rx count");
    muse_audio_attach_tx(tx);   /* a barge-in clears its DMA (muse_audio_tx.h); before enable, or ESP-IDF refuses */
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "i2s tx on");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "i2s rx on");

    i2c_master_bus_handle_t i2c = bsp_i2c_get_handle();
    audio_codec_i2s_cfg_t i2s_cfg = { .port = CONFIG_BSP_I2S_NUM, .rx_handle = rx, .tx_handle = tx };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    audio_codec_i2c_cfg_t dac_i2c = { .port = BSP_I2C_NUM, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = i2c };
    const audio_codec_ctrl_if_t *dac_ctrl = audio_codec_new_i2c_ctrl(&dac_i2c);
    audio_codec_i2c_cfg_t adc_i2c = { .port = BSP_I2C_NUM, .addr = ES7210_CODEC_DEFAULT_ADDR, .bus_handle = i2c };
    const audio_codec_ctrl_if_t *adc_ctrl = audio_codec_new_i2c_ctrl(&adc_i2c);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(i2c && data_if && dac_ctrl && adc_ctrl && gpio_if, ESP_ERR_NO_MEM, TAG, "codec interfaces");

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = dac_ctrl,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = GPIO_NUM_NC,   /* audio_power */
        .use_mclk = true,
        .hw_gain = { .pa_voltage = 5.0, .codec_dac_voltage = 3.3 },
    };
    const audio_codec_if_t *dac = s_dac = es8311_codec_new(&es8311_cfg);
    ESP_RETURN_ON_FALSE(dac, ESP_FAIL, TAG, "ES8311 not responding");
    es7210_codec_cfg_t es7210_cfg = { .ctrl_if = adc_ctrl };   /* MIC1 and MIC2, as the BSP's */
    const audio_codec_if_t *adc = es7210_codec_new(&es7210_cfg);
    ESP_RETURN_ON_FALSE(adc, ESP_FAIL, TAG, "ES7210 not responding");

    esp_codec_dev_cfg_t out_cfg = { .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = dac, .data_if = data_if };
    esp_codec_dev_cfg_t in_cfg = { .dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = adc, .data_if = data_if };
    *spk = esp_codec_dev_new(&out_cfg);
    *mic = s_mic = esp_codec_dev_new(&in_cfg);
    return *spk && *mic ? ESP_OK : ESP_FAIL;
}

static void set_mic_gain(esp_codec_dev_handle_t mic, int db)
{
    /* ES7210 PGA steps are 3 dB; snap so the UI shows what's applied. */
    db = (db / 3) * 3;
    /* esp_codec_dev rounds 33 dB down to 30; the next real step up is 34.5. */
    esp_codec_dev_set_in_gain(mic, db == 33 ? 34.5f : (float)db);
}


static unsigned poll_buttons(void)
{
    static unsigned tick;
#if CONFIG_MUSE_CHARM_UI
    unsigned edges = muse_gpio_button_poll(&s_key) | (muse_gpio_button_poll(&s_boot) << 2);
    /* Left asks at once: with PWR already down it's a screenshot, not Back. */
    if (tick++ % PMU_KEY_EVERY == 0 || edges & MUSE_BTN_AUX_PRESS) {
        unsigned pmu = muse_pmu_poll_key();
        if (pmu & MUSE_PMU_KEY_PRESS) edges |= MUSE_BTN_POWER_PRESS;
        if (pmu & MUSE_PMU_KEY_LONG) edges |= MUSE_BTN_POWER_LONG;
        if (pmu & MUSE_PMU_KEY_RELEASE) edges |= MUSE_BTN_POWER_RELEASE;
    }
#else
    static bool key_held, pwr_held;
    bool was_held = key_held || pwr_held;
    unsigned key = muse_gpio_button_poll(&s_key);
    unsigned edges = muse_gpio_button_poll(&s_boot) << 2; /* BOOT is aux */
    if (key & MUSE_BTN_TALK_PRESS)
        key_held = true;
    if (key & MUSE_BTN_TALK_RELEASE)
        key_held = false;
    /* PWR only reaches the PMU, as on the 1.75. */
    if (tick++ % PMU_KEY_EVERY == 0) {
        unsigned pmu = muse_pmu_poll_key();
        /* Both edges in one read means the whole press went by unpolled, while
         * wait_buttons slept on KEY3 and BOOT: drop it rather than send a
         * zero-length turn. */
        if ((pmu & (MUSE_PMU_KEY_PRESS | MUSE_PMU_KEY_RELEASE)) != (MUSE_PMU_KEY_PRESS | MUSE_PMU_KEY_RELEASE)) {
            if (pmu & MUSE_PMU_KEY_PRESS)
                pwr_held = true;
            if (pmu & MUSE_PMU_KEY_RELEASE)
                pwr_held = false;
            /* A talk can outlast the PMU's hold-off: held, PWR mustn't power off. */
            if (pmu & (MUSE_PMU_KEY_PRESS | MUSE_PMU_KEY_RELEASE))
                (void)muse_pmu_set_key_shutdown(!pwr_held);   /* logs if it can't */
        }
    }
    bool held = key_held || pwr_held;
    if (held && !was_held)
        edges |= MUSE_BTN_TALK_PRESS;
    if (!held && was_held)
        edges |= MUSE_BTN_TALK_RELEASE;
#endif
    return edges;
}

static void wait_buttons(int timeout_ms)
{
    /* The PMU's IRQ line isn't wired to the ESP32, so PWR can't wake the chip
     * from light sleep; the PMU handles power on/off itself. */
    muse_gpio_buttons_wait((muse_gpio_button_t *const[]){ &s_key, &s_boot }, 2, timeout_ms);
    if (s_tapped) {
        s_tapped = false;
        vTaskDelay(pdMS_TO_TICKS(10));   /* a button's contacts settle */
        if (gpio_get_level(KEY_GPIO) && gpio_get_level(GPIO_NUM_0)) {   /* else it was a press, for poll_buttons() */
            muse_input_wake("tap");
        }
    }
}

/* SAFE mode (muse_board_t.safe_display_off): the AMOLED held in reset (it drops its frame and stays dark; no backlight). */
static void safe_display_off(void)
{
    muse_board_pin_hold(BSP_LCD_RST, 0);   /* GPIO39 (its BSP 2.0.1) */
}

/* The SAFE key (muse_board_t.safe_key: the way into and out of SAFE): KEY3 (GPIO18, the talk key), read raw. */
static bool safe_key(void)
{
    return muse_gpio_safe_key(KEY_GPIO, true);
}

static muse_board_t s_board = {
    .name = "Waveshare ESP32-S3-Touch-AMOLED-2.16",
    .width = BSP_LCD_H_RES, .height = BSP_LCD_V_RES, .round = false, .touch = true, .diagonal_in = 2.16f,
    .corner_px = 70,  /* visible AMOLED radius on the 480 px panel */
#if CONFIG_MUSE_CHARM_UI
    .power_button = "PWR",
    .set_charge_ma = muse_pmu_set_charge_ma,
    .charge_ma = muse_pmu_charge_ma,
    .protect_battery = muse_pmu_protect_battery,
#endif
    .talk_button = "key", .aux_button = "boot",
    .talk_hint = TALK_HINT,
    .aux_hint = AUX_HINT,
    .frame_ms = 40,
    .init = init,
    .display_start = display_start,
    .display_lock = display_lock,
    .display_unlock = esp_lv_adapter_unlock,
    .set_rotation = set_rotation,
    .draw_frame = muse_lcd_bands_frame,
    .draw_parts = muse_lcd_bands_parts,
    .panel_lost = muse_lcd_bands_lost,
    .mic_lost = mic_lost,
    .touch_points = touch_points,
    .set_brightness = set_brightness,
    .safe_display_off = safe_display_off,
    .panel_sleep = panel_sleep,
    .display_pause = display_pause,
    .audio_init = audio_init,
    .i2s_dma_desc = MUSE_AUDIO_DMA_LIVE_DESC,   /* the channels as audio_init makes them */
    .i2s_dma_frames = MUSE_AUDIO_DMA_LIVE_FRAMES,
    .audio_power = audio_power,
    .speaker_power = speaker_power,
    .speaker_speech_chain = true,
    .speaker_speech_gain = true,
    .mic_slot = -1,
    .set_mic_gain = set_mic_gain,
    .poll_buttons = poll_buttons,
    .wait_buttons = wait_buttons,
    .read_power = muse_pmu_read_power,
    .clock_read = muse_pcf85063_read,
    .clock_write = muse_pcf85063_write,
    .charged = MUSE_CHARGED_DONE,   /* the AXP2101's charge-done state */
    .power_off = muse_pmu_power_off,
    .battery_shutdown_mv = 3300,   /* as the 1.75C, which has the same power chip */
#if CONFIG_MUSE_MOTION_GESTURES
    .motion_enable = motion_enable,
    .motion_read = muse_qmi8658_read,
    .motion_fast = muse_qmi8658_fast,
#endif
    .safe_key = safe_key,
};

/* Home Link's app_main starts Muse with this board (main/main.c). */
const muse_board_t *muse_board_get(void)
{
    return &s_board;
}
