// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_DYNAMICRANGECOMPRESSOR_SUPERNODE_IXX_OXX_OXX_IDAT_H

#define TISP_DYNAMICRANGECOMPRESSOR_SUPERNODE_IXX_OXX_OXX_IDAT_H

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
   uint32_t isInterleave; /* 1: interleaved (rows = samples, width = channels), 0: planar (rows = channels) */
   int32_t  samplingRate;
   uint32_t levelDetector; /* 0: kBlockEnergy, 1: kPeak, 2: kRms */
   float    rmsTime;
   uint32_t lookaheadSamples;
   float    thresholdDb;
   float    ratio;
   float    kneeDb;
   float    attackTime;
   float    releaseTime;
   float    makeupDb;
   uint32_t linkMode;
   int32_t  inPitch;
   int32_t  outPitch;
   uint32_t testID;
} TISP_dynamicRangeCompressor_superNode_testParams_t;

void TISP_dynamicRangeCompressor_superNode_getTestParams(TISP_dynamicRangeCompressor_superNode_testParams_t **params,
                                                         int32_t                                             *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_DYNAMICRANGECOMPRESSOR_SUPERNODE_IXX_OXX_OXX_IDAT_H */
