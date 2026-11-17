// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_PANNING_SUPERNODE_IXX_OXX_IDAT_H

#define TISP_PANNING_SUPERNODE_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Field order must match the initializer emitted by
 * test/TISP_idat_gen/superNode/i2d_to_o2d_generic/TISP_panning_superNode/gen_data.py.
 */
typedef struct {
   uint8_t  testPattern;
   void    *staticIn0;      /* whole mono input signal, dense                                         */
   void    *staticOut;      /* whole reference output, dense, memory layout                           */
   int32_t *channelConfig;  /* numChannels AUDIOLIB_CHANNEL_TYPE values                               */
   uint32_t dataType;
   uint32_t numChannels;    /* output channels                                                        */
   uint32_t numSamples;     /* samples per channel                                                    */
   uint32_t blockSamples;   /* samples per DMA block; divides numSamples                              */
   uint32_t isInterleave;   /* 0: planar (channels x samples), 1: interleaved (samples x channels)    */
   float    initialAzimuth; /* source direction the node is created with, degrees                     */
   float    sourceAzimuth;  /* source direction set with setParams before the supernode runs, degrees */
   int32_t  samplingRate;
   float    smoothingTime;  /* ms                                                                     */
   int32_t  outPitch;       /* output row stride in bytes                                             */
   uint32_t testID;
} TISP_panning_superNode_testParams_t;

void TISP_panning_superNode_getTestParams(TISP_panning_superNode_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_PANNING_SUPERNODE_IXX_OXX_IDAT_H */
