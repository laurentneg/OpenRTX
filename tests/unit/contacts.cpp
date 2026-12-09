/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stdint.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

extern "C" {
#include "core/contacts.h"
#include "interfaces/contacts_store.h"
}

/*
 * Storage in RAM. The image is built here as scripts/c62_contacts.py
 * builds it; the journal behaves like NOR flash (writes only clear bits).
 */
static std::vector<uint8_t> image;
static std::vector<uint8_t> journal(0x4000, 0xFF);
static unsigned erases;

extern "C" {

uint32_t contacts_storeSize(enum contactsArea area)
{
    return area == CONTACTS_JOURNAL ? (uint32_t)journal.size() : 0x8C000;
}

int contacts_storeRead(enum contactsArea area, uint32_t off, void *buf,
                       size_t len)
{
    std::vector<uint8_t> &v = (area == CONTACTS_JOURNAL) ? journal : image;
    uint8_t *p = (uint8_t *)buf;
    for (size_t i = 0; i < len; i++)
        p[i] = (off + i < v.size()) ? v[off + i] : 0xFF;
    return 0;
}

int contacts_storeWrite(uint32_t off, const void *buf, size_t len)
{
    REQUIRE((off % 4) == 0);
    REQUIRE((len % 4) == 0);
    REQUIRE(off + len <= journal.size());
    const uint8_t *p = (const uint8_t *)buf;
    for (size_t i = 0; i < len; i++)
        journal[off + i] &= p[i];
    return 0;
}

int contacts_storeErase(uint32_t off, size_t len)
{
    REQUIRE((off % CONTACTS_STORE_PAGE) == 0);
    REQUIRE(off + len <= journal.size());
    std::fill(journal.begin() + off, journal.begin() + off + len, 0xFF);
    erases++;
    return 0;
}

}

struct Rec {
    uint32_t id;
    uint8_t mode;
    uint8_t flags;
    std::string call, name, city;
};

static void put(std::vector<uint8_t> &v, const std::string &s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        v.push_back(i < s.size() ? (uint8_t)s[i] : 0);
}

static void put32(std::vector<uint8_t> &v, uint32_t x)
{
    for (int i = 0; i < 4; i++)
        v.push_back((uint8_t)(x >> (8 * i)));
}

static uint32_t crc32(const uint8_t *p, size_t len)
{
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
    }
    return crc ^ 0xFFFFFFFF;
}

static std::string call8(const std::string &s)
{
    std::string c = s;
    c.resize(8, '\0');
    return c;
}

static void buildImage(std::vector<Rec> recs)
{
    std::sort(recs.begin(), recs.end(), [](const Rec &a, const Rec &b) {
        if (a.mode != b.mode)
            return a.mode < b.mode;
        if (a.id != b.id)
            return a.id < b.id;
        return call8(a.call) < call8(b.call);
    });

    std::vector<uint8_t> body;
    for (const Rec &r : recs) {
        put32(body, r.id);
        body.push_back(r.mode);
        body.push_back(r.flags);
        put(body, r.call, 8);
        put(body, r.name, 16);
        put(body, r.city, 12);
    }

    std::vector<uint16_t> idx(recs.size());
    for (size_t i = 0; i < idx.size(); i++)
        idx[i] = (uint16_t)i;
    std::stable_sort(idx.begin(), idx.end(), [&](uint16_t a, uint16_t b) {
        const Rec &x = recs[a], &y = recs[b];
        if (call8(x.call) != call8(y.call))
            return call8(x.call) < call8(y.call);
        if (x.mode != y.mode)
            return x.mode < y.mode;
        return x.id < y.id;
    });
    uint32_t idx_off = 32 + (uint32_t)body.size();
    for (uint16_t i : idx) {
        body.push_back((uint8_t)i);
        body.push_back((uint8_t)(i >> 8));
    }

    image.clear();
    put(image, "OCDB", 4);
    image.push_back(1); image.push_back(0);
    image.push_back(42); image.push_back(0);
    put32(image, (uint32_t)recs.size());
    put32(image, 32);
    put32(image, idx_off);
    image.push_back(1); image.push_back(0);
    image.push_back(0); image.push_back(0);
    put32(image, crc32(body.data(), body.size()));
    put32(image, 0);
    image.insert(image.end(), body.begin(), body.end());
}

static const std::vector<Rec> sample = {
    {2081234, CONTACT_DMR, 0, "F4ABC", "Jerome", "Toulouse"},
    {208, CONTACT_DMR, CONTACT_GROUP, "FRANCE", "France", ""},
    {3100001, CONTACT_DMR, 0, "W1AW", "Hiram", "Newington"},
    {12345, CONTACT_NXDN, 0, "F4ABC", "Jerome", "Toulouse"},
    {0, CONTACT_DSTAR, 0, "F4ABC", "Jerome", "Toulouse"},
    {0, CONTACT_YSF, 0, "F4XYZ", "Anne", "Lyon"},
    {2085555, CONTACT_DMR, 0, "F4AAA", "Alain", "Paris"},
};

