// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_SMOOTHEDDELAYMIXER_SUPERNODE_IXX_OXX_IDAT_H
#define TISP_SMOOTHEDDELAYMIXER_SUPERNODE_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Field order must match the initializer emitted by
 * test/TISP_idat_gen/superNode/i2d_to_o2d_generic/TISP_smoothedDelayMixer_superNode/gen_data.py.
 * Delay and gain arrays hold inChannels * outChannels values, path m * inChannels + i.
 */
typedef struct {
   uint8_t  testPattern;
   uint32_t dataType;
   uint32_t mode;               /* 0: linear delay, 1: circular delay */
   void    *staticIn0;          /* whole input, dense, memory layout */
   void    *staticInitialDelay; /* uint32_t delays the node is constructed with; NULL: node default 0 */
   void    *staticTargetDelay;  /* uint32_t delays set with setParams before the graph runs */
   void    *staticInitialGain;  /* float gains the node is constructed with; NULL: node default 1 */
   void    *staticTargetGain;   /* float gains set with setParams before the graph runs */
   void    *staticOut;          /* whole reference output, dense, memory layout */
   uint32_t interleave;
   uint32_t inChannels;
   uint32_t outChannels;
   uint32_t numSamples;   /* samples per channel in the whole buffer */
   uint32_t blockSamples; /* samples per channel in one supernode block (one node frame) */
   uint32_t maxDelay;     /* samples */
   int32_t  samplingRate;
   float    smoothingTimeDelay; /* ms */
   float    smoothingTimeGain;  /* ms */
   uint32_t testID;
} TISP_smoothedDelayMixer_superNode_testParams_t;

void TISP_smoothedDelayMixer_superNode_getTestParams(TISP_smoothedDelayMixer_superNode_testParams_t **params,
                                                     int32_t                                         *numTests);

#ifdef __cplusplus
}
#endif

#endif /* TISP_SMOOTHEDDELAYMIXER_SUPERNODE_IXX_OXX_IDAT_H */
