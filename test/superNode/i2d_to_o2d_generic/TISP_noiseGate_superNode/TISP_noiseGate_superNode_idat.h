// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_NOISEGATE_SUPERNODE_IXX_OXX_OXX_IDAT_H

#define TISP_NOISEGATE_SUPERNODE_IXX_OXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;
   void    *staticIn0;
   void    *staticOut;
   uint32_t dataType;
   uint32_t widthIn;
   uint32_t heightIn;
   uint32_t blockWidth;
   uint32_t blockHeight;
   int32_t  samplingRate;
   uint32_t levelDetector; /* 0: kBlockEnergy, 1: kPeak, 2: kRms */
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
   int32_t  inPitch;
   int32_t  outPitch;
   uint32_t testID;
} TISP_noiseGate_superNode_testParams_t;

void TISP_noiseGate_superNode_getTestParams(TISP_noiseGate_superNode_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_NOISEGATE_SUPERNODE_IXX_OXX_OXX_IDAT_H */
