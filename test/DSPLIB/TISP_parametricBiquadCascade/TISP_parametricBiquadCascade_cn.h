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

#include <TISP_parametricBiquadCascade.hpp>

DSPLIB_STATUS TISP_parametricBiquadCascade_cn_init(uint32_t numStages,
                                                   uint32_t numChannels,
                                                   uint32_t enableNChCoeffs,
                                                   uint32_t dataSize,
                                                   uint32_t dataPitch,
                                                   float    sampleRate,
                                                   float    smoothingTime,
                                                   uint32_t biquadForm);
int32_t       TISP_parametricBiquadCascade_cn_set(const int32_t *pFilterType,
                                                  const float   *pFreq,
                                                  const float   *pGain,
                                                  const float   *pQ,
                                                  uint32_t       numSets,
                                                  uint32_t       numStages,
                                                  float          sampleRate,
                                                  uint32_t       biquadForm,
                                                  float          smoothingTime);
void          TISP_parametricBiquadCascade_cn(void    *pIn,
                                              void    *pOut,
                                              size_t   strideIn,
                                              size_t   strideOut,
                                              uint32_t numChannels,
                                              uint32_t dataSize,
                                              uint32_t numStages,
                                              uint32_t enableNChCoeffs,
                                              uint32_t biquadForm,
                                              float    smoothingTime);
