// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_PANNING_IXX_OXX_IDAT_H

#define TISP_PANNING_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Field order must match the initializer emitted by
 * test/TISP_idat_gen/AUDIOLIB/TISP_panning/gen_data.py.
 * strideIn / strideOut are BYTE strides of one row.
 */
typedef struct {
   uint8_t  testPattern;   /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.        */
   void    *staticIn0;     /* numBlocks mono input frames, back to back                                  */
   void    *staticOut;     /* numBlocks reference output frames, back to back                            */
   int32_t *channelConfig; /* numChannels AUDIOLIB_CHANNEL_TYPE values                                   */
   uint32_t dataType;
   uint32_t numSamples;    /* samples per channel per block                                              */
   uint32_t numChannels;   /* output channels                                                            */
   uint32_t isInterleave;  /* 0: planar (channels x samples), 1: interleaved (samples x channels)        */
   float    sourceAzimuth; /* initial source direction, degrees                                          */
   float    nextAzimuth;   /* source direction applied before block changeFrame - 1                      */
   uint32_t changeFrame;   /* 1-based block before which nextAzimuth is applied; 0: never                */
   int32_t  samplingRate;
   float    smoothingTime; /* ms                                                                         */
   int32_t  strideIn;      /* input  row stride in bytes                                                 */
   int32_t  strideOut;     /* output row stride in bytes                                                 */
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_panning_testParams_t;

void TISP_panning_getTestParams(TISP_panning_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_PANNING_IXX_OXX_IDAT_H */
