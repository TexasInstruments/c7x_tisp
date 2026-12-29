// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

// include test data for this kernel
#include "TISP_memoryBandwidthTest_cn.h"
#include "TISP_memoryBandwidthTest_idat.h"

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2MB KB
#endif

#ifdef WIN32
#if defined(__C7504__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[2048 * 1024];
#elif defined(__C7524__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[1 * 1024 * 1024];
#else
int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
int8_t ddrBuffer[2048 * 1024];
#endif
#else
#if defined(__C7504__)
__attribute__((section(".l2sramaux"), aligned(64))) int8_t  l2auxBuffer[TISP_L2_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t    ddrBuffer[2048 * 1024];
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#elif defined(__C7524__)
__attribute__((section(".ddrData"), aligned(128))) int8_t    ddrBuffer[1 * 1024 * 1024];
__attribute__((section(".l2sramData"), aligned(128))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#else
__attribute__((section(".msmcData"), aligned(64))) int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t  ddrBuffer[2048 * 1024];
#endif
#endif // WIN32

using MemoryBandwidthTestNode    = TISP::misc::MemoryBandwidthTest;
using MemoryBandwidthTestId      = TISP::misc::MemoryBandwidthTestParamId;
using MemoryBandwidthTestConfig  = TISP::misc::MemoryBandwidthTestConfig;
using MemoryBandwidthTestTunable = TISP::misc::MemoryBandwidthTestTunableParams;

// reference state of TISP_memoryBandwidthTest_cn: the memory array lives in ddrBuffer
uint32_t *memArray     = nullptr;
uint32_t  blockCounter = 0U;

uint32_t *getMemArray() { return memArray; }
uint32_t *getBlockCounter() { return &blockCounter; }

std::unique_ptr<TISP::VirtualOp> TISP_memoryBandwidthTest_createKernelObject(void            *pMemArray,
                                                                             size_t           stateWidth,
                                                                             void            *pBlockCounter,
                                                                             uint32_t         memSize,
                                                                             uint32_t         blockWriteCount,
                                                                             TISP::ErrorCtxt &errorCtx)
{
   const TISP::TISP_BufDesc2D stateDesc[2] = {
       {pMemArray, TISP::ElementDType<uint32_t>::value, stateWidth, 1U, stateWidth * sizeof(uint32_t), 0U},
       {pBlockCounter, TISP::ElementDType<uint32_t>::value, 1U, 1U, sizeof(uint32_t), 0U}};

   const TISP::TISP_BufDescList states = {&stateDesc[0], 2U};

   MemoryBandwidthTestConfig config;
   config.memSize = memSize;

   MemoryBandwidthTestTunable defaultParams;
   defaultParams.blockWriteCount = blockWriteCount;

   return std::make_unique<MemoryBandwidthTestNode>(nullptr, nullptr, &states, &config, &defaultParams,
                                                    "MemoryBandwidthTest", 0, errorCtx);
}

/* Checks that the error context reports a failure, as expected for invalid arguments */
static int32_t
TISP_memoryBandwidthTest_expectError(bool ok, const TISP::ErrorCtxt &errorCtx, const char *what, int32_t testNum)
{
   int32_t failed = 0;

   if (ok || errorCtx.isSuccess()) {
      printf("testNum %d: expected error not reported: %s\n", testNum, what);
      failed = 1;
   }

   return failed;
}

/* Reads the pass count of the node back with getParams */
static bool TISP_memoryBandwidthTest_readWriteCount(TISP::VirtualOp *pNode, uint32_t *pWriteCount)
{
   TISP::ErrorCtxt errorCtx;
   size_t          size = sizeof(uint32_t);

   *pWriteCount = 0xFFFFFFFFU;
   (void) pNode->getParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), pWriteCount, &size,
                           errorCtx);

   return errorCtx.isSuccess() && (size == sizeof(uint32_t));
}

/* Compares both state buffers of the node with the reference state, and with the generated reference of block n */
static int32_t TISP_memoryBandwidthTest_checkState(const uint32_t                              *pMemArray,
                                                   const uint32_t                              *pBlockCounter,
                                                   const TISP_memoryBandwidthTest_testParams_t &currPrm,
                                                   size_t                                       n,
                                                   int32_t                                      testNum)
{
   int32_t failed = 0;

   if ((TI_compare_mem_2D((void *) pMemArray, (void *) memArray, 0, 0, currPrm.stateWidth, 1U,
                          currPrm.stateWidth * sizeof(uint32_t), sizeof(uint32_t)) == TI_TEST_KERNEL_FAIL) ||
       (*pBlockCounter != blockCounter)) {
      printf("testNum %d: block %u: state differs from the reference\n", testNum, (uint32_t) n);
      failed = 1;
   }

   if (currPrm.staticOut != nullptr) {
      const uint32_t *pRef     = (const uint32_t *) currPrm.staticOut;
      size_t          numWrong = 0U;
      for (size_t i = 0; i < currPrm.memSize; i++) {
         numWrong += (pMemArray[i] != pRef[2 * n]) ? 1U : 0U;
      }
      if ((numWrong != 0U) || (*pBlockCounter != pRef[2 * n + 1])) {
         printf("testNum %d: block %u: state differs from the generated reference\n", testNum, (uint32_t) n);
         failed = 1;
      }
   }

   return failed;
}

