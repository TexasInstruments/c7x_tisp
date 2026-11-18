// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_upSample.hpp"

/*
 * Natural-C reference of AUDIOLIB_upSample (zero insertion).
 * Strides are in elements. Only the first @p widthOut elements of each output row are written.
 */
void AUDIOLIB_upSample_cn(void    *pIn,
                          void    *pOut,
                          uint32_t data_type,
                          uint32_t upSampleRatio,
                          uint32_t phase,
                          uint32_t isInterleave,
                          size_t   inSamples,
                          size_t   inChannels,
                          size_t   strideIn,
                          size_t   strideOut);
