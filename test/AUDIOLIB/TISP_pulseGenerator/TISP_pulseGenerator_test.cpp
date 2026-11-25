// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

// include test data for this kernel
#include "TISP_pulseGenerator_cn.h"
#include "TISP_pulseGenerator_idat.h"
#include "common/AUDIOLIB_bufParams.h"

#include <math.h>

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

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_pulseGenerator_createNode(void            *pOut,
                                                                size_t           widthOut,
                                                                int32_t          samplingRate,
                                                                float            period,
                                                                float            onTime,
                                                                int32_t          isOn,
                                                                TISP::ErrorCtxt &errorCtx)
{
   // One output row of widthOut samples, packed
   const TISP::TISP_BufDesc2D outDesc = {pOut, TISP::ElementDType<T>::value, widthOut, 1U, widthOut * sizeof(T), 0U};

   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   TISP::AUDIOLIB::PulseGeneratorConfig config;
   config.samplingRate = samplingRate;

   TISP::AUDIOLIB::PulseGeneratorTunableParams<T> params;
   params.period = period;
   params.onTime = onTime;
   params.isOn   = isOn;

   return std::make_unique<TISP::AUDIOLIB::PulseGenerator<T>>(nullptr, &outputs, &config, &params, "PulseGenerator", 0,
                                                              errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_pulseGenerator_createKernelObject(void            *pOut,
                                                                        size_t           widthOut,
                                                                        int32_t          samplingRate,
                                                                        float            period,
                                                                        float            onTime,
                                                                        int32_t          isOn,
                                                                        uint32_t         dataType,
                                                                        TISP::ErrorCtxt &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_pulseGenerator_createNode<float>(pOut, widthOut, samplingRate, period, onTime, isOn, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_pulseGenerator_createKernelObject",
                                        "unsupported data type for PulseGenerator kernel");
      return nullptr;
   }
}

/* Applies the changes scheduled before block n (0-based): isOn off, then isOn on, then the new period and on-time.
 * Returns false if setParams failed. */
static bool TISP_pulseGenerator_applyBlockChanges(TISP::VirtualOp                        *k0,
                                                  const TISP_pulseGenerator_testParams_t &prm,
                                                  size_t                                  n,
                                                  TISP::ErrorCtxt                        &errorCtx)
{
   const uint16_t kIsOn   = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kIsOn);
   const uint16_t kPeriod = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kPeriod);
   const uint16_t kOnTime = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kOnTime);

   if ((size_t) prm.isOnOffFrame == n) {
      int32_t isOn = 0;
      k0->setParams(kIsOn, &isOn, sizeof(isOn), errorCtx);
   }
   if (errorCtx.isSuccess() && ((size_t) prm.isOnOnFrame == n)) {
      int32_t isOn = 1;
      k0->setParams(kIsOn, &isOn, sizeof(isOn), errorCtx);
   }
   if (errorCtx.isSuccess() && ((size_t) prm.changeFrame == n)) {
      float period = prm.nextPeriod;
      float onTime = prm.nextOnTime;
      k0->setParams(kPeriod, &period, sizeof(period), errorCtx);
      if (errorCtx.isSuccess()) {
         k0->setParams(kOnTime, &onTime, sizeof(onTime), errorCtx);
      }
   }
   if (!errorCtx.isSuccess()) {
      printf("\nError setting params before block %zu: %s\n", n, errorCtx.getMessage());
   }
   return errorCtx.isSuccess();
}

/* Applies the same changes as TISP_pulseGenerator_applyBlockChanges to the natural-C state. */
static void TISP_pulseGenerator_applyBlockChangesCn(TISP_pulseGenerator_cnState_t          *pState,
                                                    const TISP_pulseGenerator_testParams_t &prm,
                                                    size_t                                  n,
                                                    float                                  *pPeriod,
                                                    float                                  *pOnTime)
{
   int32_t isOn = pState->isOn;

   if ((size_t) prm.isOnOffFrame == n) {
      isOn = 0;
   }
   if ((size_t) prm.isOnOnFrame == n) {
      isOn = 1;
   }
   if ((size_t) prm.changeFrame == n) {
      *pPeriod = prm.nextPeriod;
      *pOnTime = prm.nextOnTime;
   }
   TISP_pulseGenerator_cn_set(pState, *pPeriod, *pOnTime, isOn, prm.samplingRate);
}

