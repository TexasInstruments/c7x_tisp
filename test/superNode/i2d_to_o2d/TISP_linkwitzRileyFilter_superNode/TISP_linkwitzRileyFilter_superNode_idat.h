// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_LINKWITZRILEYFILTER_SUPERNODE_IXX_IXX_OXX_IDAT_H

#define TISP_LINKWITZRILEYFILTER_SUPERNODE_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;
   void    *staticIn0;
   void    *staticOut;
   uint32_t dataType;
   uint32_t widthIn;
   uint32_t heightIn;
   uint32_t blockWidth;
   uint32_t blockHeight;
   uint32_t isInterleave;
   float    samplingRate;
   uint32_t order; /* LR order: 2, 4, 6, 8 or 10; every test case runs on every biquad form */
   float    smoothingTime;
   float    cutoff;
   uint32_t filterType; /* 0: low-pass, 1: high-pass, 2: all-pass */
   int32_t  inPitch;
   int32_t  outPitch;
   uint32_t testID;
} TISP_linkwitzRileyFilter_superNode_testParams_t;

void TISP_linkwitzRileyFilter_superNode_getTestParams(TISP_linkwitzRileyFilter_superNode_testParams_t **params,
                                                      int32_t                                          *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_LINKWITZRILEYFILTER_SUPERNODE_IXX_IXX_OXX_IDAT_H */
