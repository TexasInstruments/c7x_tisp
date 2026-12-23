// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_GAINNCHSMOOTHING_IXX_IXX_OXX_IDAT_H

#define TISP_GAINNCHSMOOTHING_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   void    *staticIn0;
   void    *staticIn1; /* gains: initial, target and mid-stream update, numChannels each */
   void    *staticOut;
   uint32_t widthIn;
   uint32_t heightIn;
   uint32_t isInterleave;
   uint32_t bypassMode;
   float    samplingRate;
   float    fadeTime;
   uint32_t fadeType;
   uint32_t updateBlock; /* block before which the update gains are set; 0: no update */
   float    updateFadeTime;
   uint32_t updateFadeType;
   uint32_t gainUnit; /* 0: linear, 1: dB; applies to every gain in staticIn1 */
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_gainNChSmoothing_testParams_t;

void TISP_gainNChSmoothing_getTestParams(TISP_gainNChSmoothing_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_GAINNCHSMOOTHING_IXX_IXX_OXX_IDAT_H */
