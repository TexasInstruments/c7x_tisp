// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <dsplib.h>

// include test infrastructure provided by DSPLIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;        /* see TI_memory.h, e.g. STATIC or RANDOM */
   void    *staticIn;           /* input, [numExecReps * dataSize][numChannels] */
   void    *staticRawCoeffA;    /* default direct-form coefficients [numSets][numStages][5] */
   void    *staticRawCoeffB;    /* retune direct-form coefficients [numSets][numStages][5], NULL => none */
   void    *staticOut;          /* expected output of the bit-exact model, [numExecReps * dataSize][numChannels] */
   void    *staticOutFp64;      /* double precision reference output, same layout as staticOut */
   void    *staticFilterVarOut; /* expected final state, [2 * numStages][numChannels] */
   uint32_t dataType;
   uint32_t dataSize;
   uint32_t numChannels;
   uint32_t numStages;
   uint32_t dataPitch;      /* bytes */
   uint32_t filterVarPitch; /* bytes */
   uint32_t enableNChCoeffs;
   float    smoothingTimeMs;
   float    sampleRate;
   uint32_t retuneBlock; /* exec repetition before which staticRawCoeffB is set */
   uint32_t numExecReps;
   uint32_t numReps;
   uint32_t testID;
} TISP_cascadeBiquadHighPrecision_testParams_t;

void TISP_cascadeBiquadHighPrecision_getTestParams(TISP_cascadeBiquadHighPrecision_testParams_t **params,
                                                   int32_t                                       *numTests);

#ifdef __cplusplus
}
#endif
