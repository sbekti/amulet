/* One block: code first, run at its data address + 0x6000000 (the ESP32-S3 maps both ranges with one table).
 * SPDX-License-Identifier: GPL-3.0-or-later */
ENTRY(module_main)
SECTIONS
{
    . = 0x42000000 + LINK_BASE;
    .text : { *(.text.module_main) *(.literal .literal.* .text .text.*) . = ALIGN(16); }
    . = 0x3C000000 + LINK_BASE + SIZEOF(.text);
    .rodata : { *(.rodata .rodata.* .srodata .srodata.*) . = ALIGN(16); }
    .data : { *(.data .data.* .sdata .sdata.*) . = ALIGN(16); image_end = .; }
    .bss (NOLOAD) : { *(.bss .bss.* .sbss .sbss.* COMMON) . = ALIGN(16); zero_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.eh_frame_hdr) *(.xtensa.info) *(.xt.*) *(.note*) }
}
