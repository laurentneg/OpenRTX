/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <memory>
#include <vector>
#include "../../platform/drivers/NVM/c62_chan_area.h"

/*
 * Channel area of the C62 (c62_chan_area.c) on a flash kept in RAM: NOR
 * rules (an erase sets 0xFF, a write only clears bits), and a write that
 * can be made to fail to play a reset in the middle.
 */

namespace
{

struct Flash {
    std::vector<uint8_t> mem;
    int writes_left = -1; /* writes before a failure, -1 never */
    int erases = 0;

    Flash() : mem(C62_CHAN_AREA_SIZE, 0xFF)
    {
    }
};

int fRead(void *ctx, uint32_t off, void *buf, size_t len)
{
    Flash *f = static_cast<Flash *>(ctx);

    if (off + len > f->mem.size())
        return -1;
    memcpy(buf, &f->mem[off], len);
    return 0;
}

int fErase(void *ctx, uint32_t off, size_t len)
{
    Flash *f = static_cast<Flash *>(ctx);

    if (off % C62_CHAN_PAGE || len % C62_CHAN_PAGE || off + len > f->mem.size())
        return -1;
    memset(&f->mem[off], 0xFF, len);
    f->erases++;
    return 0;
}

int fWrite(void *ctx, uint32_t off, const void *buf, size_t len)
{
    Flash *f = static_cast<Flash *>(ctx);
    const uint8_t *p = static_cast<const uint8_t *>(buf);

    if (off % 4 || len % 4 || off + len > f->mem.size())
        return -1;
    if (f->writes_left == 0)
        return -1;
    if (f->writes_left > 0)
        f->writes_left--;
    for (size_t i = 0; i < len; i++)
        f->mem[off + i] &= p[i];
    return 0;
}

c62_chanFlash_t ops(Flash &f)
{
    c62_chanFlash_t fl = { fRead, fErase, fWrite, &f };
    return fl;
}

channel_t make(uint32_t freq, const char *name, uint8_t identity)
{
    channel_t ch;

    memset(&ch, 0, sizeof(ch));
    ch.mode = OPMODE_FM;
    ch.rx_frequency = freq;
    ch.tx_frequency = freq;
    strncpy(ch.name, name, sizeof(ch.name) - 1);
    ch.nxdn_ran = 7;
    ch.dpmr_called = 1234567;
    ch.identity = identity;
    return ch;
}

/* Old storage: channels 1, 6 and 64 used. */
bool legacy(uint16_t pos, channel_t *ch, void *ctx)
{
    (void)ctx;
    if (pos == 0)
        *ch = make(145500000, "S20", 1);
    else if (pos == 5)
        *ch = make(433500000, "Relais", 2);
    else if (pos == 63)
        *ch = make(446006250, "PMR1", 0);
    else
        return false;
    return true;
}

bool noLegacy(uint16_t pos, channel_t *ch, void *ctx)
{
    (void)pos;
    (void)ch;
    (void)ctx;
    return false;
}

std::unique_ptr<c62_chanArea_t> area()
{
    return std::unique_ptr<c62_chanArea_t>(new c62_chanArea_t());
}

} // namespace

TEST_CASE("C62 channel area groups cover 512 channels", "[c62][channels]")
{
    unsigned total = 0;

    for (uint8_t g = 0; g < C62_CHAN_GROUPS; g++)
        total += c62_chan_group_count(g);
    REQUIRE(total == C62_CHAN_MAX);
    REQUIRE(c62_chan_group_count(C62_CHAN_GROUPS - 1) == 18);
    REQUIRE(C62_CHAN_AREA_OFF == 0x78000u);
    REQUIRE(sizeof(c62_chanRec_t) == 153);
}

TEST_CASE("C62 channel area takes the old channels on first load",
          "[c62][channels]")
{
    Flash f;
    c62_chanFlash_t fl = ops(f);
    auto a = area();
    channel_t ch;

    c62_chan_area_load(a.get(), &fl, legacy, nullptr);
    REQUIRE(a->migrated);
    REQUIRE(c62_chan_area_count(a.get()) == 3);
    REQUIRE(c62_chan_area_get(a.get(), 5, &ch) == 0);
    REQUIRE(ch.rx_frequency == 433500000);
    REQUIRE(std::string(ch.name) == "Relais");
    REQUIRE(ch.identity == 2);
    REQUIRE(ch.nxdn_ran == 7);
    REQUIRE(ch.dpmr_called == 1234567);
    REQUIRE(c62_chan_area_get(a.get(), 1, &ch) == -1);

    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);
    REQUIRE(a->dirty == 0);
    REQUIRE(f.erases == (int)C62_CHAN_GROUPS);

    /* Written: the old storage is no longer read. */
    auto b = area();
    c62_chan_area_load(b.get(), &fl, noLegacy, nullptr);
    REQUIRE_FALSE(b->migrated);
    REQUIRE(b->dirty == 0);
    REQUIRE(c62_chan_area_count(b.get()) == 3);
    REQUIRE(c62_chan_area_get(b.get(), 63, &ch) == 0);
    REQUIRE(std::string(ch.name) == "PMR1");
    REQUIRE(c62_chan_area_get(b.get(), 0, &ch) == 0);
    REQUIRE(ch.identity == 1);
}

