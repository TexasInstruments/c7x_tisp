// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_noiseGate.hpp"

void AUDIOLIB_noiseGate_cn_set(int32_t  samplingRate,
                               uint32_t levelDetector,
                               float    rmsTime,
                               float    thresholdDb,
                               float    deltaDb,
                               float    holdTime,
                               float    attackTime,
                               float    releaseTime,
                               float    openTime,
                               float    closeTime,
                               float    floorGain,
                               uint32_t bypassMode,
                               size_t   blockSize);
void AUDIOLIB_noiseGate_cn(void    *pIn,
                           void    *pOut,
                           uint32_t data_type,
                           size_t   widthIn,
                           size_t   heightIn,
                           size_t   strideIn,
                           size_t   strideOut,
                           uint32_t levelDetector,
                           uint32_t lookaheadSamples);
