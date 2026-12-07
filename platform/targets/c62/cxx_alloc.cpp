/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The vocoder allocates with nothrow new. The object does not fit in
 * the Newlib arena, so it comes from the PSRAM pool. delete goes
 * through free(), which returns pool pointers to that pool.
 */

#include "psram_alloc.h"
#include <new>
#include <stdlib.h>

static void *alloc(size_t size)
{
    if (size == 0)
        size = 1;
    return psram_alloc(size);
}

void *operator new(size_t size, const std::nothrow_t &) noexcept
{
    return alloc(size);
}

void *operator new[](size_t size, const std::nothrow_t &) noexcept
{
    return alloc(size);
}

void operator delete(void *ptr) noexcept
{
    free(ptr);
}

void operator delete[](void *ptr) noexcept
{
    free(ptr);
}

void operator delete(void *ptr, size_t) noexcept
{
    free(ptr);
}

void operator delete[](void *ptr, size_t) noexcept
{
    free(ptr);
}

void operator delete(void *ptr, const std::nothrow_t &) noexcept
{
    free(ptr);
}

void operator delete[](void *ptr, const std::nothrow_t &) noexcept
{
    free(ptr);
}
