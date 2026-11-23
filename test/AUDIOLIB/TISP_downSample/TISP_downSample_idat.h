// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_DOWNSAMPLE_IXX_OXX_IDAT_H

#define TISP_DOWNSAMPLE_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Field order must match the initializer emitted by
 * test/TISP_idat_gen/AUDIOLIB/TISP_downSample/gen_data.py.
 * strideIn / strideOut are BYTE strides of one row.
 */
typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   void    *staticIn0;   /* numBlocks input frames, back to back                          */
   void    *staticOut;   /* numBlocks reference output frames, back to back               */
   uint32_t inSamples;   /* input samples per channel                                     */
   uint32_t inChannels;
   uint32_t downSampleRatio; /* decimation factor (>= 1)                                    */
   uint32_t phase;           /* 0 <= phase < downSampleRatio                               */
   uint32_t isInterleave; /* 0: planar (channels x samples), 1: interleaved (samples x channels) */
   int32_t  strideIn;     /* input  row stride in bytes                                   */
   int32_t  strideOut;    /* output row stride in bytes                                   */
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_downSample_testParams_t;

void TISP_downSample_getTestParams(TISP_downSample_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_DOWNSAMPLE_IXX_OXX_IDAT_H */