/* Node API checks: parameter round trips, the size query and error paths. Returns true on the expected behaviour. */
static bool TISP_memoryBandwidthTest_checkParamApi(TISP::VirtualOp *pNode,
                                                   uint32_t         memSize,
                                                   uint32_t         blockWriteCount,
                                                   int32_t          testNum)
{
   int32_t  failed = 0;
   uint32_t u32Val = 0U;
   char     expected[64];

   /* the constructor values read back */
   if (!TISP_memoryBandwidthTest_readWriteCount(pNode, &u32Val) || (u32Val != blockWriteCount)) {
      printf("testNum %d: constructor value not read back\n", testNum);
      failed = 1;
   }
   (void) snprintf(expected, sizeof(expected), "memSize=%u", memSize);
   if (strcmp(pNode->getNodeParams(), expected) != 0) {
      printf("testNum %d: params string \"%s\" != \"%s\"\n", testNum, pNode->getNodeParams(), expected);
      failed = 1;
   }

   /* kBlockWriteCount round trip, the smallest and the largest accepted values */
   for (uint32_t writeCount = 1U; writeCount <= TISP::misc::kMemoryBandwidthTestMaxBlockWriteCount;
        writeCount += TISP::misc::kMemoryBandwidthTestMaxBlockWriteCount - 1U) {
      TISP::ErrorCtxt errorCtx;
      u32Val = writeCount;
      (void) pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), &u32Val, sizeof(u32Val),
                              errorCtx);
      uint32_t readBack = 0U;
      if (!errorCtx.isSuccess() || !TISP_memoryBandwidthTest_readWriteCount(pNode, &readBack) ||
          (readBack != writeCount)) {
         printf("testNum %d: kBlockWriteCount round trip failed for %u\n", testNum, writeCount);
         failed = 1;
      }
   }

   /* rejected values leave the node unchanged */
   {
      const uint32_t badValues[2] = {0U, TISP::misc::kMemoryBandwidthTestMaxBlockWriteCount + 1U};
      for (size_t i = 0; i < 2U; i++) {
         TISP::ErrorCtxt badCtx;
         u32Val = badValues[i];
         failed |= TISP_memoryBandwidthTest_expectError(
             pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), &u32Val, sizeof(u32Val),
                              badCtx),
             badCtx, "blockWriteCount out of range", testNum);

         TISP::ErrorCtxt            badAllCtx;
         MemoryBandwidthTestTunable badAll;
         badAll.blockWriteCount = badValues[i];
         failed |= TISP_memoryBandwidthTest_expectError(
             pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kAll), &badAll, sizeof(badAll), badAllCtx),
             badAllCtx, "kAll blockWriteCount out of range", testNum);

         uint32_t readBack = 0U;
         if (!TISP_memoryBandwidthTest_readWriteCount(pNode, &readBack) ||
             (readBack != TISP::misc::kMemoryBandwidthTestMaxBlockWriteCount)) {
            printf("testNum %d: rejected value %u changed the node\n", testNum, badValues[i]);
            failed = 1;
         }
      }
   }

   /* kAll round trip */
   {
      TISP::ErrorCtxt            errorCtx;
      MemoryBandwidthTestTunable setAll;
      MemoryBandwidthTestTunable getAll;
      size_t                     allSize = sizeof(getAll);

      setAll.blockWriteCount = 432U;
      getAll.blockWriteCount = 0U;
      (void) pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kAll), &setAll, sizeof(setAll), errorCtx);
      (void) pNode->getParams(static_cast<uint16_t>(MemoryBandwidthTestId::kAll), &getAll, &allSize, errorCtx);
      if (!errorCtx.isSuccess() || (getAll.blockWriteCount != 432U) || (allSize != sizeof(getAll))) {
         printf("testNum %d: kAll round trip failed\n", testNum);
         failed = 1;
      }
   }

   /* size query: a null value or a small buffer fails, and reports the size needed */
   {
      const uint16_t paramIds[2]  = {static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount),
                                     static_cast<uint16_t>(MemoryBandwidthTestId::kAll)};
      const size_t   paramSize[2] = {sizeof(uint32_t), sizeof(MemoryBandwidthTestTunable)};
      for (size_t i = 0; i < 2U; i++) {
         TISP::ErrorCtxt queryCtx;
         size_t          size = 0U;
         failed |= TISP_memoryBandwidthTest_expectError(pNode->getParams(paramIds[i], nullptr, &size, queryCtx),
                                                        queryCtx, "null value", testNum);
         if (size != paramSize[i]) {
            printf("testNum %d: size query of paramId %u returned %u\n", testNum, paramIds[i], (uint32_t) size);
            failed = 1;
         }

         TISP::ErrorCtxt smallCtx;
         uint32_t        small = 0xA5A5A5A5U;
         size                  = paramSize[i] - 1U;
         failed |= TISP_memoryBandwidthTest_expectError(pNode->getParams(paramIds[i], &small, &size, smallCtx),
                                                        smallCtx, "buffer too small", testNum);
         if ((size != paramSize[i]) || (small != 0xA5A5A5A5U)) {
            printf("testNum %d: too small buffer of paramId %u changed or misreported\n", testNum, paramIds[i]);
            failed = 1;
         }
      }
   }

   /* restore the case value */
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = blockWriteCount;
      (void) pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), &u32Val, sizeof(u32Val),
                              errorCtx);
      if (!errorCtx.isSuccess()) {
         printf("testNum %d: restore failed\n", testNum);
         failed = 1;
      }
   }

   /* error paths */
   {
      TISP::ErrorCtxt errorCtx;
      failed |= TISP_memoryBandwidthTest_expectError(
          pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), nullptr, sizeof(u32Val),
                           errorCtx),
          errorCtx, "null value", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = 1U;
      failed |= TISP_memoryBandwidthTest_expectError(
          pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), &u32Val, 1U, errorCtx),
          errorCtx, "payload too small", testNum);
   }
   {
      TISP::ErrorCtxt            errorCtx;
      MemoryBandwidthTestTunable allParams;
      failed |= TISP_memoryBandwidthTest_expectError(
          pNode->setParams(static_cast<uint16_t>(MemoryBandwidthTestId::kAll), &allParams, 1U, errorCtx), errorCtx,
          "kAll payload too small", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |= TISP_memoryBandwidthTest_expectError(pNode->setParams(99U, &u32Val, sizeof(u32Val), errorCtx), errorCtx,
                                                     "invalid paramId", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      size_t          size = sizeof(u32Val);
      failed |= TISP_memoryBandwidthTest_expectError(pNode->getParams(99U, &u32Val, &size, errorCtx), errorCtx,
                                                     "get invalid paramId", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |= TISP_memoryBandwidthTest_expectError(
          pNode->getParams(static_cast<uint16_t>(MemoryBandwidthTestId::kBlockWriteCount), &u32Val, nullptr, errorCtx),
          errorCtx, "null size", testNum);
   }

   return failed == 0;
}

/* Runs cleanInternalBuffers() on the node after the case's blocks: both state buffers must read zero, and the same
 * blocks run again from the case's start state must equal the reference, as from a fresh node.
 * Returns true on the expected behaviour. */
static bool TISP_memoryBandwidthTest_checkCleanInternalBuffers(TISP::VirtualOp                             *k0,
                                                               uint32_t                                    *pMem,
                                                               uint32_t                                    *pCounter,
                                                               const TISP_memoryBandwidthTest_testParams_t &prm,
                                                               int32_t                                      testNum)
{
   int32_t failed = 0;

   k0->cleanInternalBuffers();
   TISP_memoryBandwidthTest_cn_set(prm.stateWidth, 0U, 0U);
   failed |= (TI_compare_mem_2D((void *) pMem, (void *) memArray, 0, 0, prm.stateWidth, 1U,
                                prm.stateWidth * sizeof(uint32_t), sizeof(uint32_t)) == TI_TEST_KERNEL_FAIL) ||
                     (*pCounter != 0U)
                 ? 1
                 : 0;

   for (size_t i = 0; i < prm.stateWidth; i++) {
      pMem[i] = prm.fillPattern;
   }
   *pCounter = prm.startCounter;
   TISP_memoryBandwidthTest_cn_set(prm.stateWidth, prm.fillPattern, prm.startCounter);
   for (size_t n = 0; n < prm.numBlocks; n++) {
      k0->exec();
      TISP_memoryBandwidthTest_cn(prm.memSize, prm.blockWriteCount);
      failed |= TISP_memoryBandwidthTest_checkState(pMem, pCounter, prm, n, testNum);
   }

   if (failed != 0) {
      printf("testNum %d: the state after cleanInternalBuffers() differs from a fresh node\n", testNum);
   }
   return failed == 0;
}

/* Constructs nodes with one invalid argument each (null pStates, pConfig or pDefaultTunableParams, one state only, a
 * float state, a state narrower than memSize, memSize 0, blockWriteCount 0 or 1001); every one must fail, and the
 * unchanged arguments must succeed. Returns true on the expected behaviour. */
static bool TISP_memoryBandwidthTest_checkConstructorErrors(UnitTestHeap &heap)
{
   const size_t stateWidth    = 16U;
   auto         pMemArray     = heap.allocate64ByteAligned<uint8_t>(stateWidth * sizeof(uint32_t));
   auto         pBlockCounter = heap.allocate64ByteAligned<uint8_t>(sizeof(uint32_t));
   bool         pass          = (pMemArray.get() != nullptr) && (pBlockCounter.get() != nullptr);
   const int    numCases      = 10;

   for (int i = 0; pass && (i < numCases); i++) {
      TISP::TISP_BufDesc2D stateDescs[2] = {
          {pMemArray.get(), TISP::ElementDType<uint32_t>::value, stateWidth, 1U, stateWidth * sizeof(uint32_t), 0U},
          {pBlockCounter.get(), TISP::ElementDType<uint32_t>::value, 1U, 1U, sizeof(uint32_t), 0U}};
      TISP::TISP_BufDescList     states = {stateDescs, 2U};
      MemoryBandwidthTestConfig  config;
      MemoryBandwidthTestTunable params;
      config.memSize                            = (uint32_t) stateWidth;
      const TISP::TISP_BufDescList     *pStates = &states;
      const MemoryBandwidthTestConfig  *pConfig = &config;
      const MemoryBandwidthTestTunable *pParams = &params;

      switch (i) {
      case 1:
         pStates = nullptr;
         break;
      case 2:
         pConfig = nullptr;
         break;
      case 3:
         pParams = nullptr;
         break;
      case 4:
         states.numBufs = 1U;
         break;
      case 5:
         stateDescs[0].dataType = TISP::ElementDType<float>::value;
         break;
      case 6:
         config.memSize = (uint32_t) stateWidth + 1U;
         break; // state narrower than memSize
      case 7:
         config.memSize = 0U;
         break;
      case 8:
         params.blockWriteCount = 0U;
         break;
      case 9:
         params.blockWriteCount = TISP::misc::kMemoryBandwidthTestMaxBlockWriteCount + 1U;
         break;
      default:
         break;
      }

      TISP::ErrorCtxt         errorCtx;
      MemoryBandwidthTestNode node(nullptr, nullptr, pStates, pConfig, pParams, "MemoryBandwidthTest", 0, errorCtx);
      pass = (i == 0) ? errorCtx.isSuccess() : !errorCtx.isSuccess();
      if (!pass) {
         printf("\nConstructor check %d: expected %s, got \"%s\"\n", i, (i == 0) ? "success" : "an error",
                errorCtx.getMessage());
      }
   }
   return pass;
}

int TISP_memoryBandwidthTest_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_memoryBandwidthTest_testParams_t *prm;
   TISP_memoryBandwidthTest_testParams_t  currPrm;
   TISP_memoryBandwidthTest_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_memoryBandwidthTest");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_memoryBandwidthTest.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, memSize, blockWriteCount, numBlocks, Cold Cycles, Warm Cycles, "
                        "Warm Cycles WRB, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   for (tpi = 0; tpi < test_cases; tpi++) {
      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {
         int32_t stateFail = 0;
         int32_t apiFail   = 0;

         currentTestFail   = 0;
         size_t stateWidth = currPrm.stateWidth;
         size_t numBlocks  = currPrm.numBlocks;

         auto pMemArray     = myL2Heap.allocate64ByteAligned<uint8_t>(stateWidth * sizeof(uint32_t));
         auto pBlockCounter = myL2Heap.allocate64ByteAligned<uint8_t>(sizeof(uint32_t));

         memArray = (uint32_t *) ddrBuffer;

         /* Only run the test if the state buffers fit in the heap and the reference fits in ddrBuffer */
         if (pMemArray.get() && pBlockCounter.get() && ((stateWidth * sizeof(uint32_t)) <= sizeof(ddrBuffer))) {
            uint32_t *pMem     = (uint32_t *) pMemArray.get();
            uint32_t *pCounter = (uint32_t *) pBlockCounter.get();

            /* the constructor must clear both state buffers */
            (void) memset(pMem, 0x5A, stateWidth * sizeof(uint32_t));
            *pCounter = 0x5A5A5A5AU;

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto k0 = TISP_memoryBandwidthTest_createKernelObject(pMem, stateWidth, pCounter, currPrm.memSize,
                                                                  currPrm.blockWriteCount, errorCtx);

            TI_profile_stop();

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            TISP_memoryBandwidthTest_cn_set(stateWidth, 0U, 0U);
            if ((TI_compare_mem_2D((void *) pMem, (void *) memArray, 0, 0, stateWidth, 1U,
                                   stateWidth * sizeof(uint32_t), sizeof(uint32_t)) == TI_TEST_KERNEL_FAIL) ||
                (*pCounter != 0U)) {
               printf("testNum %d: constructor did not clear the state\n", testNum);
               stateFail = 1;
            }

            /* a non-zero fill shows the writes of the first block, which writes the start counter */
            for (size_t i = 0; i < stateWidth; i++) {
               pMem[i] = currPrm.fillPattern;
            }
            *pCounter = currPrm.startCounter;
            TISP_memoryBandwidthTest_cn_set(stateWidth, currPrm.fillPattern, currPrm.startCounter);

            // the node has no buffers, so setAddr is a no-op
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode = TISP::kAddrModeInOut;
            k0->setAddr(kAddr, kAddrMode);

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            TISP_memoryBandwidthTest_cn(currPrm.memSize, currPrm.blockWriteCount);
            stateFail |= TISP_memoryBandwidthTest_checkState(pMem, pCounter, currPrm, 0U, testNum);

            for (size_t n = 1; (n + 1U) < numBlocks; n++) {
               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();

               TISP_memoryBandwidthTest_cn(currPrm.memSize, currPrm.blockWriteCount);
               stateFail |= TISP_memoryBandwidthTest_checkState(pMem, pCounter, currPrm, n, testNum);
            }

            if (numBlocks > 1U) {
               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();

               TISP_memoryBandwidthTest_cn(currPrm.memSize, currPrm.blockWriteCount);
               stateFail |= TISP_memoryBandwidthTest_checkState(pMem, pCounter, currPrm, numBlocks - 1U, testNum);
            }

            /* Node API checks run once per idat case */
            if ((repCount == 0U) &&
                !TISP_memoryBandwidthTest_checkParamApi(k0.get(), currPrm.memSize, currPrm.blockWriteCount, testNum)) {
               apiFail = 1;
            }
            if (!TISP_memoryBandwidthTest_checkCleanInternalBuffers(k0.get(), pMem, pCounter, currPrm, testNum)) {
               apiFail = 1;
            }

            currentTestFail = ((stateFail != 0) || (apiFail != 0)) ? 1 : 0;

            fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            archCycles = (uint64_t) currPrm.memSize * currPrm.blockWriteCount;
            estCycles  = archCycles;

            sprintf(desc, "memSize = %u, blockWriteCount = %u, numBlocks = %u", currPrm.memSize,
                    currPrm.blockWriteCount, currPrm.numBlocks);

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV, "TISP_memoryBandwidthTest, %d, %u, %u, %u, %d, %d, %d, %d\n", testNum, currPrm.memSize,
                    currPrm.blockWriteCount, currPrm.numBlocks, pProfile[3 * tpi], pProfile[3 * tpi + 1],
                    pProfile[3 * tpi + 2], !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.memSize, archCycles, estCycles, currentTestFail, desc);
            k0.reset();
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "memSize = %u, stateWidth = %u", currPrm.memSize, currPrm.stateWidth);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?
      } // end repetitions
   } // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   // the constructor's error paths, once per run
   const bool constructorPass = TISP_memoryBandwidthTest_checkConstructorErrors(myL2Heap);
   fail                       = (constructorPass && (fail == 0)) ? 0 : 1;
   TISP::handleAllocator().reset();
   TISP::nodeAllocator().reset();
   printf("\nConstructor error checks: %s\n", constructorPass ? "PASS" : "FAIL");

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_memoryBandwidthTest_d(&pProfile[0], 0);
}

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[256 * 3] = {0};

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   if (fail == 0)
      printf("Test Pass!\n");
   else
      printf("Test Fail!\n");

   int i;
   for (i = 0; i < test_cases; i++) {
      printf("Test %4d: Cold Cycles = %8d, Warm Cycles = %8d, Warm Cycles WRB = "
             "%8d\n",
             i, profile[3 * i], profile[3 * i + 1], profile[3 * i + 2]);
   }
#endif
   return 0;
}

#ifdef __cplusplus
}
#endif
