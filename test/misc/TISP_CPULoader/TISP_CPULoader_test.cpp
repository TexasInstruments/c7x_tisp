// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstdint>
#include <cstring>

// include test infrastructure
#include "../common/TISP_test.h"

// include test data for this kernel
#include "TISP_CPULoader.hpp"
#include "TISP_CPULoader_idat.hpp"
#include <TISP_ErrorCtxt.hpp>
#include <memory>

/* Allowed overshoot of the fastest warm run above the requested ticks: exec call overhead (about 41 ticks on C7504)
 * plus one polling iteration of the wait loop */
#define CPULOADER_MAX_OVERSHOOT (64U)

/* Number of warm runs that train the branch predictor and the instruction cache */
#define CPULOADER_NUM_WARM_REPS (100U)

using CpuLoaderNode    = TISP::misc::CPULoader;
using CpuLoaderId      = TISP::misc::CPULoaderParamId;
using CpuLoaderTunable = TISP::misc::CPULoaderTunableParams;

/* Upper bound of the warm run for a requested tick count */
static inline uint64_t warmLimit(uint32_t ticks) { return (uint64_t) ticks + CPULOADER_MAX_OVERSHOOT; }

/* Runs the warm execs and reports the fastest one as the warm cycles; an interrupt can only lengthen a run */
static uint64_t runWarm(CpuLoaderNode *pNode, uint32_t ticks, bool *pTooShort)
{
   uint64_t minWarm = UINT64_MAX;

   *pTooShort = false;
   for (uint32_t warmIdx = 0; warmIdx < CPULOADER_NUM_WARM_REPS; warmIdx++) {
      TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);
      TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
      pNode->exec();
      TI_profile_stop();

      const uint64_t warm = (uint64_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
      if (warm < ticks) {
         *pTooShort = true;
      }
      if (warm < minWarm) {
         minWarm = warm;
      }
   }
   cycles[TI_PROFILE_KERNEL_OPT_WARM] = minWarm;

   return minWarm;
}

/* Checks that the error context reports a failure, as expected for invalid arguments */
static int32_t expectError(bool ok, const TISP::ErrorCtxt &errorCtx, const char *what, int32_t testNum)
{
   int32_t failed = 0;

   if (ok || errorCtx.isSuccess()) {
      printf("testNum %d: expected error not reported: %s\n", testNum, what);
      failed = 1;
   }

   return failed;
}

/* Reads the tick count of the node back with getParams */
static bool readCycles(CpuLoaderNode *pNode, uint32_t *pCycles)
{
   TISP::ErrorCtxt errorCtx;
   size_t          size = sizeof(uint32_t);

   *pCycles = 0xFFFFFFFFU;
   (void) pNode->getParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), pCycles, &size, errorCtx);

   return errorCtx.isSuccess() && (size == sizeof(uint32_t));
}

/* Checks that the node params string reports the given tick count */
static int32_t
checkParamsString(const CpuLoaderNode *pNode, uint32_t numCyclesPerBlock, const char *what, int32_t testNum)
{
   int32_t failed = 0;
   char    expected[64];

   (void) snprintf(expected, sizeof(expected), "numCyclesPerBlock=%u", numCyclesPerBlock);
   if (strcmp(pNode->getNodeParams(), expected) != 0) {
      printf("testNum %d: params string \"%s\" != \"%s\" (%s)\n", testNum, pNode->getNodeParams(), expected, what);
      failed = 1;
   }

   return failed;
}