/* Invalid tunable params must be rejected and leave the node's params unchanged. Returns true on the expected
 * behaviour. */
static bool TISP_pulseGenerator_checkInvalidParams(TISP::VirtualOp *k0, const TISP_pulseGenerator_testParams_t &prm)
{
   TISP::ErrorCtxt errorCtx;
   bool            pass = true;

   const uint16_t kIsOn   = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kIsOn);
   const uint16_t kPeriod = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kPeriod);
   const uint16_t kOnTime = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kOnTime);
   const uint16_t kAll    = static_cast<uint16_t>(TISP::AUDIOLIB::PulseGeneratorParamId::kAll);

   float   negative = -1.0f;
   float   notANum  = NAN;
   float   infinite = INFINITY;
   int32_t badIsOn  = 2;

   pass = pass && !k0->setParams(kPeriod, &negative, sizeof(negative), errorCtx);
   errorCtx.reset();
   pass = pass && !k0->setParams(kOnTime, &notANum, sizeof(notANum), errorCtx);
   errorCtx.reset();
   pass = pass && !k0->setParams(kPeriod, &infinite, sizeof(infinite), errorCtx);
   errorCtx.reset();
   pass = pass && !k0->setParams(kIsOn, &badIsOn, sizeof(badIsOn), errorCtx);
   errorCtx.reset();
   pass = pass && !k0->setParams(kPeriod, &negative, sizeof(negative) - 1U, errorCtx);
   errorCtx.reset();

   TISP::AUDIOLIB::PulseGeneratorTunableParams<float> readBack;
   size_t                                             readBackSize = sizeof(readBack);
   k0->getParams(kAll, &readBack, &readBackSize, errorCtx);
   pass = pass && errorCtx.isSuccess() && (readBackSize == sizeof(readBack)) && (readBack.period == prm.period) &&
          (readBack.onTime == prm.onTime) && (readBack.isOn == prm.isOn);

   if (!pass) {
      printf("\nInvalid PulseGenerator params were not rejected, or changed the node's params\n");
   }
   return pass;
}

