// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_memoryBandwidthTest_cn.h"

// reference state, owned by the test
uint32_t *getMemArray();
uint32_t *getBlockCounter();

void TISP_memoryBandwidthTest_cn_set(size_t stateWidth, uint32_t fillPattern, uint32_t startCounter)
{
   uint32_t *memArray     = getMemArray();
   uint32_t *blockCounter = getBlockCounter();

   for (size_t i = 0; i < stateWidth; i++) {
      memArray[i] = fillPattern;
   }
   *blockCounter = startCounter;
}

/* Audio Weaver MemoryLoading process: write the counter into every word blockWriteCount times, then increment it */
void TISP_memoryBandwidthTest_cn(size_t memSize, uint32_t blockWriteCount)
{
   uint32_t *memArray     = getMemArray();
   uint32_t *blockCounter = getBlockCounter();

   for (uint32_t pass = 0; pass < blockWriteCount; pass++) {
      for (size_t i = 0; i < memSize; i++) {
         memArray[i] = *blockCounter;
      }
   }
   *blockCounter = *blockCounter + 1U;
}
