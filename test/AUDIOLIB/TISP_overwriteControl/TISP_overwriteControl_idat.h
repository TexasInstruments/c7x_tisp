// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_OVERWRITECONTROL_IXX_IXX_OXX_IDAT_H

#define TISP_OVERWRITECONTROL_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint32_t dataType;
   void    *staticIn0;    /* input blocks, numBlocks of the buffer shape */
   void    *staticFlags;  /* int32 overwrite flags: initial, then the update, numChannels each */
   void    *staticValues; /* float constants: initial, then the update, numChannels each */
   void    *staticOut;    /* expected output blocks */
   uint32_t isInterleave;
   uint32_t numChannels;
   uint32_t numSamples;
   int32_t  strideInBytes;
   int32_t  strideOutBytes;
   uint32_t updateBlock; /* block that gets the update, 0: no update */
   uint32_t updateMode;  /* 0: kOverwrite then kValue, 1: kAll */
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_overwriteControl_testParams_t;

void TISP_overwriteControl_getTestParams(TISP_overwriteControl_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_OVERWRITECONTROL_IXX_IXX_OXX_IDAT_H */
