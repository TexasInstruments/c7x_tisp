// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_BUTTERWORTHFILTER_IXX_IXX_OXX_IDAT_H

#define TISP_BUTTERWORTHFILTER_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by DSPLIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Number of runtime updates a test case can apply */
#define TISP_BUTTERWORTHFILTER_NUM_UPDATES 2

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: random, 3: static array, 4: file, etc */
   void    *staticIn;
   void    *staticOut; /* NULL when the constructor rejects the config (expectError 1) */
   uint32_t order;
   uint32_t filterType;    // 0: low-pass, 1: high-pass, 2: all-pass
   float    cutoff;        // Hz
   float    sampleRate;    // Hz
   uint32_t biquadForm;    // 1 to 4; 0: every form, against the same float64 reference
   float    smoothingTime; // ms
   double   tolerance;     // absolute tolerance against the reference
   uint32_t dataSize;
   uint32_t numChannels;
   uint32_t dataPitch;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numExecReps;
   uint32_t updateBlock[TISP_BUTTERWORTHFILTER_NUM_UPDATES];      /* block before which the update is set; 0: none */
   uint32_t updateParamId[TISP_BUTTERWORTHFILTER_NUM_UPDATES];    /* ButterworthFilterParamId of the update */
   float    updateCutoff[TISP_BUTTERWORTHFILTER_NUM_UPDATES];     /* kCutoff and kAll payload */
   uint32_t updateFilterType[TISP_BUTTERWORTHFILTER_NUM_UPDATES]; /* kFilterType and kAll payload */
   uint32_t updateBypassMode[TISP_BUTTERWORTHFILTER_NUM_UPDATES]; /* kBypass and kAll payload */
   uint32_t expectError; /* 0: none, 1: the constructor rejects, 2: setParams rejects update 1, 3: update 2 */
   uint32_t numReps;
   uint32_t testID;
} TISP_butterworthFilter_testParams_t;

void TISP_butterworthFilter_getTestParams(TISP_butterworthFilter_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_BUTTERWORTHFILTER_IXX_IXX_OXX_IDAT_H */
