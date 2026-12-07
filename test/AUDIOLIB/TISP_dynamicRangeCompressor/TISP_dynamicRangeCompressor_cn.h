// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_dynamicRangeCompressor.hpp"

void AUDIOLIB_dynamicRangeCompressor_cn_set(int32_t  samplingRate,
                                            float    rmsTime,
                                            float    thresholdDb,
                                            float    ratio,
                                            float    kneeDb,
                                            float    attackTime,
                                            float    releaseTime,
                                            float    makeupDb,
                                            uint32_t linkMode,
                                            uint32_t bypassMode,
                                            size_t   blockSize);
void AUDIOLIB_dynamicRangeCompressor_cn(void    *pIn,
                                        void    *pOut,
                                        uint32_t data_type,
                                        size_t   widthIn,
                                        size_t   heightIn,
                                        size_t   strideIn,
                                        size_t   strideOut,
                                        size_t   isInterleave,
                                        uint32_t levelDetector,
                                        uint32_t lookaheadSamples);
