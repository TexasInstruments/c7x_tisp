// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_DELAY_IXX_IXX_OXX_IDAT_H

#define TISP_DELAY_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   uint32_t delaySize;
   uint32_t dataType;
   uint32_t mode;
   uint32_t delayMode;    /* 0: delaySamples, 1: delayFrames = blockDelay (delaySize in frames, circular), 2: delayMs */
   float    delayMs;      /* delay in ms, used when delayMode = 2 */
   float    samplingRate; /* sampling rate in Hz, used to convert delayMs to samples when delayMode = 2 */
   void    *staticIn0;
   void    *staticOut;
   void    *staticUpdatedDelay;
   uint32_t interleave;
   uint32_t heightIn;
   uint32_t widthIn;
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_delay_testParams_t;

void TISP_delay_getTestParams(TISP_delay_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_DELAY_IXX_IXX_OXX_IDAT_H */
