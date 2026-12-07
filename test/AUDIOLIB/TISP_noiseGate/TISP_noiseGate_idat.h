// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_NOISEGATE_IXX_OXX_IDAT_H

#define TISP_NOISEGATE_IXX_OXX_IDAT_H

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
   int32_t  samplingRate;
   uint32_t levelDetector; /* 0: kBlockEnergy, 1: kPeak, 2: kRms                                           */
   float    rmsTime;
   uint32_t lookaheadSamples;
   float    thresholdDb;
   float    deltaDb;
   float    holdTime;
   float    attackTime;
   float    releaseTime;
   float    openTime;
   float    closeTime;
   float    floorGain;
   float    nextThresholdDb; /* threshold applied before block changeFrame - 1                              */
   float    nextFloorGain;   /* floor gain applied before block changeFrame - 1                             */
   float    nextCloseTime;   /* close time applied before block changeFrame - 1                             */
   float    nextHoldTime;    /* hold time applied before block changeFrame - 1                              */
   uint32_t changeFrame;     /* 1-based block before which the next* tunables are applied; 0: never         */
   uint32_t bypassFrame;     /* 1-based block before which bypass is engaged; 0: never                      */
   uint32_t unbypassFrame;   /* 1-based block before which bypass is released; 0: never                     */
   uint32_t inPlace;         /* 1: also run a node whose output buffer is the input buffer                 */
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_noiseGate_testParams_t;

void TISP_noiseGate_getTestParams(TISP_noiseGate_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_NOISEGATE_IXX_OXX_IDAT_H */
