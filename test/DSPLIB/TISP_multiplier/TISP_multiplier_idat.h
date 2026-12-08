// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_MULTIPLIER_IXX_IXX_OXX_IDAT_H

#define TISP_MULTIPLIER_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

/*include test infrastructure provided by MMALIB*/
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;        /* 0: constant, 1: sequential, 2: random, 3: static array, 4: file, etc */
   void   **staticIn;           /* Pointer to an array of input buffer pointers */
   void    *staticOut;          /* Expected output buffer pointer */
   uint32_t inSamples;          /* Number of samples per channel */
   int32_t *inChannels;         /* Number of channels for each input */
   uint32_t numInputs;          /* Number of inputs */
   uint32_t outChannels;        /* Number of channels of the output */
   uint8_t  isInterleave;       /* Flag for interleaved input and output buffers */
   uint8_t  oneChannelOutput;   /* Flag for collapsing all channels to one output channel */
   uint32_t rowPadding;         /* Elements added to the stride of every buffer (0 => packed rows) */
   uint32_t dataType;           /* Precision (e.g., DSPLIB_FLOAT32) */
   uint32_t outputDataLocation; /* 0 -> HEAP (probably L2SRAM), 1 -> MSMC */
   uint32_t numReps;            /* Number of repetitions */
   uint32_t testID;             /* Test ID */
} TISP_multiplier_testParams_t;

void TISP_multiplier_getTestParams(TISP_multiplier_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_MULTIPLIER_IXX_IXX_OXX_IDAT_H */
