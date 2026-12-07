// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>

/* Natural C reference: replaces every sample that is not zero or normal (subnormal, Inf, NaN) by replaceValue
 * (cast to the data type) and adds their number to *replacedCount; the caller zeroes the counter. */
void AUDIOLIB_numericExceptionHandler_cn(void    *pIn,
                                         void    *pOut,
                                         uint32_t data_type,
                                         double   replaceValue,
                                         size_t   widthIn,
                                         size_t   heightIn,
                                         size_t   strideIn,
                                         size_t   strideOut,
                                         uint32_t *replacedCount);
