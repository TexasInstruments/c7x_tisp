// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_smoothedDelayNChannel.hpp"

/* Natural C state: what the kernel keeps in its handle between frames. */
typedef struct {
   uint32_t mode;       /* 0: linear, 1: circular */
   uint32_t interleave; /* 0: one row per channel, 1: one column per channel */
   uint32_t numChannels;
   uint32_t numSamples; /* samples per channel in one frame */
   uint32_t maxDelay;
   int32_t  samplingRate;
   uint32_t writeIdx;  /* delay-row index of the frame's first sample */
   uint32_t delayMask; /* ~0 linear, ring length - 1 circular */
   double   coeff;     /* one-pole cross-fade coefficient k, double as in the kernel handle */
   double   oldWeight; /* weight of the old tap at the end of the last frame */
   bool     fading;
   bool     targetPending; /* a target set during a fade, started when it ends */
   int32_t  prevDelay[TISP::AUDIOLIB::kSmoothedDelayNChannelMaxChannels];
   int32_t  currentDelay[TISP::AUDIOLIB::kSmoothedDelayNChannelMaxChannels];
   int32_t  targetDelay[TISP::AUDIOLIB::kSmoothedDelayNChannelMaxChannels];
} TISP_smoothedDelayNChannel_cnState;

void AUDIOLIB_smoothedDelayNChannel_cn_init(TISP_smoothedDelayNChannel_cnState *pState,
                                            uint32_t                            mode,
                                            uint32_t                            interleave,
                                            uint32_t                            numChannels,
                                            uint32_t                            numSamples,
                                            uint32_t                            maxDelay,
                                            int32_t                             samplingRate,
                                            size_t                              delayBuffSize);

void AUDIOLIB_smoothedDelayNChannel_cn_set(TISP_smoothedDelayNChannel_cnState *pState,
                                           const uint32_t                     *pDelay,
                                           float                               smoothingTime);

template <typename T>
void AUDIOLIB_smoothedDelayNChannel_cn(void                               *pIn,
                                       void                               *pDelay,
                                       void                               *pOut,
                                       TISP_smoothedDelayNChannel_cnState *pState,
                                       size_t                              strideInElements,
                                       size_t                              strideOutElements,
                                       size_t                              strideDelayElements);
