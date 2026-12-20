// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_BLOCKSIZECONVERTER_IXX_OXX_IDAT_H

#define TISP_BLOCKSIZECONVERTER_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   void    *staticIn0;
   void    *staticOut;
   uint32_t inSamples;
   uint32_t outSamples;
   uint32_t inChannels;
   int32_t  outBlockSize; /* node config: outSamples, or -k for k * inSamples */
   uint32_t isInterleave;
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t resetBlock; /* block before which the node is reset; 0: no reset */
   uint32_t testID;

} TISP_blockSizeConverter_testParams_t;

void TISP_blockSizeConverter_getTestParams(TISP_blockSizeConverter_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_BLOCKSIZECONVERTER_IXX_OXX_IDAT_H */
