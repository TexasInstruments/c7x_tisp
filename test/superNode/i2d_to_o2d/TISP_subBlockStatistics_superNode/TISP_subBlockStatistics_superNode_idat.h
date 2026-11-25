// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_SUBBLOCKSTATISTICS_SUPERNODE_IXX_IXX_OXX_IDAT_H

#define TISP_SUBBLOCKSTATISTICS_SUPERNODE_IXX_IXX_OXX_IDAT_H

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
   uint32_t widthIn;
   uint32_t subBlockSize;
   uint32_t heightIn;
   uint32_t statisticsType;
   uint32_t flagPerChanStats;
   int32_t  strideInElements;
   int32_t  strideOutElements;
   uint32_t dataType;
   uint32_t blockWidth;
   uint32_t blockHeight;
   uint32_t streamMode; // 0: per-sub-block statistics, 1: running statistic over the blocks (tiles) of every exec
   uint32_t testID;
} TISP_subBlockStatistics_superNode_testParams_t;

void TISP_subBlockStatistics_superNode_getTestParams(TISP_subBlockStatistics_superNode_testParams_t **params,
                                                     int32_t                                         *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_SUBBLOCKSTATISTICS_SUPERNODE_IXX_IXX_OXX_IDAT_H */