/* Node API checks: parameter round trips and error paths */
static int32_t apiChecks(CpuLoaderNode *pNode, uint32_t numCyclesPerBlock, int32_t testNum)
{
   int32_t  failed = 0;
   uint32_t u32Val = 0U;

   /* the constructor value reads back */
   if (!readCycles(pNode, &u32Val) || (u32Val != numCyclesPerBlock)) {
      printf("testNum %d: constructor value not read back\n", testNum);
      failed = 1;
   }
   failed |= checkParamsString(pNode, numCyclesPerBlock, "after constructor", testNum);

   /* kNumCyclesPerBlock round trip */
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = 777U;
      (void) pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, sizeof(u32Val),
                              errorCtx);
      uint32_t readBack = 0U;
      if (!errorCtx.isSuccess() || !readCycles(pNode, &readBack) || (readBack != 777U)) {
         printf("testNum %d: kNumCyclesPerBlock round trip failed\n", testNum);
         failed = 1;
      }
   }

   /* kAll round trip */
   {
      TISP::ErrorCtxt  errorCtx;
      CpuLoaderTunable setAll;
      CpuLoaderTunable getAll;
      size_t           allSize = sizeof(getAll);

      setAll.numCyclesPerBlock = 4321U;
      getAll.numCyclesPerBlock = 0U;
      (void) pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kAll), &setAll, sizeof(setAll), errorCtx);
      (void) pNode->getParams(static_cast<uint16_t>(CpuLoaderId::kAll), &getAll, &allSize, errorCtx);
      if (!errorCtx.isSuccess() || (getAll.numCyclesPerBlock != 4321U) || (allSize != sizeof(getAll))) {
         printf("testNum %d: kAll round trip failed\n", testNum);
         failed = 1;
      }
   }

   /* the largest accepted value, then a rejected one that leaves the node unchanged */
   {
      TISP::ErrorCtxt maxCtx;
      u32Val = TISP::misc::kCPULoaderMaxCyclesPerBlock;
      (void) pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, sizeof(u32Val), maxCtx);
      uint32_t readBack = 0U;
      if (!maxCtx.isSuccess() || !readCycles(pNode, &readBack) ||
          (readBack != TISP::misc::kCPULoaderMaxCyclesPerBlock)) {
         printf("testNum %d: maximum tick count not accepted\n", testNum);
         failed = 1;
      }

      TISP::ErrorCtxt badCtx;
      u32Val = TISP::misc::kCPULoaderMaxCyclesPerBlock + 1U;
      failed |= expectError(
          pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, sizeof(u32Val), badCtx),
          badCtx, "tick count above the maximum", testNum);
      if (!readCycles(pNode, &readBack) || (readBack != TISP::misc::kCPULoaderMaxCyclesPerBlock)) {
         printf("testNum %d: rejected tick count changed the node\n", testNum);
         failed = 1;
      }
      failed |= checkParamsString(pNode, TISP::misc::kCPULoaderMaxCyclesPerBlock, "after rejected value", testNum);

      TISP::ErrorCtxt  badAllCtx;
      CpuLoaderTunable badAll;
      badAll.numCyclesPerBlock = TISP::misc::kCPULoaderMaxCyclesPerBlock + 1U;
      failed |=
          expectError(pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kAll), &badAll, sizeof(badAll), badAllCtx),
                      badAllCtx, "kAll tick count above the maximum", testNum);
   }

   /* restore the case value so the timing runs that follow are the ones of the case */
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = numCyclesPerBlock;
      (void) pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, sizeof(u32Val),
                              errorCtx);
      if (!errorCtx.isSuccess()) {
         printf("testNum %d: restore failed\n", testNum);
         failed = 1;
      }
      failed |= checkParamsString(pNode, numCyclesPerBlock, "after restore", testNum);
   }

   /* error paths */
   {
      TISP::ErrorCtxt errorCtx;
      failed |= expectError(
          pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), nullptr, sizeof(u32Val), errorCtx),
          errorCtx, "null value", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = 0U;
      failed |=
          expectError(pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, 1U, errorCtx),
                      errorCtx, "payload too small", testNum);
   }
   {
      TISP::ErrorCtxt  errorCtx;
      CpuLoaderTunable allParams;
      failed |= expectError(pNode->setParams(static_cast<uint16_t>(CpuLoaderId::kAll), &allParams, 1U, errorCtx),
                            errorCtx, "kAll payload too small", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |=
          expectError(pNode->setParams(99U, &u32Val, sizeof(u32Val), errorCtx), errorCtx, "invalid paramId", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      size_t          tiny = 1U;
      failed |= expectError(
          pNode->getParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, &tiny, errorCtx), errorCtx,
          "get buffer too small", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |= expectError(
          pNode->getParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &u32Val, nullptr, errorCtx),
          errorCtx, "null size", testNum);
   }

   return failed;
}

/* Constructor error paths */
static int32_t constructorChecks(int32_t testNum)
{
   int32_t failed = 0;

   {
      TISP::ErrorCtxt errorCtx;
      CpuLoaderNode   node(nullptr, nullptr, nullptr, "CPULoader", 0, errorCtx);
      failed |= expectError(false, errorCtx, "null default params", testNum);
   }
   {
      TISP::ErrorCtxt  errorCtx;
      CpuLoaderTunable params;
      params.numCyclesPerBlock = TISP::misc::kCPULoaderMaxCyclesPerBlock + 1U;
      CpuLoaderNode node(nullptr, nullptr, &params, "CPULoader", 0, errorCtx);
      failed |= expectError(false, errorCtx, "default tick count above the maximum", testNum);
   }

   return failed;
}

