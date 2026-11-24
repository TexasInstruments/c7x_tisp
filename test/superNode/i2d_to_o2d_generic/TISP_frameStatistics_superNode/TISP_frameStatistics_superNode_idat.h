// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_FRAMESTATISTICS_SUPERNODE_IXX_OXX_OXX_IDAT_H

#define TISP_FRAMESTATISTICS_SUPERNODE_IXX_OXX_OXX_IDAT_H

#include <audiolib.h>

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
   uint32_t statisticsType;
   int32_t  inPitch;
   int32_t  outPitch;
   uint32_t testID;
} TISP_frameStatistics_superNode_testParams_t;

void TISP_frameStatistics_superNode_getTestParams(TISP_frameStatistics_superNode_testParams_t **params,
                                                  int32_t                                      *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_FRAMESTATISTICS_SUPERNODE_IXX_OXX_OXX_IDAT_H */
