// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_SAMPLEMULTIPLEXER_IXX_IXX_OXX_IDAT_H

#define TISP_SAMPLEMULTIPLEXER_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;        // STATIC=static array
   void   **staticIn;           // numInputs signal pointers; each holds numFrames frames of numChannels x numSamples
   int32_t *staticCtrl;         // numFrames control rows of numSamples
   void    *staticOut;          // expected output, numFrames frames of numChannels x numSamples
   uint32_t numInputs;          // number of signal inputs N
   uint32_t numChannels;        // channels per signal (rows)
   uint32_t numSamples;         // samples per channel per frame (columns)
   uint32_t numFrames;          // frames run through one node
   uint32_t strideIn;           // row pitch of every signal buffer in bytes
   uint32_t strideOut;          // row pitch of the output buffer in bytes
   uint32_t dataType;           // AUDIOLIB_FLOAT32 or AUDIOLIB_INT32
   uint32_t outputDataLocation; // AUDIOLIB_TEST_OUTPUT_MSMC etc.
   uint32_t numReps;
   uint32_t testID;
} TISP_sampleMultiplexer_testParams_t;

void TISP_sampleMultiplexer_getTestParams(TISP_sampleMultiplexer_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_SAMPLEMULTIPLEXER_IXX_IXX_OXX_IDAT_H */

/* ======================================================================== */
/*  End of file:  TISP_sampleMultiplexer_idat.h                             */
/* ======================================================================== */
