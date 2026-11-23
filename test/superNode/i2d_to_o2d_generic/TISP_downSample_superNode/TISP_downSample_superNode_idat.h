// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_DOWNSAMPLE_SUPERNODE_IXX_OXX_IDAT_H

#define TISP_DOWNSAMPLE_SUPERNODE_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Field order must match the initializer emitted by
 * test/TISP_idat_gen/superNode/i2d_to_o2d_generic/TISP_downSample_superNode/gen_data.py.
 *
 * Sizes are given per axis (channels / samples) and mapped to the memory layout by isInterleave:
 * planar rows are channels, interleaved rows are samples. The static input is dense; outPitch is the
 * BYTE stride of one output row in DDR.
 */
typedef struct {
   uint8_t  testPattern;
   void    *staticIn0;       /* whole input signal, dense, memory layout                    */
   void    *staticOut;       /* whole reference output, dense, memory layout                */
   uint32_t dataType;
   uint32_t numChannels;
   uint32_t numSamples;      /* input samples per channel                                   */
   uint32_t blockChannels;   /* channels per DMA block; divides numChannels                 */
   uint32_t blockSamples;    /* input samples per DMA block; divides numSamples and is a
                                multiple of downSampleRatio                                 */
   uint32_t downSampleRatio; /* decimation factor (>= 1)                                    */
   uint32_t phase;           /* 0 <= phase < downSampleRatio                                */
   uint32_t isInterleave;    /* 0: planar (channels x samples), 1: interleaved (samples x channels) */
   int32_t  outPitch;        /* output row stride in bytes                                  */
   uint32_t testID;
} TISP_downSample_superNode_testParams_t;

void TISP_downSample_superNode_getTestParams(TISP_downSample_superNode_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_DOWNSAMPLE_SUPERNODE_IXX_OXX_IDAT_H */
