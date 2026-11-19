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
#include "TISP_constantSource_cn.h"
#include "TISP_constantSource_idat.h"
#include "common/AUDIOLIB_bufParams.h"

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

// Allocation granularity of allocate64ByteAligned<>
static constexpr size_t kAllocAlignBytes = 64U;

// Control buffer allocation in bytes: only element 0 is read by the kernel, so one aligned block is enough
static constexpr size_t kControlBufBytes = kAllocAlignBytes;

// Control value of block n: changes every block to check that exec() re-reads control[0]
static float blockControl(float controlValue, size_t n) { return controlValue * static_cast<float>(n + 1U); }

int TISP_constantSource_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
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

   TISP_constantSource_testParams_t *prm;
   TISP_constantSource_testParams_t  currPrm;
   TISP_constantSource_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_constantSource");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_constantSource.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "widthOut, HeightIn, Arch cycles, EVM "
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

         currentTestFail    = 0;
         size_t dataSize    = AUDIOLIB_sizeof(currPrm.dataType);
         size_t widthOut    = currPrm.numSamples;
         size_t numChannels = currPrm.numChannels;
         size_t numBlocks   = currPrm.numBlocks;
         size_t outPitch    = currPrm.outPitch * dataSize; // output row pitch in bytes
         size_t frameElems  = widthOut * numChannels;
         size_t frameSize   = outPitch * numChannels; // bytes per output frame: numChannels rows of outPitch
         size_t refPitch    = widthOut * dataSize;    // reference frames are packed
         size_t refSize     = frameElems * dataSize;
         size_t outputSize  = numBlocks * frameSize;

         auto pOutHeap = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
         auto pCtl     = myL2Heap.allocate64ByteAligned<uint8_t>(kControlBufBytes);

         // outputDataLocation: 0 -> L2 heap, 1 -> MSMC. C7504/C7524 builds have no MSMC buffer, so they stay in L2.
         uint8_t *pOut = pOutHeap.get();
#if !defined(__C7504__) && !defined(__C7524__)
         bool outInMsmc = (currPrm.outputDataLocation == 1U);
         if (outInMsmc) {
            pOut = (outputSize <= sizeof(msmcBuffer)) ? reinterpret_cast<uint8_t *>(msmcBuffer) : nullptr;
         }
#endif

         void *pOutCn = (void *) ddrBuffer;

         bool ddrFits = ((numBlocks * refSize) <= sizeof(ddrBuffer));

         /* Only run the test if the buffer allocations fit in the heap and DDR */
         if (pOut && pCtl.get() && pOutCn && ddrFits) {
            memset(pOutCn, 0, numBlocks * refSize);
            float *pCtlF = reinterpret_cast<float *>(pCtl.get());
            pCtlF[0]     = blockControl(currPrm.controlValue, 0U);

            if (prm[tpi].testPattern == STATIC) {
               sprintf(testPatternString, "STATIC");
            }
            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;

            // Optional control input: one buffer of one sample
            const TISP::TISP_BufDesc2D   ctlDesc = {pCtl.get(), TISP::ElementDType<float>::value, 1U, 1U, dataSize, 0U};
            const TISP::TISP_BufDescList inputs  = {&ctlDesc, 1U};

            // One non-interleaved output buffer: numChannels rows of widthOut samples, row pitch outPitch
            const TISP::TISP_BufDesc2D outDesc = {
                pOut, TISP::ElementDType<float>::value, widthOut, numChannels, outPitch, 0U};
            const TISP::TISP_BufDescList         outputs = {&outDesc, 1U};
            TISP::AUDIOLIB::ConstantSourceConfig config;
            config.value      = currPrm.value;
            config.hasControl = currPrm.hasControl;

            auto k0 = std::make_unique<TISP::AUDIOLIB::ConstantSource<float>>(
                (currPrm.hasControl != 0U) ? &inputs : nullptr, &outputs, &config, "constantSource", 0, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // set addresses for block to process
            kAddrMode    = TISP::kAddrModeInOut;
            kAddr.src[0] = pCtl.get();
            kAddr.dst[0] = (uint8_t *) pOut;

            k0->setAddr(kAddr, kAddrMode);

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (k = 0; (k + 2) < numBlocks; k++) {

               // set address for block to process
               kAddrMode    = TISP::kAddrModeOut;
               kAddr.dst[0] = (uint8_t *) pOut + (k + 1) * frameSize;
               pCtlF[0]     = blockControl(currPrm.controlValue, k + 1);

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut; // treat output as bytes to be data type agnostic
            for (k = 0; k < outputSize; k++) {
               outSum += *pOutTemp;
               pOutTemp++;
            }

            // dummy store of outSum to insure that the compiler does not remove it.
            volatileSum = outSum;

            if (numBlocks != 1) {
               // set address for block to process
               kAddrMode    = TISP::kAddrModeOut;
               kAddr.dst[0] = (uint8_t *) pOut + (numBlocks - 1) * frameSize;
               pCtlF[0]     = blockControl(currPrm.controlValue, numBlocks - 1);
               k0->setAddr(kAddr, kAddrMode);

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            for (size_t n = 0; n < numBlocks; n++) {
               TISP_constantSource_cn((void *) ((int8_t *) pOutCn + n * refSize), frameElems, currPrm.value,
                                      currPrm.hasControl, blockControl(currPrm.controlValue, n));
            }

            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2DDualStride_float(
                   (void *) ((int8_t *) pOut + n * frameSize), (void *) ((int8_t *) pOutCn + n * refSize), 0.01,
                   (double) powf(2, -10), widthOut, numChannels, outPitch, refPitch, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {

               // The static reference holds the first block (control value of block 0)
               status_ref_vs_opt =
                   TI_compare_mem_2DDualStride_float((void *) pOut, currPrm.staticOut, 0.01, (double) powf(2, -10),
                                                     widthOut, numChannels, outPitch, refPitch, dataSize);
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

            sprintf(desc, "%s generated input | Data size=%d ", testPatternString, AUDIOLIB_sizeof(currPrm.dataType));

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_constantSource, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.numSamples, currPrm.numChannels, archCycles,
                    pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.numSamples * currPrm.numChannels, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, widthOut size=%d, heightIn size=%d", AUDIOLIB_sizeof(currPrm.dataType),
                    currPrm.numSamples, currPrm.numChannels);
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
   return TISP_constantSource_d(&pProfile[0], 0);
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
