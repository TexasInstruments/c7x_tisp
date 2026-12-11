// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_BUTTERWORTHFILTER_SUPERNODE_IXX_IXX_OXX_IDAT_H

#define TISP_BUTTERWORTHFILTER_SUPERNODE_IXX_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t testPattern; /* 0: constant, 1: sequential, 2: random, 3: static
                           array, 4: file, etc */
   const void *staticIn;
   const void *staticOut;
   uint32_t    order;
   uint32_t    filterType;    // 0: low-pass, 1: high-pass, 2: all-pass
   float       cutoff;        // Hz
   float       sampleRate;    // Hz
   float       smoothingTime; // ms
   double      tolerance;     // absolute tolerance against the float64 reference
   uint32_t    dataSize;
   uint32_t    numChannels;
   uint32_t    dataPitchIn;
   uint32_t    dataPitchOut;
   uint32_t    outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t    numReps;
   uint32_t    testID;
} TISP_butterworthFilter_superNode_testParams_t;

void TISP_butterworthFilter_superNode_getTestParams(TISP_butterworthFilter_superNode_testParams_t **params,
                                                    int32_t                                        *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_BUTTERWORTHFILTER_SUPERNODE_IXX_IXX_OXX_IDAT_H */