int TISP_pulseGenerator_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_pulseGenerator_testParams_t *prm;
   TISP_pulseGenerator_testParams_t  currPrm;
   TISP_pulseGenerator_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_pulseGenerator");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_pulseGenerator.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "widthOut, numBlocks, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   for (tpi = 0; tpi < test_cases; tpi++) {
      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {
         int32_t status_nat_vs_opt = TI_TEST_KERNEL_FAIL;
         int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;

         /* Sometimes, depending on certain compile flags, the test will be
          * marked PASS even if no comparison is done. This flag is to detect
          * if a comparison was done or not                                   */
         int32_t comparisonDone = 0;

         currentTestFail   = 0;
         size_t dataSize   = AUDIOLIB_sizeof(currPrm.dataType);
         size_t widthOut   = currPrm.numSamples;
         size_t numBlocks  = currPrm.numBlocks;
         size_t frameSize  = widthOut * dataSize; // bytes per frame: one row of widthOut
         size_t outputSize = numBlocks * frameSize;

         auto pOut = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);

         void *pOutCn = (void *) ddrBuffer;

         bool ddrFits = (outputSize <= sizeof(ddrBuffer));

         /* Only run the test if the buffer allocations fit in the heap and DDR */
         if (pOut.get() && pOutCn && ddrFits) {
            memset(pOutCn, 0, outputSize);

            if (prm[tpi].testPattern == STATIC) {
               sprintf(testPatternString, "STATIC");
            }
            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;

            auto k0 = TISP_pulseGenerator_createKernelObject(pOut.get(), widthOut, currPrm.samplingRate, currPrm.period,
                                                             currPrm.onTime, currPrm.isOn, currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               TI_profile_stop();
               fclose(fpOutputCSV);
               return -1;
            }

            TI_profile_stop();

            if (!TISP_pulseGenerator_checkInvalidParams(k0.get(), currPrm)) {
               currentTestFail = 1;
            }

            /* The node carries its sample counter across exec calls, so every block is executed exactly once and in
             * order: block 0 cold, blocks 1 .. numBlocks - 2 warm, and the last block warm with write-back. Before
             * each block, the isOn / period / on-time changes scheduled there are applied. */

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // set address for block to process
            kAddrMode    = TISP::kAddrModeOut;
            kAddr.dst[0] = (uint8_t *) pOut.get();

            k0->setAddr(kAddr, kAddrMode);

            if (!TISP_pulseGenerator_applyBlockChanges(k0.get(), currPrm, 0, errorCtx)) {
               currentTestFail = 1;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (size_t n = 1; (n + 1) < numBlocks; n++) {

               // set address for block to process
               kAddrMode    = TISP::kAddrModeOut;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * frameSize;

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

               if (!TISP_pulseGenerator_applyBlockChanges(k0.get(), currPrm, n, errorCtx)) {
                  currentTestFail = 1;
               }

               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut.get(); // treat output as bytes to be data type agnostic
            for (k = 0; k < outputSize; k++) {
               outSum += *pOutTemp;
               pOutTemp++;
            }

            // dummy store of outSum to insure that the compiler does not remove it.
            volatileSum = outSum;

            /* Block 0 has already run; with a single block there is nothing left for the write-back pass, and
             * running block 0 again would advance the sample counter a second time. */
            if (numBlocks > 1) {
               // set address for block to process
               kAddrMode    = TISP::kAddrModeOut;
               kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * frameSize;
               k0->setAddr(kAddr, kAddrMode);

               if (!TISP_pulseGenerator_applyBlockChanges(k0.get(), currPrm, numBlocks - 1, errorCtx)) {
                  currentTestFail = 1;
               }

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            TISP_pulseGenerator_cnState_t cnState;
            float                         cnPeriod = currPrm.period;
            float                         cnOnTime = currPrm.onTime;
            TISP_pulseGenerator_cn_init(&cnState);
            TISP_pulseGenerator_cn_set(&cnState, cnPeriod, cnOnTime, currPrm.isOn, currPrm.samplingRate);
            for (size_t n = 0; n < numBlocks; n++) {
               TISP_pulseGenerator_applyBlockChangesCn(&cnState, currPrm, n, &cnPeriod, &cnOnTime);
               AUDIOLIB_pulseGenerator_cn(&cnState, (void *) ((int8_t *) pOutCn + n * frameSize), currPrm.dataType,
                                          widthOut);
            }

            /* The output is exactly 0.0 or 1.0, so both comparisons are exact */
            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D_float((void *) ((int8_t *) pOut.get() + n * frameSize),
                                                            (void *) ((int8_t *) pOutCn + n * frameSize), 0.0, 0.0,
                                                            widthOut, 1, frameSize, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {

               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {

                  if (currPrm.dataType == AUDIOLIB_FLOAT32) {
                     void *pOutFrame = (void *) ((int8_t *) pOut.get() + n * frameSize);
                     void *pRefFrame = (void *) ((float *) currPrm.staticOut + n * widthOut);
                     status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(pOutFrame, pRefFrame, 0.0, 0.0, widthOut, 1,
                                                                            frameSize, frameSize, dataSize);
                  }
               }
            }
            else {
               /* Set to pass since it wasn't supposed to run. */
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
            }
            /* Set the 'fail' flag based on test vector comparison results */

            currentTestFail =
                ((status_nat_vs_opt == TI_TEST_KERNEL_FAIL) || (status_ref_vs_opt == TI_TEST_KERNEL_FAIL) ||
                 (comparisonDone == 0) || (currentTestFail == 1))
                    ? 1
                    : 0;

            fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc, "%s generated output | Data size=%d ", testPatternString, AUDIOLIB_sizeof(currPrm.dataType));

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_pulseGenerator, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.numSamples, currPrm.numBlocks, archCycles,
                    pProfile[3 * tpi + 1], ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles),
                    !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.numSamples, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, widthOut size=%d, numBlocks=%d", AUDIOLIB_sizeof(currPrm.dataType),
                    currPrm.numSamples, currPrm.numBlocks);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?
      }    // end repetitions
   }       // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_pulseGenerator_d(&pProfile[0], 0);
}

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[256 * 3];

   /* TISP_TEST_init(); */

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