static void fresh(const std::vector<Rec> &recs)
{
    buildImage(recs);
    std::fill(journal.begin(), journal.end(), 0xFF);
    erases = 0;
    contacts_reload();
}

static std::vector<std::string> listCalls(const char *prefix)
{
    std::vector<std::string> out;
    uint32_t n = contacts_select(prefix);
    for (uint32_t i = 0; i < n; i++) {
        dbContact_t c;
        REQUIRE(contacts_selected(i, &c));
        out.push_back(std::string(c.call) + "/" + contacts_modeName(c.mode));
    }
    dbContact_t c;
    REQUIRE_FALSE(contacts_selected(n, &c));
    return out;
}

TEST_CASE("Contacts are found by mode and id", "[contacts]")
{
    fresh(sample);
    dbContact_t c;

    REQUIRE(contacts_imported() == sample.size());
    REQUIRE(contacts_findById(CONTACT_DMR, 2081234, &c));
    REQUIRE(std::string(c.call) == "F4ABC");
    REQUIRE(std::string(c.name) == "Jerome");
    REQUIRE(std::string(c.city) == "Toulouse");
    REQUIRE(contacts_findById(CONTACT_DMR, 208, &c));
    REQUIRE(c.flags == CONTACT_GROUP);
    REQUIRE(contacts_findById(CONTACT_NXDN, 12345, &c));
    REQUIRE(c.mode == CONTACT_NXDN);
    REQUIRE_FALSE(contacts_findById(CONTACT_NXDN, 2081234, &c));
    REQUIRE_FALSE(contacts_findById(CONTACT_DMR, 12345, &c));
    REQUIRE(contacts_findById(CONTACT_ANY_MODE, 12345, &c));
    REQUIRE_FALSE(contacts_findById(CONTACT_DMR, 0, &c));
}

TEST_CASE("Contacts are found by callsign", "[contacts]")
{
    fresh(sample);
    dbContact_t c;

    REQUIRE(contacts_findByCall(CONTACT_DSTAR, "f4abc", &c));
    REQUIRE(c.mode == CONTACT_DSTAR);
    REQUIRE(contacts_findByCall(CONTACT_NXDN, "F4ABC", &c));
    REQUIRE(c.mode == CONTACT_NXDN);
    REQUIRE(contacts_findByCall(CONTACT_DPMR, "F4ABC", &c));
    REQUIRE(std::string(c.name) == "Jerome");
    REQUIRE(contacts_findByCall(CONTACT_ANY_MODE, "F4XYZ", &c));
    REQUIRE(c.mode == CONTACT_YSF);
    REQUIRE_FALSE(contacts_findByCall(CONTACT_ANY_MODE, "F4AB", &c));
    REQUIRE_FALSE(contacts_findByCall(CONTACT_ANY_MODE, "", &c));
}

TEST_CASE("Contacts are listed by callsign prefix", "[contacts]")
{
    fresh(sample);

    std::vector<std::string> all = listCalls("");
    REQUIRE(all.size() == sample.size());
    REQUIRE(all.front() == "F4AAA/DMR");
    REQUIRE(all.back() == "W1AW/DMR");
    REQUIRE(listCalls("F4A").size() == 4);
    REQUIRE(listCalls("f4x") == std::vector<std::string>{"F4XYZ/C4FM"});
    REQUIRE(listCalls("Z").empty());
}

