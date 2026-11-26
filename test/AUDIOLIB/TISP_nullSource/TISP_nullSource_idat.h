// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_NULLSOURCE_IXX_IXX_OXX_IDAT_H

#define TISP_NULLSOURCE_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint32_t dataType;
   uint32_t numOutputs;
   uint32_t widthOut;
   int32_t  strideOutElements;
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t testID;

} TISP_nullSource_testParams_t;

void TISP_nullSource_getTestParams(TISP_nullSource_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_NULLSOURCE_IXX_IXX_OXX_IDAT_H */
