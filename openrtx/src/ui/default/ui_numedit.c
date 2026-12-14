/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ui/ui_numedit.h"

void numEdit_begin(numEdit_t *e, uint32_t v)
{
    e->orig = v;
    e->typed = 0;
}

int numEdit_digit(numEdit_t *e, uint32_t *v, uint8_t digit, uint32_t max,
                  uint8_t base)
{
    uint64_t n = digit;

    if (e->typed > 0)
        n += (uint64_t) *v * base;
    if (n > max)
        return NUM_EDIT_OVER_MAX;
    *v = (uint32_t) n;
    if (e->typed < 255)
        e->typed++;
    return NUM_EDIT_OK;
}

void numEdit_stepped(numEdit_t *e)
{
    e->typed = 0;
}

int numEdit_enter(uint32_t v, uint32_t min)
{
    return (v < min) ? NUM_EDIT_UNDER_MIN : NUM_EDIT_OK;
}

uint32_t numEdit_cancel(const numEdit_t *e)
{
    return e->orig;
}
