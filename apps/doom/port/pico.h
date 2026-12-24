/* The parts of the Pico SDK that the engine uses, for the charm and for the host build.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned int uint;
#ifndef __aligned
#define __aligned(n) __attribute__((aligned(n)))
#endif
#ifndef __noinline
#define __noinline __attribute__((noinline))
#endif
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#define __scratch_x(group)
#define __scratch_y(group)
#define __not_in_flash(group)
#define __not_in_flash_func(name) name
#define __no_inline_not_in_flash_func(name) __noinline name
#define __time_critical_func(name) name
#define __isr
#define __fast_mul(a, b) ((a) * (b))
#define __mul_instruction(a, b) ((a) * (b))
#define __STRING_(x) #x
#define __XSTRING(x) __STRING_(x)
#ifndef count_of
#define count_of(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define tight_loop_contents() ((void)0)
#define __compiler_memory_barrier() __asm__ volatile("" : : : "memory")
#define hard_assert assert
#define invalid_params_if(group, test) assert(!(test))
#define __breakpoint() doom_fatal("breakpoint")
#define panic(...) doom_fatal(__VA_ARGS__)
#define panic_unsupported() doom_fatal("not supported")
#define bi_decl(x)

/* The port's own services (host/host.c, charm/module.c). */
void doom_fatal(const char *format, ...) __attribute__((noreturn, format(printf, 1, 2)));
uint64_t time_us_64(void);
unsigned get_core_num(void);   /* which of the two drawing tasks this is */
void sleep_ms(uint32_t ms);
static inline void sleep_us(uint64_t us) { sleep_ms((uint32_t)((us + 999) / 1000)); }
#ifdef __cplusplus
}
#endif
