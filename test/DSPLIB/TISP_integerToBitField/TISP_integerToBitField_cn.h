// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_integerToBitField.hpp"

void DSPLIB_integerToBitField_cn(void    *pIn,
                                 void    *pOut,
                                 uint32_t data_type,
                                 uint32_t numBits,
                                 uint32_t bitOrder,
                                 size_t   widthIn,
                                 size_t   heightIn,
                                 size_t   strideIn,
                                 size_t   strideOut);
