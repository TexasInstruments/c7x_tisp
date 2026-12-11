// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_PARAMETRICBIQUADCASCADE_IXX_IXX_OXX_IDAT_H

#define TISP_PARAMETRICBIQUADCASCADE_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   void    *staticIn;
   void    *staticType;  /* int32_t filter types: initial design, then update design, numSets x numStages each */
   void    *staticKnobs; /* float freq, gain, Q of the initial design, then of the update design */
   void    *staticOut;
   uint32_t dataSize;
   uint32_t numChannels;
   uint32_t numStages;
   uint32_t biquadForm;        /* DSPLIB_BIQUAD_DF1, DSPLIB_BIQUAD_DF2, DSPLIB_BIQUAD_TDF2 or 4 (high precision) */
   uint32_t stateRowsPerStage; /* state buffer rows per stage given to the node; 0: the rows of biquadForm */
   uint32_t enableNChCoeffs;
   uint32_t strideIn;  /* input row pitch in bytes */
   uint32_t strideOut; /* output row pitch in bytes */
   uint32_t bypassMode;
   float    sampleRate;
   float    smoothingTime;
   uint32_t updateBlock;      /* block before which the update design is set; 0: no update */
   uint32_t updateParamId;    /* ParametricBiquadCascadeParamId of the update: 0 bypass, 1 type, 2 freq, 3 gain, 4 Q,
                                 5 all */
   uint32_t updateBypassMode; /* bypassMode after the update (kBypass or kAll) */
   uint32_t update2Block; /* block before which the initial design and bypassMode are set again with kAll; 0: none */
   uint32_t expectError;  /* 0: none, 1: the constructor rejects the design, 2: setParams rejects the update */
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_parametricBiquadCascade_testParams_t;

void TISP_parametricBiquadCascade_getTestParams(TISP_parametricBiquadCascade_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_PARAMETRICBIQUADCASCADE_IXX_IXX_OXX_IDAT_H */
