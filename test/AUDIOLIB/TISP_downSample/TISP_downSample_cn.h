// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_downSample.hpp"

/*
 * Natural-C reference of AUDIOLIB_downSample (decimation).
 * Strides are in elements. Only the first ceil((inSamples - phase) / downSampleRatio) samples of each
 * channel are written.
 */
void AUDIOLIB_downSample_cn(void    *pIn,
                            void    *pOut,
                            uint32_t data_type,
                            uint32_t downSampleRatio,
                            uint32_t phase,
                            uint32_t isInterleave,
                            size_t   inSamples,
                            size_t   inChannels,
                            size_t   strideIn,
                            size_t   strideOut);
