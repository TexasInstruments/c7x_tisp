// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_NUMERICEXCEPTIONHANDLER_IXX_IXX_OXX_IDAT_H

#define TISP_NUMERICEXCEPTIONHANDLER_IXX_IXX_OXX_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by MMALIB
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Field order must match gen_testCaseParams() in gen_data.py */
typedef struct {
   uint8_t  testPattern;
   void    *staticIn0;
   void    *staticOut;
   uint32_t widthIn;
   uint32_t heightIn;
   double   replaceValue; /* same data type as the input once cast */
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t dataType;
   uint32_t outputDataLocation; // 0 -> HEAP (probably L2SRAM), 1 -> MSMC
   uint32_t numReps;
   uint32_t numBlocks;
   uint32_t refReplacedCount; /* expected replaced-sample count over all blocks */
   uint32_t testID;

} TISP_numericExceptionHandler_testParams_t;

void TISP_numericExceptionHandler_getTestParams(TISP_numericExceptionHandler_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_NUMERICEXCEPTIONHANDLER_IXX_IXX_OXX_IDAT_H */
