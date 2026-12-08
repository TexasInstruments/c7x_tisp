// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_effectBlend.hpp"

void AUDIOLIB_effectBlend_cn_reset();
void AUDIOLIB_effectBlend_cn_set(int32_t samplingRate, float mix, uint32_t mixType, float smoothingTime);
void AUDIOLIB_effectBlend_cn(void    *pDry,
                             void    *pWet,
                             void    *pOut,
                             uint32_t data_type,
                             size_t   widthIn,
                             size_t   heightIn,
                             size_t   strideDry,
                             size_t   strideWet,
                             size_t   strideOut,
                             uint32_t isInterleave);
