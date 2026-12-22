// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_MEMORYBANDWIDTHTEST_IDAT_H

#define TISP_MEMORYBANDWIDTHTEST_IDAT_H

// include test infrastructure
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;     /* STATIC: also compare with the generated reference */
   void    *staticOut;       /* per block: the value in words 0..memSize-1, then the block counter */
   uint32_t memSize;         /* words written per pass */
   uint32_t stateWidth;      /* words in state buffer 0, at least memSize */
   uint32_t blockWriteCount; /* passes over the memory array per exec call */
   uint32_t startCounter;    /* block counter written into the state before the first exec */
   uint32_t fillPattern;     /* value written into every word of state buffer 0 before the first exec */
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_memoryBandwidthTest_testParams_t;

void TISP_memoryBandwidthTest_getTestParams(TISP_memoryBandwidthTest_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_MEMORYBANDWIDTHTEST_IDAT_H */
