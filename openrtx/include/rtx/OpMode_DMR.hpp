/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPMODE_DMR_H
#define OPMODE_DMR_H

#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "rtx/OpMode.hpp"

/**
 * DMR: Super62 demod/link for receive (flat 48 kHz discriminator), OpenRTX
 * dv_link for transmit (channel TG/CC/TS and mbevocoder).
 */
#ifdef CONFIG_DMR_TX
#ifdef CONFIG_VOX
bool dmrTxVox(const rtxStatus_t *rtx, bool busy);
void dmrTxVoxOff(void);
#endif
#ifdef CONFIG_ROGER_BEEP
void dmrTxTalkPermit(uint8_t style);
#endif
#endif

class OpMode_DMR : public OpMode
{
public:
    OpMode_DMR();
    ~OpMode_DMR();

    virtual void enable() override;
    virtual void disable() override;
    virtual void update(rtxStatus_t *const status, const bool newCfg) override;

    virtual opmode getID() override
    {
        return OPMODE_DMR;
    }

    /**
     * A DMR signal is locked or a call is heard (scan and dual watch).
     */
    virtual bool rxSquelchOpen() override;

private:
    void reset();
    void startSampling();
    void stopSampling();
    void applyFilter(const rtxStatus_t *rtx);
    void enterDvTx(rtxStatus_t *rtx);
    void leaveDvTx(void);

    bool startRx;
    bool startTx;        // Super62 TX path (CONFIG_DMR_TX)
    bool dvTx;           // OpenRTX dv_io TX path
    unsigned dataErrors;
    size_t settle;
    uint32_t freq;
    pathId basebandPath;
    streamId basebandId;
};

#endif /* OPMODE_DMR_H */
