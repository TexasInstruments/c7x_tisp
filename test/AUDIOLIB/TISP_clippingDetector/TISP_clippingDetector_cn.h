// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_clippingDetector.hpp"

void AUDIOLIB_clippingDetector_cn_set(int32_t samplingRate,
                                      float   thresholdDb,
                                      float   attackTime,
                                      float   releaseTime,
                                      float   holdTime,
                                      size_t  blockSize);
void AUDIOLIB_clippingDetector_cn(void    *pIn,
                                  void    *pOut,
                                  uint32_t data_type,
                                  size_t   widthIn,
                                  size_t   heightIn,
                                  size_t   strideIn,
                                  uint8_t  isInterleave);
