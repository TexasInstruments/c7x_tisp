// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_CASCADEBIQUADHIGHPRECISION_SUPERNODE_IXX_OXX_IDAT_H

#define TISP_CASCADEBIQUADHIGHPRECISION_SUPERNODE_IXX_OXX_IDAT_H

#include <dsplib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t     testPattern;    /* 0: constant, 1: sequential, 2: random, 3: static array, 4: file, etc */
   const void *staticIn;       /* input, [dataSize][numChannels] */
   const void *staticRawCoeff; /* direct-form coefficients, [numSets][numStages][5] */
   const void *staticOut;      /* expected output, [dataSize][numChannels] */
   uint32_t    dataType;
   uint32_t    dataSize;    /* samples per channel in the full signal */
   uint32_t    blockHeight; /* samples per block handed to the node */
   uint32_t    numChannels;
   uint32_t    numStages;
   uint32_t    enableNChCoeffs;
   float       smoothingTimeMs;
   float       sampleRate;
   uint32_t    testID;
} TISP_cascadeBiquadHighPrecision_superNode_testParams_t;

void TISP_cascadeBiquadHighPrecision_superNode_getTestParams(
    TISP_cascadeBiquadHighPrecision_superNode_testParams_t **params,
    int32_t                                                 *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_CASCADEBIQUADHIGHPRECISION_SUPERNODE_IXX_OXX_IDAT_H */
