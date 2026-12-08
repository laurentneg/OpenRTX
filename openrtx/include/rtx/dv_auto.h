/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_AUTO_H
#define DV_AUTO_H

#ifdef __cplusplus
extern "C" {
#endif

/** What the Auto mode is receiving, for the display. */
enum dv_auto_heard
{
    DV_HEARD_NONE = 0,
    DV_HEARD_FM,
    DV_HEARD_DSTAR,
    DV_HEARD_NXDN,
    DV_HEARD_YSF,
    DV_HEARD_DMR
};

/**
 * \brief What the Auto mode receives now.
 *
 * @return one of enum dv_auto_heard.
 */
int dv_link_auto_heard(void);

#ifdef __cplusplus
}
#endif

#endif /* DV_AUTO_H */