TEST_CASE("Contacts edited on the radio survive a reload", "[contacts]")
{
    fresh(sample);
    dbContact_t c, old;

    // Add one, rename an imported one, change the id of another, delete
    // a fourth.
    dbContact_t add = {2087777, CONTACT_DMR, 0, "F4NEW", "Paul", "Nice"};
    REQUIRE(contacts_save(&add, NULL) == 0);

    REQUIRE(contacts_findById(CONTACT_DMR, 208, &old));
    c = old;
    strcpy(c.name, "France TG");
    REQUIRE(contacts_save(&c, &old) == 0);

    REQUIRE(contacts_findById(CONTACT_DMR, 2085555, &old));
    c = old;
    c.id = 2086666;
    REQUIRE(contacts_save(&c, &old) == 0);

    REQUIRE(contacts_findById(CONTACT_DMR, 3100001, &old));
    REQUIRE(contacts_delete(&old) == 0);

    for (int pass = 0; pass < 2; pass++) {
        INFO("pass " << pass);
        REQUIRE(contacts_findById(CONTACT_DMR, 2087777, &c));
        REQUIRE(std::string(c.call) == "F4NEW");
        REQUIRE(contacts_findById(CONTACT_DMR, 208, &c));
        REQUIRE(std::string(c.name) == "France TG");
        REQUIRE_FALSE(contacts_findById(CONTACT_DMR, 2085555, &c));
        REQUIRE(contacts_findById(CONTACT_DMR, 2086666, &c));
        REQUIRE_FALSE(contacts_findById(CONTACT_DMR, 3100001, &c));
        REQUIRE_FALSE(contacts_findByCall(CONTACT_ANY_MODE, "W1AW", &c));
        REQUIRE(contacts_findByCall(CONTACT_DMR, "F4AAA", &c));
        REQUIRE(c.id == 2086666);

        // Radio contacts first, then the imported ones; each once.
        std::vector<std::string> all = listCalls("");
        REQUIRE(all.size() == sample.size());
        REQUIRE(std::count(all.begin(), all.end(), "W1AW/DMR") == 0);
        REQUIRE(std::count(all.begin(), all.end(), "FRANCE/DMR") == 1);
        REQUIRE(std::count(all.begin(), all.end(), "F4AAA/DMR") == 1);
        REQUIRE(all[0] == "F4AAA/DMR");
        REQUIRE(all[1] == "F4NEW/DMR");
        REQUIRE(all[2] == "FRANCE/DMR");
        REQUIRE(listCalls("F4A") == (std::vector<std::string>{
                    "F4AAA/DMR", "F4ABC/DMR", "F4ABC/NXDN",
                    "F4ABC/DSTR"}));

        contacts_reload();
    }

    // The new id is one entry, the old one a deletion.
    REQUIRE(contacts_edited() == 5);
}

TEST_CASE("A contact added then deleted on the radio is gone", "[contacts]")
{
    fresh(sample);
    dbContact_t add = {0, CONTACT_M17, 0, "F4M17", "", ""};
    dbContact_t c;

    REQUIRE(contacts_save(&add, NULL) == 0);
    REQUIRE(contacts_findByCall(CONTACT_M17, "F4M17", &c));
    REQUIRE(contacts_delete(&add) == 0);
    REQUIRE(contacts_edited() == 0);
    contacts_reload();
    REQUIRE(contacts_edited() == 0);
    REQUIRE_FALSE(contacts_findByCall(CONTACT_ANY_MODE, "F4M17", &c));
}

TEST_CASE("The journal is compacted when a bank fills", "[contacts]")
{
    fresh(sample);
    dbContact_t c = {9000001, CONTACT_DMR, 0, "F4LOOP", "Edit", ""};

    // 400 edits of the same contact fill a 170-entry bank twice over.
    for (int i = 0; i < 400; i++) {
        snprintf(c.name, sizeof(c.name), "Edit %d", i);
        REQUIRE(contacts_save(&c, NULL) == 0);
    }
    REQUIRE(erases >= 4);

    contacts_reload();
    dbContact_t got;
    REQUIRE(contacts_findById(CONTACT_DMR, 9000001, &got));
    REQUIRE(std::string(got.name) == "Edit 399");
    REQUIRE(contacts_edited() == 1);
}

TEST_CASE("The overlay refuses edits when full", "[contacts]")
{
    fresh(sample);
    dbContact_t c = {0, CONTACT_DMR, 0, "", "", ""};

    for (uint32_t i = 0; i < CONTACTS_OVERLAY_MAX; i++) {
        c.id = 100000 + i;
        snprintf(c.call, sizeof(c.call), "X%u", i);
        REQUIRE(contacts_save(&c, NULL) == 0);
    }
    c.id = 99;
    REQUIRE(contacts_save(&c, NULL) == -1);

    dbContact_t old;
    REQUIRE(contacts_findById(CONTACT_DMR, 100000, &old));
    REQUIRE(contacts_delete(&old) == 0);
    REQUIRE(contacts_save(&c, NULL) == 0);

    contacts_reload();
    REQUIRE(contacts_edited() == CONTACTS_OVERLAY_MAX);
    REQUIRE(listCalls("").size() ==
            sample.size() + CONTACTS_OVERLAY_MAX);
}

TEST_CASE("A damaged image is ignored, radio contacts still work",
          "[contacts]")
{
    fresh(sample);
    image[40] ^= 1;
    contacts_reload();
    dbContact_t c;

    REQUIRE(contacts_imported() == 0);
    REQUIRE_FALSE(contacts_findById(CONTACT_DMR, 2081234, &c));
    dbContact_t add = {2087777, CONTACT_DMR, 0, "F4NEW", "Paul", "Nice"};
    REQUIRE(contacts_save(&add, NULL) == 0);
    contacts_reload();
    REQUIRE(contacts_findById(CONTACT_DMR, 2087777, &c));
    REQUIRE(listCalls("").size() == 1);
}
