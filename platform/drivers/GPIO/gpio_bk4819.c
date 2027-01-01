/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "drivers/baseband/BK4819.h"
#include <assert.h>
#include <errno.h>

static int gpio_bk4819_mode(const struct gpioDev *dev, const uint8_t pin,
                            const uint16_t mode)
{
    if (pin > 6)
        return -EINVAL;

    struct BK4819Priv *cfg = (struct BK4819Priv *)dev->priv;
    const struct BK4819 *bk4819 = cfg->bk4819;
    const uint16_t direction_mask = 0x4000U >> pin;
    const uint16_t output_mask = 0x0040U >> pin;
    uint16_t set_mask = 0;
    uint16_t clear_mask = 0;

    switch (mode) {
        case INPUT:
            cfg->gpio_active_low_mask &= ~(1U << pin);
            set_mask = direction_mask;
            break;

        case OUTPUT:
            cfg->gpio_active_low_mask &= ~(1U << pin);
            clear_mask = direction_mask | output_mask;
            break;

        case OUTPUT_ACTIVE_LOW:
            cfg->gpio_active_low_mask |= 1U << pin;
            set_mask = output_mask;
            clear_mask = direction_mask;
            break;

        default:
            return -ENOTSUP;
    }

    BK4819_modifyReg(bk4819, BK4819_REG_33, clear_mask,
                     (uint16_t)(set_mask & ~clear_mask));
    return 0;
}

static void gpio_bk4819_set(const struct gpioDev *dev, const uint8_t pin)
{
    assert(pin <= 6);
    const struct BK4819Priv *cfg = dev->priv;
    const struct BK4819 *bk4819 = cfg->bk4819;
    const uint16_t bit = 0x0040U >> pin;

    if (cfg->gpio_active_low_mask & (1U << pin))
        BK4819_modifyReg(bk4819, BK4819_REG_33, bit, 0);
    else
        BK4819_modifyReg(bk4819, BK4819_REG_33, 0, bit);
}

static void gpio_bk4819_clear(const struct gpioDev *dev, const uint8_t pin)
{
    assert(pin <= 6);
    const struct BK4819Priv *cfg = dev->priv;
    const struct BK4819 *bk4819 = cfg->bk4819;
    const uint16_t bit = 0x0040U >> pin;

    if (cfg->gpio_active_low_mask & (1U << pin))
        BK4819_modifyReg(bk4819, BK4819_REG_33, 0, bit);
    else
        BK4819_modifyReg(bk4819, BK4819_REG_33, bit, 0);
}

static bool gpio_bk4819_read(const struct gpioDev *dev, const uint8_t pin)
{
    assert(pin <= 6);
    const struct BK4819Priv *cfg = dev->priv;
    const struct BK4819 *bk4819 = cfg->bk4819;

    const bool high = (BK4819_readReg(bk4819, BK4819_REG_0A) & (0x0040U >> pin))
                   != 0;
    return high != ((cfg->gpio_active_low_mask & (1U << pin)) != 0);
}

const struct gpioApi gpioBK4819_ops = { .mode = &gpio_bk4819_mode,
                                        .set = &gpio_bk4819_set,
                                        .clear = &gpio_bk4819_clear,
                                        .read = &gpio_bk4819_read };
