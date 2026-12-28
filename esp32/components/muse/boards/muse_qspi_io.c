#include "muse_qspi_io.h"

#include <stdlib.h>
#include <string.h>

#include "esp_lcd_panel_io_interface.h"
#include "freertos/FreeRTOS.h"

#define PIECES 2         /* on the wire and next: one for each of muse_lcd_bands.c's buffers */
#define PIECE_WAIT_MS 100   /* one takes 0.4 ms at 40 MHz */

typedef struct {
    esp_lcd_panel_io_t base;
    spi_device_handle_t device;
    esp_lcd_panel_io_color_trans_done_cb_t done;
    void *context;
    spi_transaction_t piece[PIECES];
    int next, out;
} qspi_io_t;

static void on_sent(spi_transaction_t *sent)
{
    qspi_io_t *io = sent->user;   /* NULL for a command */
    if (io && io->done) {
        io->done(&io->base, NULL, io->context);
    }
}

/* Takes pieces back until only `most` are out. A piece's memory is the driver's until then. */
static esp_err_t collect(qspi_io_t *io, int most)
{
    for (; io->out > most; io->out--) {
        spi_transaction_t *sent;
        esp_err_t err = spi_device_get_trans_result(io->device, &sent, pdMS_TO_TICKS(PIECE_WAIT_MS));
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

/* `command` is what the panel's driver makes of one: the opcode in its top 8 bits, then the 24 of the address. */
static spi_transaction_t transaction(int command, const void *data, size_t size)
{
    return (spi_transaction_t){ .cmd = (uint32_t)command >> 24, .addr = command & 0xFFFFFF, .length = size * 8,
                                .tx_buffer = size ? data : NULL };
}

static esp_err_t send_command(esp_lcd_panel_io_t *base, int command, const void *data, size_t size)
{
    qspi_io_t *io = (qspi_io_t *)base;
    esp_err_t err = collect(io, 0);
    if (err != ESP_OK) {
        return err;
    }
    spi_transaction_t t = transaction(command, data, size);
    return spi_device_polling_transmit(io->device, &t);
}

static esp_err_t send_pixels(esp_lcd_panel_io_t *base, int command, const void *data, size_t size)
{
    qspi_io_t *io = (qspi_io_t *)base;
    esp_err_t err = collect(io, PIECES - 1);
    if (err != ESP_OK) {
        return err;
    }
    spi_transaction_t *t = &io->piece[io->next];
    *t = transaction(command, data, size);
    t->flags = SPI_TRANS_MODE_QIO;   /* the pixels; the command and the address stay on one line */
    t->user = io;
    err = spi_device_queue_trans(io->device, t, 0);
    if (err == ESP_OK) {
        io->next = (io->next + 1) % PIECES;
        io->out++;
    }
    return err;
}

static esp_err_t receive(esp_lcd_panel_io_t *base, int command, void *data, size_t size)
{
    (void)base, (void)command, (void)data, (void)size;
    return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t on_done(esp_lcd_panel_io_t *base, const esp_lcd_panel_io_callbacks_t *callbacks, void *context)
{
    qspi_io_t *io = (qspi_io_t *)base;
    io->done = callbacks->on_color_trans_done;
    io->context = context;
    return ESP_OK;
}

static esp_err_t delete(esp_lcd_panel_io_t *base)
{
    qspi_io_t *io = (qspi_io_t *)base;
    esp_err_t err = collect(io, 0);
    err = err == ESP_OK ? spi_bus_remove_device(io->device) : err;
    if (err == ESP_OK) {
        free(io);
    }
    return err;
}

esp_err_t muse_qspi_io_new(spi_host_device_t host, int cs, int hz, esp_lcd_panel_io_handle_t *out)
{
    qspi_io_t *io = calloc(1, sizeof(*io));
    if (!io) {
        return ESP_ERR_NO_MEM;
    }
    const spi_device_interface_config_t device = {
        .command_bits = 8,
        .address_bits = 24,
        .clock_speed_hz = hz,
        .spics_io_num = cs,
        .flags = SPI_DEVICE_HALFDUPLEX,
        .queue_size = PIECES,
        .post_cb = on_sent,
    };
    esp_err_t err = spi_bus_add_device(host, &device, &io->device);
    if (err != ESP_OK) {
        free(io);
        return err;
    }
    io->base = (esp_lcd_panel_io_t){ .rx_param = receive, .tx_param = send_command, .tx_color = send_pixels,
                                     .del = delete, .register_event_callbacks = on_done };
    *out = &io->base;
    return ESP_OK;
}
