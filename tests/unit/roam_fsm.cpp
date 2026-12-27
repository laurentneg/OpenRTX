/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstring>

extern "C" {
#include "core/roam_fsm.h"
#include "core/scan_banks.h"
}

static roamInput_t quiet(long long now, int16_t rssi)
{
    roamInput_t in;

    std::memset(&in, 0, sizeof(in));
    in.now = now;
    in.rssi = rssi;
    return in;
}

/* Run quiet ticks of 25 ms until an action or the end. */
static roamAction_t run(roamFsm_t *f, long long &now, long long until,
                        int16_t rssi)
{
    for (; now < until; now += 25)
    {
        roamInput_t in = quiet(now, rssi);
        roamAction_t a = roam_fsm_step(f, &in);

        if (a != ROAM_ACT_NONE)
            return a;
    }
    return ROAM_ACT_NONE;
}

TEST_CASE("Roaming: a bank selected takes the strongest", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    int16_t dbm[4] = { -100, -80, -82, -120 };

    roam_fsm_defaults(&cfg);
    REQUIRE(roam_fsm_start(&f, &cfg, 4, 0, true, 0) == ROAM_ACT_PROBE);
    REQUIRE(f.phase == ROAM_PROBE);
    REQUIRE(f.why == ROAM_WHY_START);
    /* No margin asked at the start: -80 beats -82. */
    REQUIRE(roam_fsm_pick(&f, dbm, 100) == 1);
    REQUIRE(f.cur == 1);
    REQUIRE(f.phase == ROAM_LISTEN);
}

TEST_CASE("Roaming: one channel or a channel picked does not probe",
          "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;

    roam_fsm_defaults(&cfg);
    REQUIRE(roam_fsm_start(&f, &cfg, 1, 0, true, 0) == ROAM_ACT_NONE);
    REQUIRE(f.phase == ROAM_IDLE);
    REQUIRE(roam_fsm_start(&f, &cfg, 3, 2, false, 0) == ROAM_ACT_NONE);
    REQUIRE(f.phase == ROAM_LISTEN);
    REQUIRE(f.cur == 2);
}

TEST_CASE("Roaming: periodic check with hysteresis", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    long long now = 0;

    roam_fsm_defaults(&cfg);
    roam_fsm_start(&f, &cfg, 3, 0, false, 0);

    /* Good signal: nothing before 30 s. */
    REQUIRE(run(&f, now, 29900, -70) == ROAM_ACT_NONE);
    REQUIRE(run(&f, now, 31000, -70) == ROAM_ACT_PROBE);
    REQUIRE(f.why == ROAM_WHY_PERIODIC);

    /* 5 dB better is not enough. */
    {
        int16_t dbm[3] = { -75, -70, -90 };

        REQUIRE(roam_fsm_pick(&f, dbm, now) == 0);
    }
    REQUIRE(run(&f, now, now + 29000, -70) == ROAM_ACT_NONE);
    REQUIRE(run(&f, now, now + 2000, -70) == ROAM_ACT_PROBE);
    /* 6 dB better: move. */
    {
        int16_t dbm[3] = { -76, -70, -90 };

        REQUIRE(roam_fsm_pick(&f, dbm, now) == 1);
        REQUIRE(f.moves == 1);
    }
}

TEST_CASE("Roaming: never during voice, nor right after", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    long long now = 0;

    roam_fsm_defaults(&cfg);
    roam_fsm_start(&f, &cfg, 2, 0, false, 0);

    /* A call from 25 s to 40 s, weak and losing sync all along. */
    REQUIRE(run(&f, now, 25000, -70) == ROAM_ACT_NONE);
    for (; now < 40000; now += 25)
    {
        roamInput_t in = quiet(now, -118);

        in.voice = true;
        in.losses = (now % 1000 == 0) ? 1 : 0;
        REQUIRE(roam_fsm_step(&f, &in) == ROAM_ACT_NONE);
    }
    /* Quiet 2 s after the call, then the overdue check. */
    REQUIRE(run(&f, now, 41975, -70) == ROAM_ACT_NONE);
    REQUIRE(run(&f, now, 42100, -70) == ROAM_ACT_PROBE);
}

TEST_CASE("Roaming: PTT ends a probe and stays", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    roamInput_t in;

    roam_fsm_defaults(&cfg);
    roam_fsm_start(&f, &cfg, 2, 1, true, 0);
    in = quiet(10, -70);
    in.ptt = true;
    REQUIRE(roam_fsm_step(&f, &in) == ROAM_ACT_ABORT);
    REQUIRE(f.phase == ROAM_LISTEN);
    REQUIRE(f.cur == 1);
}

TEST_CASE("Roaming: weak signal checks sooner, then less often", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    long long now = 0;
    int16_t same[2] = { -115, -114 };

    roam_fsm_defaults(&cfg);
    roam_fsm_start(&f, &cfg, 2, 0, false, 0);

    /* Grace 3 s, then weak 3 s, past the 5 s retry gap. */
    REQUIRE(run(&f, now, 5900, -115) == ROAM_ACT_NONE);
    REQUIRE(run(&f, now, 7000, -115) == ROAM_ACT_PROBE);
    REQUIRE(f.why == ROAM_WHY_WEAK);
    roam_fsm_pick(&f, same, now);
    REQUIRE(f.retry == 10000);

    /* Nothing better: the next weak check waits 10 s. */
    {
        long long t0 = now;

        REQUIRE(run(&f, now, t0 + 9900, -115) == ROAM_ACT_NONE);
        REQUIRE(run(&f, now, t0 + 10100, -115) == ROAM_ACT_PROBE);
    }
    roam_fsm_pick(&f, same, now);
    REQUIRE(f.retry == 20000);
    {
        long long t0 = now;

        REQUIRE(run(&f, now, t0 + 19900, -115) == ROAM_ACT_NONE);
        REQUIRE(run(&f, now, t0 + 20100, -115) == ROAM_ACT_PROBE);
    }
    roam_fsm_pick(&f, same, now);
    REQUIRE(f.retry == 30000);    /* capped at the check */
}

