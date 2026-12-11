/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <string.h>
#include <string>

extern "C" {
#include "core/identity.h"
}

static std::string field(const char *s, size_t n)
{
    return std::string(s, n);
}

static dvConfig_t globals()
{
    dvConfig_t dv;

    memset(&dv, 0, sizeof(dv));
    memcpy(dv.dstar_sfx, "ID51", 4);
    dv.nxdn_src = 1234;
    dv.dpmr_own = 7654321;
    return dv;
}

/* What threads.c builds before the identity: the channel's values. */
static dvConfig_t channelDv(uint16_t nxdn_src, uint32_t dpmr_own,
                            uint32_t dmr_my_id, bool dmr)
{
    dvConfig_t dv;

    memset(&dv, 0, sizeof(dv));
    dv.nxdn_src = nxdn_src;
    dv.dpmr_own = dmr ? dmr_my_id : dpmr_own;
    memset(dv.dstar_my, ' ', 8);
    memcpy(dv.dstar_my, "N0CALL", 6);
    memset(dv.ysf_src, ' ', 10);
    memcpy(dv.ysf_src, "N0CALL", 6);
    memset(dv.dstar_sfx, ' ', 4);
    return dv;
}

static identityTable_t migrated()
{
    identityTable_t t;
    dvConfig_t dv = globals();

    memset(&t, 0, sizeof(t));
    REQUIRE(identity_migrate(&t, "F4ABC", &dv, 2081234));
    return t;
}

TEST_CASE("Migration makes the global values identity 1 Default",
          "[identity]")
{
    identityTable_t t = migrated();
    char label[16];

    REQUIRE(t.flags == IDENTITY_TABLE_VALID);
    REQUIRE(t.def == 0);
    REQUIRE(identity_count(&t) == 1);
    identity_label(&t.ids[0], label, sizeof(label));
    REQUIRE(std::string(label) == "Default");
    REQUIRE(std::string(t.ids[0].callsign) == "F4ABC");
    REQUIRE(field(t.ids[0].dstar_sfx, 4) == "ID51");
    REQUIRE(t.ids[0].dmr_id == 2081234);
    REQUIRE(t.ids[0].nxdn_src == 1234);
    REQUIRE(t.ids[0].dpmr_own == 7654321);

    /* A valid table is not migrated again. */
    dvConfig_t dv = globals();
    strcpy(t.ids[0].callsign, "F4XYZ");
    REQUIRE_FALSE(identity_migrate(&t, "F4ABC", &dv, 1));
    REQUIRE(std::string(t.ids[0].callsign) == "F4XYZ");

    /* A default identity left empty takes the global callsign and ID. */
    memset(t.ids[0].callsign, 0, sizeof(t.ids[0].callsign));
    t.ids[0].dmr_id = 0;
    REQUIRE(identity_migrate(&t, "F4ABC", &dv, 2087777));
    REQUIRE(std::string(t.ids[0].callsign) == "F4ABC");
    REQUIRE(t.ids[0].dmr_id == 2087777);
    REQUIRE_FALSE(identity_migrate(&t, "F4ABC", &dv, 2087777));
}

TEST_CASE("One identity changes nothing on the air", "[identity]")
{
    identityTable_t t = migrated();
    identity_t id;

    /* Channel 0 (default identity), channel values left to it. */
    identity_resolve(&t, 0, &id);
    dvConfig_t dv = channelDv(0, 0, 2081234, false);
    identity_applyDv(&dv, &id, false);
    REQUIRE(field(dv.dstar_my, 8) == "F4ABC   ");
    REQUIRE(field(dv.ysf_src, 10) == "F4ABC     ");
    REQUIRE(field(dv.dstar_sfx, 4) == "ID51");
    REQUIRE(dv.nxdn_src == 1234);
    REQUIRE(dv.dpmr_own == 7654321);

    /* DMR: the DMR ID of the identity, the same as the radio's. */
    dv = channelDv(0, 0, 2081234, true);
    identity_applyDv(&dv, &id, true);
    REQUIRE(dv.dpmr_own == 2081234);

    /* A channel identity out of range or unused is the default. */
    REQUIRE(identity_index(&t, 5) == 0);
    REQUIRE(identity_index(&t, 200) == 0);
}

