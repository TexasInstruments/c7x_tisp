// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_SMOOTHEDDELAYNCHANNEL_IXX_IXX_OXX_IDAT_H
#define TISP_SMOOTHEDDELAYNCHANNEL_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   uint32_t dataType;
   uint32_t mode;
   void    *staticIn0;
   void    *staticInitialDelay; /* delays the node is constructed with, in delayUnit */
   void    *staticTargetDelay;  /* delays set with setParams before the first frame, in delayUnit */
   void    *staticOut;
   uint32_t interleave;
   uint32_t numChannels;
   uint32_t numSamples;
   int32_t  strideIn;  /* bytes */
   int32_t  strideOut; /* bytes */
   uint32_t maxDelaySamples; /* used when delayUnit is 0 */
   uint32_t delayUnit;       /* 0: uint32_t samples, 1: float ms */
   float    maxDelayMs;      /* used when delayUnit is 1 */
   int32_t  samplingRate;
   float    smoothingTime;
   uint32_t bypassMode;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;
} TISP_smoothedDelayNChannel_testParams_t;

void TISP_smoothedDelayNChannel_getTestParams(TISP_smoothedDelayNChannel_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* TISP_SMOOTHEDDELAYNCHANNEL_IXX_IXX_OXX_IDAT_H */
