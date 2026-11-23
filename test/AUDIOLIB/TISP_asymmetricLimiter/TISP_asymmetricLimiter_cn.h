// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_asymmetricLimiter.hpp"

void AUDIOLIB_asymmetricLimiter_cn(void    *pIn,
                                   void    *pOut,
                                   uint32_t data_type,
                                   float    lower,
                                   float    upper,
                                   size_t   widthIn,
                                   size_t   heightIn,
                                   size_t   strideIn,
                                   size_t   strideOut);
