// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_LINKWITZRILEYFILTER_IXX_IXX_OXX_IDAT_H

#define TISP_LINKWITZRILEYFILTER_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by DSPLIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Number of runtime updates a test case can apply */

typedef struct {
   uint8_t  testPattern; /* 0: constant, 1: sequential, 2: sequential_negative, 3: random etc.*/
   void    *staticIn0;
   void    *staticOut;
   uint32_t widthIn;
   uint32_t heightIn;
   uint32_t isInterleave;
   uint32_t bypassMode;
   float    samplingRate;
   uint32_t order;      /* LR order: 2, 4, 6, 8 or 10 */
   uint32_t biquadForm; /* 1 to 4; 0: every form, against the same float64 reference */
   float    smoothingTime;
   float    cutoff;
   uint32_t filterType;  /* 0: low-pass, 1: high-pass, 2: all-pass */
   uint32_t updateBlock; /* block before which the update is set with kAll; 0: no update */
   float    updateCutoff;
   uint32_t updateFilterType;
   uint32_t updateBypassMode;
   uint32_t expectError; /* 0: none, 2: setParams rejects the update */
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_linkwitzRileyFilter_testParams_t;

void TISP_linkwitzRileyFilter_getTestParams(TISP_linkwitzRileyFilter_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_LINKWITZRILEYFILTER_IXX_IXX_OXX_IDAT_H */
