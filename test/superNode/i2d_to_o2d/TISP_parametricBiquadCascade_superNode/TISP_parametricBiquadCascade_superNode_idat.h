// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_PARAMETRICBIQUADCASCADE_SUPERNODE_IXX_IXX_OXX_IDAT_H

#define TISP_PARAMETRICBIQUADCASCADE_SUPERNODE_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;
   void    *staticIn;
   void    *staticType;  /* int32_t filter types, numSets x numStages; then those of the update, if any */
   void    *staticKnobs; /* float freq, gain and Q, numSets x numStages each; then those of the update, if any */
   void    *staticOut;
   uint32_t dataType;
   uint32_t widthIn;  /* samples */
   uint32_t heightIn; /* channels */
   uint32_t blockWidth;
   uint32_t blockHeight;
   uint32_t isInterleave;
   uint32_t numStages;
   uint32_t biquadForm; /* DSPLIB_BIQUAD_DF1, DSPLIB_BIQUAD_DF2, DSPLIB_BIQUAD_TDF2 or 4 (high precision) */
   uint32_t enableNChCoeffs;
   float    sampleRate;
   float    smoothingTime;
   int32_t  inPitch;
   int32_t  outPitch;
   uint32_t updateParamId; /* ParametricBiquadCascadeParamId set right after the node is built; 0: no update */
   uint32_t testID;
} TISP_parametricBiquadCascade_superNode_testParams_t;

void TISP_parametricBiquadCascade_superNode_getTestParams(TISP_parametricBiquadCascade_superNode_testParams_t **params,
                                                          int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_PARAMETRICBIQUADCASCADE_SUPERNODE_IXX_IXX_OXX_IDAT_H */
