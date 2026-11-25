// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>

#include "TISP_pulseGenerator.hpp"

/*
 * Natural-C reference of AUDIOLIB_pulseGenerator. The sample counter starts at 0, persists across exec calls and
 * is not reset by set.
 */
typedef struct {
   int32_t periodSamples;
   int32_t onTimeSamples;
   int32_t isOn;
   int32_t count;
} TISP_pulseGenerator_cnState_t;

void TISP_pulseGenerator_cn_init(TISP_pulseGenerator_cnState_t *pState);

void TISP_pulseGenerator_cn_set(TISP_pulseGenerator_cnState_t *pState,
                                float                          period,
                                float                          onTime,
                                int32_t                        isOn,
                                int32_t                        samplingRate);

void AUDIOLIB_pulseGenerator_cn(TISP_pulseGenerator_cnState_t *pState, void *pOut, uint32_t data_type, size_t widthOut);
