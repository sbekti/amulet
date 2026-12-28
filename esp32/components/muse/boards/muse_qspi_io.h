#pragma once

#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"

/*
 * A panel IO for a CO5300 on four data lines, whose pieces of a picture follow each other without a gap.
 *
 * ESP-IDF's own (esp_lcd_new_panel_io_spi) sends a command before each piece, and asks for the bus to do it. Here the
 * command goes with the pixels in one transaction, which is only queued: the SPI interrupt starts it as the one before
 * ends. Asking for the bus while a piece is out is what muse_lcd_bands.c's wire_idle() avoids.
 *
 * Call everything from one task, on the core that the SPI interrupt is on.
 */
esp_err_t muse_qspi_io_new(spi_host_device_t host, int cs, int hz, esp_lcd_panel_io_handle_t *out);
