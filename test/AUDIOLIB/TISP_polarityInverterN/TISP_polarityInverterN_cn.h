// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_polarityInverterN.hpp"

void AUDIOLIB_polarityInverterN_cn_set(const uint32_t *pIsInverted,
                                       float           smoothingTime,
                                       float           samplingRate,
                                       size_t          numChannels);
void AUDIOLIB_polarityInverterN_cn(void    *pIn,
                                   void    *pOut,
                                   uint32_t data_type,
                                   size_t   widthIn,
                                   size_t   heightIn,
                                   size_t   strideIn,
                                   size_t   strideOut,
                                   size_t   isInterleave);
