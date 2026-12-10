// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_sampleAndHold.hpp"

void DSPLIB_sampleAndHold_cn(void    *pIn,
                             void    *pTrig,
                             void    *pOut,
                             void    *pHeld,
                             uint32_t data_type,
                             size_t   numChannels,
                             size_t   numSamples,
                             size_t   trigChannels,
                             size_t   trigSamples,
                             size_t   strideIn,
                             size_t   strideTrig,
                             size_t   strideOut,
                             uint32_t isInterleave);