int TISP_CPULoader_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_CPULoader_testParams_t *prm;
   TISP_CPULoader_testParams_t  currPrm;
   TISP_CPULoader_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_CPULoader");

   FILE *fpOutputCSV = fopen("TISP_CPULoader.csv", "w+");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, Bit Width, Parameters, numCyclesPerBlock, Pass/Fail, Cold Cycles, "
                        "Warm Cycles, Warm Cycles WRB\n");

   for (tpi = 0; tpi < test_cases; tpi++) {

      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {
         int32_t apiFail    = 0;
         int32_t timingFail = 0;

         currentTestFail = 0;

         CpuLoaderTunable defaultParams;
         defaultParams.numCyclesPerBlock = currPrm.numCyclesPerBlock;

         TISP::ErrorCtxt errorCtx;
         auto k0 = std::make_unique<CpuLoaderNode>(nullptr, nullptr, &defaultParams, "CPULoader", 0, errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating kernel: %s\n", errorCtx.getMessage());
            return -1;
         }

         /* cold run, then warm runs; the node has no buffers, so setAddr is a no-op */
         TISP::SetAddr_t addr;
         k0->setAddr(addr, TISP::kAddrModeInOut);

         TI_profile_start(TI_PROFILE_KERNEL_OPT);
         k0->exec();
         TI_profile_stop();

         uint32_t expectCycles = currPrm.numCyclesPerBlock;
         bool     warmTooShort = false;
         uint64_t minWarm      = runWarm(k0.get(), expectCycles, &warmTooShort);

         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
         k0->exec();
         TI_profile_stop();

#if !defined(_HOST_BUILD)
         /* Every run must take at least the requested ticks. The fastest warm run must also stay within the
          * overshoot allowance. */
         if (((uint64_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT) < expectCycles) || warmTooShort ||
             ((uint64_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB) < expectCycles) ||
             (minWarm > warmLimit(expectCycles))) {
            printf("testNum %d: timing outside the bounds for %u ticks\n", testNum, expectCycles);
            timingFail = 1;
         }
#else
         (void) minWarm;
#endif

         /* the retuned tick count takes effect on the next exec */
         if (currPrm.retuneCycles != currPrm.numCyclesPerBlock) {
            TISP::ErrorCtxt setCtx;
            uint32_t        retune = currPrm.retuneCycles;
            (void) k0->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &retune, sizeof(retune),
                                 setCtx);
            if (!setCtx.isSuccess()) {
               printf("\nError setting tick count: %s\n", setCtx.getMessage());
               return -1;
            }

            /* the first exec after setParams runs with a cold cache; warm the path before measuring */
            bool     retuneTooShort = false;
            uint64_t retuneMinWarm  = runWarm(k0.get(), currPrm.retuneCycles, &retuneTooShort);

#if !defined(_HOST_BUILD)
            if (retuneTooShort || (retuneMinWarm > warmLimit(currPrm.retuneCycles))) {
               printf("testNum %d: retuned timing outside the bounds for %u ticks\n", testNum, currPrm.retuneCycles);
               timingFail = 1;
            }
#else
            (void) retuneMinWarm;
#endif

            retune = currPrm.numCyclesPerBlock;
            (void) k0->setParams(static_cast<uint16_t>(CpuLoaderId::kNumCyclesPerBlock), &retune, sizeof(retune),
                                 setCtx);
         }

         /* Node API checks run once per idat case */
         if (repCount == 0U) {
            apiFail = apiChecks(k0.get(), currPrm.numCyclesPerBlock, testNum);
            apiFail |= constructorChecks(testNum);
         }

         currentTestFail = ((timingFail != 0) || (apiFail != 0)) ? 1 : 0;
         fail            = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         archCycles = currPrm.numCyclesPerBlock;
         estCycles  = archCycles;

         sprintf(desc, "Ticks requested = %d, retune = %d", currPrm.numCyclesPerBlock, currPrm.retuneCycles);

         fprintf(fpOutputCSV, "CPULoader, %d, 0, 0, numCyclesPerBlock:%d, %d, %d, %d, %d, %d\n", testNum,
                 currPrm.numCyclesPerBlock, currPrm.numCyclesPerBlock, !currentTestFail, pProfile[3 * tpi],
                 pProfile[3 * tpi + 1], pProfile[3 * tpi + 2]);

         TI_profile_add_test(testNum++, currPrm.numCyclesPerBlock, archCycles, estCycles, currentTestFail, desc);
         k0.reset();
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      } // end repetitions
   } // end idat test cases

   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_CPULoader_d(&pProfile[0], 0);
}

#ifdef __cplusplus
extern "C" {
#endif
/* Main call for individual test projects */
#if !defined(__ONESHOTTEST) && !defined(RTL_TEST)
int tisp_main()
{
   int fail = 1;

   uint32_t profile[1024 * 3]; // up to 1024 test supported

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   int i;
   for (i = 0; i < test_cases; i++) {
      printf("Test %4d: Cold Cycles = %8d, Warm Cycles = %8d, Warm Cycles WRB = %8d\n", i, profile[3 * i],
             profile[3 * i + 1], profile[3 * i + 2]);
   }
#endif

   if (fail == 0) {
      printf("Test Pass!\n");
   }
   else {
      printf("Test Fail!\n");
   }

   return fail;
}
#endif
#ifdef __cplusplus
}
#endif
