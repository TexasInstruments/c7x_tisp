// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_SMOOTHEDDELAYMIXER_IXX_IXX_OXX_IDAT_H
#define TISP_SMOOTHEDDELAYMIXER_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

// Field order must match gen_testCaseParams in test/TISP_idat_gen/AUDIOLIB/TISP_smoothedDelayMixer/gen_data.py
typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   uint32_t dataType;
   uint32_t mode;
   void    *staticIn0;
   void    *staticInitialDelay; /* delays the node is constructed with; NULL: node default 0 */
   void    *staticTargetDelay;  /* delays set with setParams before the first frame */
   void    *staticInitialGain;  /* gains the node is constructed with; NULL: node default 1 */
   void    *staticTargetGain;   /* gains set with setParams before the first frame */
   void    *staticOut;
   uint32_t interleave;
   uint32_t inChannels;
   uint32_t outChannels;
   uint32_t numSamples;
   int32_t  strideIn;  /* bytes */
   int32_t  strideOut; /* bytes */
   uint32_t maxDelay;
   int32_t  samplingRate;
   float    smoothingTimeDelay;
   float    smoothingTimeGain;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;
} TISP_smoothedDelayMixer_testParams_t;

void TISP_smoothedDelayMixer_getTestParams(TISP_smoothedDelayMixer_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* TISP_SMOOTHEDDELAYMIXER_IXX_IXX_OXX_IDAT_H */
