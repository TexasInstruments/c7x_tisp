// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_frameStatistics.hpp"

void AUDIOLIB_frameStatistics_cn(void    *pIn,
                                 void    *pOut,
                                 void    *pOutIndex,
                                 uint32_t data_type,
                                 uint32_t statisticsType,
                                 size_t   widthIn,
                                 size_t   heightIn,
                                 size_t   strideIn);
