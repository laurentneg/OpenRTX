/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * A loadable app (apps/openrtx_app.h): the image (header, code, constants
 * and initialised data, in this order) is copied by the firmware to the
 * app RAM and run there; .bss follows it and is zeroed by the firmware.
 */

MEMORY
{
    APPRAM (rwx) : ORIGIN = 0x303A0000, LENGTH = 0x20000
}

SECTIONS
{
    .image :
    {
        __oapp_image_start = .;
        KEEP(*(.oapp_header))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        . = ALIGN(4);
        __oapp_image_end = .;
    } > APPRAM

    .bss (NOLOAD) :
    {
        __oapp_bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(8);
        __oapp_bss_end = .;
    } > APPRAM

    /DISCARD/ :
    {
        *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*)
        *(.ARM.attributes)
    }

    /* Nothing else may need copying or running at start. */
    .init_array : { *(.init_array*) }
    .fini_array : { *(.fini_array*) }
}

__oapp_image_size = __oapp_image_end - __oapp_image_start;

ASSERT(__oapp_image_start == ORIGIN(APPRAM), "header is not first")
ASSERT(__oapp_image_size <= 0x8000, "image larger than a 32 KiB app slot")
ASSERT(SIZEOF(.init_array) == 0, "constructors are not run in apps")
ASSERT(SIZEOF(.fini_array) == 0, "destructors are not run in apps")
