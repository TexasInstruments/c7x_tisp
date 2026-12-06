// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_SMOOTHEDDELAYNCHANNEL_SUPERNODE_IXX_IXX_OXX_IDAT_H
#define TISP_SMOOTHEDDELAYNCHANNEL_SUPERNODE_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;
   uint32_t dataType;
   uint32_t mode;
   void    *staticIn0;
   void    *staticInitialDelay; /* delays the node is constructed with, in delayUnit */
   void    *staticTargetDelay;  /* delays set with setParams before the graph runs, in delayUnit */
   void    *staticOut;
   uint32_t interleave;
   uint32_t numChannels;
   uint32_t numSamples;      /* samples per channel in the whole buffer */
   uint32_t blockSamples;    /* samples per channel in one supernode block (one node frame) */
   uint32_t maxDelaySamples; /* samples; used when delayUnit is 0 */
   uint32_t delayUnit;       /* 0: delays are uint32_t samples, 1: float ms */
   float    maxDelayMs;      /* used when delayUnit is 1 */
   int32_t  samplingRate;
   float    smoothingTime;
   uint32_t bypassMode; /* 1: the node copies input to output */
   uint32_t testID;
} TISP_smoothedDelayNChannel_superNode_testParams_t;

void TISP_smoothedDelayNChannel_superNode_getTestParams(TISP_smoothedDelayNChannel_superNode_testParams_t **params,
                                                        int32_t                                            *numTests);

#ifdef __cplusplus
}
#endif

#endif /* TISP_SMOOTHEDDELAYNCHANNEL_SUPERNODE_IXX_IXX_OXX_IDAT_H */
