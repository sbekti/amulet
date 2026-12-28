#!/usr/bin/env python3
"""The charm's panel IO (boards/muse_qspi_io.c) on a fake SPI driver: what goes on the wire, that a command never asks for
the bus while a piece is out, that a piece's descriptor isn't used again before it is back, and that a wire that stops
only fails."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_sanitizers import sanitizer_flags  # noqa: E402

BOARDS = Path(__file__).resolve().parents[1] / "components/muse/boards"

FAKES = {
    "driver/spi_master.h": r"""
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef int esp_err_t; enum { ESP_OK, ESP_FAIL, ESP_ERR_NO_MEM, ESP_ERR_NOT_SUPPORTED, ESP_ERR_TIMEOUT };
typedef int spi_host_device_t; typedef struct fake_device *spi_device_handle_t; typedef uint32_t TickType_t;
typedef struct { uint32_t flags; uint16_t cmd; uint64_t addr; size_t length; const void *tx_buffer; void *user; } spi_transaction_t;
typedef struct { int command_bits, address_bits, clock_speed_hz, spics_io_num, queue_size; uint32_t flags;
                 void (*post_cb)(spi_transaction_t *); } spi_device_interface_config_t;
#define SPI_TRANS_MODE_QIO 2
#define SPI_DEVICE_HALFDUPLEX 16
esp_err_t spi_bus_add_device(spi_host_device_t, const spi_device_interface_config_t *, spi_device_handle_t *);
esp_err_t spi_bus_remove_device(spi_device_handle_t);
esp_err_t spi_device_queue_trans(spi_device_handle_t, spi_transaction_t *, TickType_t);
esp_err_t spi_device_get_trans_result(spi_device_handle_t, spi_transaction_t **, TickType_t);
esp_err_t spi_device_polling_transmit(spi_device_handle_t, spi_transaction_t *);
""",
    "esp_lcd_panel_io.h": r"""
#pragma once
typedef struct esp_lcd_panel_io_t *esp_lcd_panel_io_handle_t; typedef struct { int unused; } esp_lcd_panel_io_event_data_t;
typedef bool (*esp_lcd_panel_io_color_trans_done_cb_t)(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *);
typedef struct { esp_lcd_panel_io_color_trans_done_cb_t on_color_trans_done; } esp_lcd_panel_io_callbacks_t;
""",
    "esp_lcd_panel_io_interface.h": r"""
#pragma once
typedef struct esp_lcd_panel_io_t esp_lcd_panel_io_t;
struct esp_lcd_panel_io_t {
    esp_err_t (*rx_param)(esp_lcd_panel_io_t *, int, void *, size_t);
    esp_err_t (*tx_param)(esp_lcd_panel_io_t *, int, const void *, size_t);
    esp_err_t (*tx_color)(esp_lcd_panel_io_t *, int, const void *, size_t);
    esp_err_t (*del)(esp_lcd_panel_io_t *);
    esp_err_t (*register_event_callbacks)(esp_lcd_panel_io_t *, const esp_lcd_panel_io_callbacks_t *, void *);
};
""",
    "freertos/FreeRTOS.h": "#pragma once\n#define pdMS_TO_TICKS(ms) (ms)\n",
}

HARNESS = r"""
#include <assert.h>
#include "muse_qspi_io.h"
#include "esp_lcd_panel_io_interface.h"

static spi_device_interface_config_t device;
static spi_transaction_t *out[4], last;
static int queued, sent, done, commands, stuck;

esp_err_t spi_bus_add_device(spi_host_device_t h, const spi_device_interface_config_t *c, spi_device_handle_t *d)
{ (void)h; device = *c; *d = (void *)&device; return ESP_OK; }
esp_err_t spi_bus_remove_device(spi_device_handle_t d) { (void)d; assert(!queued); return ESP_OK; }
esp_err_t spi_device_queue_trans(spi_device_handle_t d, spi_transaction_t *t, TickType_t wait)
{
    (void)d; (void)wait;
    assert(queued < device.queue_size);
    for (int i = 0; i < queued; i++) assert(out[i] != t);
    out[queued++] = t; last = *t; sent++;
    return ESP_OK;
}
esp_err_t spi_device_get_trans_result(spi_device_handle_t d, spi_transaction_t **t, TickType_t wait)
{
    (void)d;
    assert(queued && wait < 1000);
    if (stuck) return ESP_ERR_TIMEOUT;
    *t = out[0]; out[0] = out[1]; queued--;
    device.post_cb(*t);
    return ESP_OK;
}
esp_err_t spi_device_polling_transmit(spi_device_handle_t d, spi_transaction_t *t)
{ (void)d; assert(!queued); last = *t; commands++; device.post_cb(t); return ESP_OK; }

static bool on_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *context)
{ (void)io; (void)e; assert(context == &done); done++; return false; }

int main(void)
{
    static const unsigned char pixels[7680], window[4];
    esp_lcd_panel_io_handle_t io;
    assert(muse_qspi_io_new(1, 12, 80000000, &io) == ESP_OK);
    assert(device.command_bits == 8 && device.address_bits == 24 && device.spics_io_num == 12 && device.queue_size == 2);
    assert(io->tx_color(io, 0x32 << 24 | 0x2C << 8, pixels, sizeof(pixels)) == ESP_OK);   /* before anybody listens */
    esp_lcd_panel_io_callbacks_t callbacks = { on_done };
    assert(io->register_event_callbacks(io, &callbacks, &done) == ESP_OK);

    for (int i = 0; i < 5; i++) assert(io->tx_color(io, 0x32 << 24 | 0x3C << 8, pixels, sizeof(pixels)) == ESP_OK);
    assert(sent == 6 && queued == 2 && done == 4 && !commands);
    assert(last.cmd == 0x32 && last.addr == 0x3C00 && last.flags == SPI_TRANS_MODE_QIO && last.length == 7680 * 8);

    assert(io->tx_param(io, 0x02 << 24 | 0x2A << 8, window, 4) == ESP_OK);   /* all back first */
    assert(commands == 1 && done == 6 && !queued);
    assert(last.cmd == 0x02 && last.addr == 0x2A00 && !last.flags && last.length == 32 && last.tx_buffer == window);
    assert(io->tx_param(io, 0x02 << 24 | 0x11 << 8, NULL, 0) == ESP_OK && !last.length && !last.tx_buffer);

    io->tx_color(io, 0x32 << 24, pixels, 2), io->tx_color(io, 0x32 << 24, pixels, 2);
    stuck = 1;
    assert(io->tx_color(io, 0x32 << 24, pixels, 2) != ESP_OK && io->tx_param(io, 0x02 << 24, NULL, 0) != ESP_OK);
    assert(io->del(io) != ESP_OK && queued == 2);
    stuck = 0;
    assert(io->tx_param(io, 0x02 << 24, NULL, 0) == ESP_OK && io->del(io) == ESP_OK);
    return 0;
}
"""


class QspiIo(unittest.TestCase):
    def test_wire(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in {**FAKES, "test.c": HARNESS}.items():
                path = Path(tmp) / name
                path.parent.mkdir(exist_ok=True)
                path.write_text(text)
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-g", "-std=gnu11", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(), "-I", tmp,
                            "-I", str(BOARDS), str(Path(tmp) / "test.c"), str(BOARDS / "muse_qspi_io.c"), "-o", str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