TEST_CASE("The identity gives the own IDs, then the default",
          "[identity]")
{
    identityTable_t t = migrated();
    identity_t id;

    /* Identity 2: own callsign and DMR ID, NXDN and dPMR left empty. */
    identity_t *club = &t.ids[1];
    memcpy(club->label, "Club", 4);
    memcpy(club->callsign, "F8KXX", 5);
    memset(club->dstar_sfx, ' ', 4);
    club->dmr_id = 2089999;
    club->used = 1;

    identity_resolve(&t, 2, &id);
    REQUIRE(std::string(id.callsign, 5) == "F8KXX");
    REQUIRE(field(id.dstar_sfx, 4) == "ID51");    /* from Default */
    REQUIRE(id.nxdn_src == 1234);                  /* from Default */

    dvConfig_t dv = channelDv(0, 0, 2081234, true);
    identity_applyDv(&dv, &id, true);
    REQUIRE(dv.dpmr_own == 2089999);
    REQUIRE(field(dv.dstar_my, 8) == "F8KXX   ");

    /*
     * A channel's own NXDN source and dPMR ID are not used any more:
     * the identity's are sent (12252 left on a channel, 12152 sent).
     */
    id.nxdn_src = 12152;
    id.dpmr_own = 1000002;
    dv = channelDv(12252, 1000001, 0, false);
    identity_applyDv(&dv, &id, false);
    REQUIRE(dv.nxdn_src == 12152);
    REQUIRE(dv.dpmr_own == 1000002);

    /* None in the identity nor in the default: 0 is sent. */
    id.nxdn_src = 0;
    id.dpmr_own = 0;
    dv = channelDv(12252, 1000001, 0, false);
    identity_applyDv(&dv, &id, false);
    REQUIRE(dv.nxdn_src == 0);
    REQUIRE(dv.dpmr_own == 0);
    identity_resolve(&t, 2, &id);

    /* The default can move: channels at 0 follow it. */
    t.def = 1;
    identity_resolve(&t, 0, &id);
    REQUIRE(std::string(id.callsign, 5) == "F8KXX");
    identity_resolve(&t, 1, &id);
    REQUIRE(std::string(id.callsign) == "F4ABC");
}

TEST_CASE("A damaged table is repaired", "[identity]")
{
    identityTable_t t = migrated();

    t.def = 7;              /* unused slot */
    t.ids[3].used = 0x5A;   /* garbage */
    identity_sanitize(&t);
    REQUIRE(t.def == 0);
    REQUIRE(identity_count(&t) == 1);

    identityTable_t empty;
    memset(&empty, 0xFF, sizeof(empty));
    empty.flags = IDENTITY_TABLE_VALID;
    identity_sanitize(&empty);
    REQUIRE(identity_count(&empty) == 1);
    REQUIRE(empty.ids[empty.def].used == 1);
}

TEST_CASE("DMR sends the identity's DMR ID, dPMR its dPMR ID", "[identity]")
{
    identityTable_t t = migrated();
    identity_t id;

    /* Distinct DMR ID and dPMR ID in the channel's identity. */
    identity_t *b = &t.ids[2];
    memcpy(b->label, "Both", 4);
    b->dmr_id = 2085555;
    b->dpmr_own = 1112223;
    b->used = 1;
    identity_resolve(&t, 3, &id);

    /*
     * DMR: dv_link.c takes the LC source (and the private call match)
     * from dv.dpmr_own, which threads.c fills with the radio DMR ID.
     */
    dvConfig_t dv = channelDv(0, 0, 2081234, true);
    identity_applyDv(&dv, &id, true);
    REQUIRE(dv.dpmr_own == 2085555);
    REQUIRE(dv.dpmr_own != 1112223);

    /* dPMR: the dPMR ID, not the DMR ID. */
    dv = channelDv(0, 0, 0, false);
    identity_applyDv(&dv, &id, false);
    REQUIRE(dv.dpmr_own == 1112223);

    /* DMR identity without a DMR ID: the default identity's. */
    b->dmr_id = 0;
    identity_resolve(&t, 3, &id);
    dv = channelDv(0, 0, 2081234, true);
    identity_applyDv(&dv, &id, true);
    REQUIRE(dv.dpmr_own == 2081234);
}
