// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_blockSizeConverter.hpp"

void DSPLIB_blockSizeConverter_cn(void    *pIn,
                                  void    *pOut,
                                  void    *pOverlap,
                                  uint32_t dataType,
                                  size_t   numChannels,
                                  size_t   inSamples,
                                  size_t   outSamples,
                                  size_t   strideIn,
                                  size_t   strideOut,
                                  uint32_t isInterleave);
