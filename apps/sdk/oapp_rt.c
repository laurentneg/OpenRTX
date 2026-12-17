/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Runtime of a loadable app: no libc is linked, these few functions
 * stand for it (the compiler also emits memcpy and memset calls).
 */

#include "oapp.h"

const oapp_host_t *oapp_host;

int oapp_sdk_init(const oapp_host_t *host)
{
    if (host == NULL || host->abi != OAPP_ABI)
        return -1;
    oapp_host = host;
    return app_init(host);
}

int vsnprintf(char *buf, size_t len, const char *fmt, va_list ap)
{
    return oapp_host->vsnprintf(buf, len, fmt, ap);
}

int snprintf(char *buf, size_t len, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = oapp_host->vsnprintf(buf, len, fmt, ap);
    va_end(ap);
    return n;
}

void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *dp = d;
    const uint8_t *sp = s;

    while (n--)
        *dp++ = *sp++;
    return d;
}

void *memset(void *d, int c, size_t n)
{
    uint8_t *dp = d;

    while (n--)
        *dp++ = (uint8_t)c;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *dp = d;
    const uint8_t *sp = s;

    if (dp < sp) {
        while (n--)
            *dp++ = *sp++;
    } else {
        while (n--)
            dp[n] = sp[n];
    }
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;

    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;

    while (s[n] != '\0')
        n++;
    return n;
}

int rand(void)
{
    return oapp_host->rand();
}

int abs(int v)
{
    return v < 0 ? -v : v;
}
