// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstdint>
#include <cstdio>

/**
 * @brief Maps the 16 DRU completion events to free C7x interrupts taken from the HwiP pool.
 *
 * Safe to call repeatedly: channels that are already set up are skipped, failed ones are retried.
 *
 * @return SystemP_SUCCESS (0) if all channels are set up, SystemP_FAILURE otherwise. On failure the
 *         unconfigured channels must not be used for DMA.
 */
int32_t App_dmautilsClecInitDru();

namespace TISP {
void appC7xClecInitDru(void);

int32_t test_sciclientDmscGetVersion(char *version_str, uint32_t version_str_size);

} // namespace TISP
