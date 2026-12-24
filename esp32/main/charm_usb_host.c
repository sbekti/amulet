/* Whether a computer is on the USB cable, for ESP-IDF too (-Wl,--wrap in CMakeLists.txt).
 *
 * The computer marks each millisecond, and ESP-IDF 6.0.3 looks for the mark at each tick. It allows three missing marks, but
 * for the whole connection and not in a row: now and then one more is missing, and the computer is gone until the next tick.
 * What stdout writes then is lost, up to 128 characters of an answer. So look again before believing it. */
#include <stdatomic.h>
#include <stdbool.h>

#include "esp_rom_sys.h"

#define LOOK_AGAIN_MS 5

bool __real_usb_serial_jtag_is_connected(void);

bool __wrap_usb_serial_jtag_is_connected(void)
{
    static atomic_bool gone;   /* looked at already: without a computer, only the first time waits */
    bool connected = __real_usb_serial_jtag_is_connected();
    for (int i = 0; !connected && !gone && i < LOOK_AGAIN_MS; i++) {
        esp_rom_delay_us(1000);
        connected = __real_usb_serial_jtag_is_connected();
    }
    gone = !connected;
    return connected;
}