TEST_CASE("Roaming: sync losses start a check", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    long long now = 0;
    roamInput_t in;

    roam_fsm_defaults(&cfg);
    roam_fsm_start(&f, &cfg, 2, 0, false, 0);

    /* Losses during the grace after the tune are not counted. */
    in = quiet(1000, -80);
    in.losses = 3;
    REQUIRE(roam_fsm_step(&f, &in) == ROAM_ACT_NONE);
    REQUIRE(f.loss_n == 0);

    /* Two losses 6 s apart, a third 6 s later: the first has expired. */
    now = 6000;
    REQUIRE(run(&f, now, 6000, -80) == ROAM_ACT_NONE);
    for (long long t : { 6000LL, 12000LL, 18000LL })
    {
        in = quiet(t, -80);
        in.losses = 1;
        REQUIRE(roam_fsm_step(&f, &in) == ROAM_ACT_NONE);
    }
    REQUIRE(f.loss_n == 2);

    /* Three within 10 s: check, good signal or not. */
    in = quiet(19000, -80);
    in.losses = 1;
    REQUIRE(roam_fsm_step(&f, &in) == ROAM_ACT_PROBE);
    REQUIRE(f.why == ROAM_WHY_SYNC);
}

TEST_CASE("Roaming: nothing taken under the floor", "[roam]")
{
    roamCfg_t cfg;
    roamFsm_t f;
    int16_t dbm[3] = { -130, -127, -130 };

    roam_fsm_defaults(&cfg);
    roam_fsm_start(&f, &cfg, 3, 0, true, 0);
    REQUIRE(roam_fsm_pick(&f, dbm, 50) == 0);
}

TEST_CASE("Roaming: banks made before it do not roam", "[roam][banks]")
{
    scanBankTable_t t;

    /* A table saved by the firmware before roaming: byte 11 zero. */
    std::memset(&t, 0, sizeof(t));
    std::memcpy(t.b[0].label, "Relais", 6);
    t.b[0].used = 1;
    scan_bank_set(&t.b[0], 4, true);
    REQUIRE(scan_bank_roam(&t.b[0]) == 0);
    REQUIRE(scan_bank_weak_dbm(scan_bank_weak(&t.b[0])) == -110);
    REQUIRE(scan_banks_roam_slot(&t, 4, SCAN_BANK_MAX) == SCAN_BANK_MAX);

    /* Unknown codes read as no roaming. */
    t.b[0].flags = 0x0F;
    REQUIRE(scan_bank_roam(&t.b[0]) == 0);

    /* The byte is the one after "used", the layout is the same. */
    REQUIRE(sizeof(scanBank_t) == 76);
    REQUIRE(offsetof(scanBank_t, flags) == 11);
    REQUIRE(sizeof(scanBankTable_t) == 32 * 76 + 68);
}

TEST_CASE("Roaming: bank settings and the bank of a channel",
          "[roam][banks]")
{
    scanBankTable_t t;

    std::memset(&t, 0, sizeof(t));
    for (uint8_t s = 0; s < 3; s++)
        t.b[s].used = 1;
    scan_bank_set(&t.b[0], 4, true);
    scan_bank_set(&t.b[1], 4, true);
    scan_bank_set(&t.b[2], 9, true);

    scan_bank_set_roam(&t.b[1], 1);
    scan_bank_set_weak(&t.b[1], 3);
    REQUIRE(scan_bank_roam(&t.b[1]) == 1);
    REQUIRE(scan_bank_roam_ms(1) == 30000);
    REQUIRE(scan_bank_weak_dbm(scan_bank_weak(&t.b[1])) == -115);
    /* Setting one keeps the other. */
    scan_bank_set_roam(&t.b[1], 3);
    REQUIRE(scan_bank_weak(&t.b[1]) == 3);
    REQUIRE(scan_bank_roam_ms(scan_bank_roam(&t.b[1])) == 60000);

    /* All channels: the first roaming bank holding the channel. */
    REQUIRE(scan_banks_roam_slot(&t, 4, SCAN_BANK_MAX) == 1);
    REQUIRE(scan_banks_roam_slot(&t, 9, SCAN_BANK_MAX) == SCAN_BANK_MAX);
    /* A bank selected: only that one. */
    REQUIRE(scan_banks_roam_slot(&t, 4, 0) == SCAN_BANK_MAX);
    REQUIRE(scan_banks_roam_slot(&t, 4, 1) == 1);

    /* The order shown: Off 15 s 30 s 60 s 2 min, and back. */
    REQUIRE(scan_bank_roam_ms(scan_bank_roam_next(0, 1)) == 15000);
    REQUIRE(scan_bank_roam_ms(scan_bank_roam_next(2, 1)) == 30000);
    REQUIRE(scan_bank_roam_next(4, 1) == 0);
    REQUIRE(scan_bank_roam_next(0, -1) == 4);
    REQUIRE(scan_bank_weak_dbm(scan_bank_weak_next(0, 1)) == -105);
    REQUIRE(scan_bank_weak_dbm(scan_bank_weak_next(0, -1)) == -115);
}
