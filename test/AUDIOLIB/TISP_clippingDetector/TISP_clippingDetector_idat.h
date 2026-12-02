// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_CLIPPINGDETECTOR_IXX_OXX_IDAT_H

#define TISP_CLIPPINGDETECTOR_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   void    *staticIn0;
   void    *staticOut;
   uint32_t widthIn;
   uint32_t heightIn;
   uint32_t isInterleave;
   int32_t  samplingRate;
   float    thresholdDb;
   float    attackTime;
   float    releaseTime;
   float    holdTime;
   float    nextHoldTime;      /* hold time applied before block changeFrame - 1                           */
   uint32_t changeFrame;       /* 1-based block before which nextHoldTime is applied; 0: never             */
   int32_t  strideInElements;
   int32_t  strideOutElements; /* one element: the flags are one column [channels x 1]; else one row [1 x channels] */
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_clippingDetector_testParams_t;

void TISP_clippingDetector_getTestParams(TISP_clippingDetector_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_CLIPPINGDETECTOR_IXX_OXX_IDAT_H */
