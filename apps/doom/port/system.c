/* What the engine asks of its operating system.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "doomtype.h"
#include "i_system.h"
#include "i_timer.h"
#include "pico.h"
#include "port.h"

#define ZONE_BYTES (256 * 1024)

int I_GetTime(void) { return (int)(time_us_64() * TICRATE / 1000000); }
int I_GetTimeMS(void) { return (int)(time_us_64() / 1000); }
void I_Sleep(int ms) { sleep_ms(ms); }
void I_WaitVBL(int count) { sleep_ms(count * 1000 / 70); }
void I_InitTimer(void) {}
void I_Init(void) {}

byte *I_ZoneBase(int *size)
{
    *size = ZONE_BYTES;
    byte *zone = malloc(ZONE_BYTES);
    if (!zone) panic("No memory for the game");
    return zone;
}

void *I_Realloc(void *ptr, size_t size)
{
    void *out = realloc(ptr, size);
    if (size && !out) panic("No memory for %u bytes", (unsigned)size);
    return out;
}

void I_Quit(void) { doom_end(); }
void I_AtExit(atexit_func_t func, boolean run_if_error) {}
void I_PrintBanner(const char *text) {}
void I_PrintDivider(void) {}
void I_PrintStartupBanner(const char *description) {}
boolean I_ConsoleStdout(void) { return false; }
void I_Tactile(int on, int off, int total) {}
boolean I_GetMemoryValue(unsigned int offset, void *value, int size) { return false; }

int strnicmp(const char *a, const char *b, size_t len) { return strncasecmp(a, b, len); }
int stricmp(const char *a, const char *b) { return strcasecmp(a, b); }

/* The network game's switches, off. */
boolean drone, net_client_connected;

void I_Error(const char *format, ...)
{
    char text[160];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    doom_fatal("%s", text);
}
