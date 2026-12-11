// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <cstring>
#include <dsplib.h>

#include <TISP_linkwitzRileyFilter.hpp>

DSPLIB_STATUS TISP_linkwitzRileyFilter_cn_init(uint32_t numStages,
                                               uint32_t numChannels,
                                               uint32_t dataSize,
                                               uint32_t dataPitch,
                                               float    sampleRate,
                                               float    smoothingTime,
                                               uint32_t biquadForm);
int32_t       TISP_linkwitzRileyFilter_cn_set(float    cutoff,
                                              uint32_t filterType,
                                              uint32_t order,
                                              float    sampleRate,
                                              uint32_t biquadForm,
                                              float    smoothingTime);
void          TISP_linkwitzRileyFilter_cn(void    *pIn,
                                          void    *pOut,
                                          size_t   strideIn,
                                          size_t   strideOut,
                                          uint32_t numChannels,
                                          uint32_t dataSize,
                                          uint32_t biquadForm,
                                          float    smoothingTime);
