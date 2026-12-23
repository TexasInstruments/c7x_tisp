// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_MULTIPLEXERSMOOTH_IXX_IXX_OXX_IDAT_H

#define TISP_MULTIPLEXERSMOOTH_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;       /* 0: constant, 1: sequential, 2: random, 3: static array, 4: file, etc */
   void   **staticIn;          // Pointer to an array of input buffer pointers, one per source
   void    *staticGainFadeIn;  // Fade-in (sin) gains, smoothed samples long
   void    *staticGainFadeOut; // Fade-out (cos) gains, smoothed samples long
   void    *staticOut;         // Output buffer pointer
   uint32_t dataType;          // Precision (e.g., AUDIOLIB_FLOAT32)
   uint32_t numInput;          // Number of sources
   uint32_t inSamples;         // Number of samples per channel
   uint32_t inChannels;        // Number of channels
   uint32_t currentIdx;        // Initially routed source
   int32_t  samplingRate;
   float    currentFadeTime;
   uint8_t  isInterleave;       // Flag for input/output interleaving
   uint32_t strideIn;           // Stride for input in bytes (aligned to 64 bytes)
   uint32_t strideOut;          // Stride for output in bytes (aligned to 64 bytes)
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;
} TISP_multiplexerSmooth_testParams_t;

void TISP_multiplexerSmooth_getTestParams(TISP_multiplexerSmooth_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_MULTIPLEXERSMOOTH_IXX_IXX_OXX_IDAT_H */