TEST_CASE("C62 channel area writes only the group that changed",
          "[c62][channels]")
{
    Flash f;
    c62_chanFlash_t fl = ops(f);
    auto a = area();
    channel_t ch = make(430000000, "Haut", 3);

    c62_chan_area_load(a.get(), &fl, legacy, nullptr);
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);
    f.erases = 0;

    REQUIRE(c62_chan_area_set(a.get(), 511, &ch) == 0);
    REQUIRE(a->dirty == (1u << (C62_CHAN_GROUPS - 1)));
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);
    REQUIRE(f.erases == 1);

    /* The same channel again changes nothing. */
    REQUIRE(c62_chan_area_set(a.get(), 511, &ch) == 0);
    REQUIRE(a->dirty == 0);

    REQUIRE(c62_chan_area_set(a.get(), 512, &ch) == -1);
    REQUIRE(c62_chan_area_delete(a.get(), 5) == 0);
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);

    auto b = area();
    c62_chan_area_load(b.get(), &fl, noLegacy, nullptr);
    REQUIRE(c62_chan_area_count(b.get()) == 3);
    REQUIRE(c62_chan_area_get(b.get(), 511, &ch) == 0);
    REQUIRE(std::string(ch.name) == "Haut");
    REQUIRE(ch.identity == 3);
    REQUIRE_FALSE(c62_chan_area_used(b.get(), 5));
}

TEST_CASE("C62 channel area keeps the older page after a failed write",
          "[c62][channels]")
{
    Flash f;
    c62_chanFlash_t fl = ops(f);
    auto a = area();
    channel_t ch = make(144800000, "APRS", 0);

    c62_chan_area_load(a.get(), &fl, legacy, nullptr);
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);

    /* Reset after the body, before the header. */
    REQUIRE(c62_chan_area_set(a.get(), 1, &ch) == 0);
    f.writes_left = 1;
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == -1);
    REQUIRE(a->dirty == 1u);

    auto b = area();
    c62_chan_area_load(b.get(), &fl, noLegacy, nullptr);
    REQUIRE_FALSE(b->migrated);
    REQUIRE(c62_chan_area_count(b.get()) == 3);
    REQUIRE_FALSE(c62_chan_area_used(b.get(), 1));

    /* The next write goes through. */
    f.writes_left = -1;
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);
    auto c = area();
    c62_chan_area_load(c.get(), &fl, noLegacy, nullptr);
    REQUIRE(c62_chan_area_count(c.get()) == 4);
    REQUIRE(c62_chan_area_used(c.get(), 1));
}

TEST_CASE("C62 channel area migrates again until group 0 is written",
          "[c62][channels]")
{
    Flash f;
    c62_chanFlash_t fl = ops(f);
    auto a = area();

    c62_chan_area_load(a.get(), &fl, legacy, nullptr);
    /* Reset in the middle: a few groups written, group 0 not. */
    f.writes_left = 6;
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == -1);
    REQUIRE((a->dirty & 1u) != 0);

    f.writes_left = -1;
    auto b = area();
    c62_chan_area_load(b.get(), &fl, legacy, nullptr);
    REQUIRE(b->migrated);
    REQUIRE(c62_chan_area_count(b.get()) == 3);
    REQUIRE(c62_chan_area_flush(b.get(), &fl) == 0);

    auto c = area();
    c62_chan_area_load(c.get(), &fl, noLegacy, nullptr);
    REQUIRE_FALSE(c->migrated);
    REQUIRE(c62_chan_area_count(c.get()) == 3);
}

TEST_CASE("C62 channel area ignores what the contacts left there",
          "[c62][channels]")
{
    Flash f;
    c62_chanFlash_t fl = ops(f);
    auto a = area();

    for (size_t i = 0; i < f.mem.size(); i++)
        f.mem[i] = (uint8_t)(i * 37u + 11u);
    c62_chan_area_load(a.get(), &fl, legacy, nullptr);
    REQUIRE(a->migrated);
    REQUIRE(c62_chan_area_count(a.get()) == 3);
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);

    auto b = area();
    c62_chan_area_load(b.get(), &fl, noLegacy, nullptr);
    REQUIRE(c62_chan_area_count(b.get()) == 3);
}

TEST_CASE("C62 channel area clear empties every channel", "[c62][channels]")
{
    Flash f;
    c62_chanFlash_t fl = ops(f);
    auto a = area();

    c62_chan_area_load(a.get(), &fl, legacy, nullptr);
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);
    c62_chan_area_clear(a.get());
    REQUIRE(c62_chan_area_count(a.get()) == 0);
    REQUIRE(c62_chan_area_flush(a.get(), &fl) == 0);

    auto b = area();
    c62_chan_area_load(b.get(), &fl, legacy, nullptr);
    REQUIRE_FALSE(b->migrated);
    REQUIRE(c62_chan_area_count(b.get()) == 0);
}
