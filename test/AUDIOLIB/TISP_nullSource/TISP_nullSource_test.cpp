// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <cstring>
#include <memory>
#include <vector>
#include <tisp.hpp>

// include test data for this kernel
#include "TISP_nullSource_idat.h"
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


static const uint8_t kSentinel = 0xA5;

static std::unique_ptr<TISP::VirtualOp> TISP_nullSource_createKernelObject(const TISP::TISP_BufDescList *pInputs,
                                                                          const TISP::TISP_BufDescList *pOutputs,
                                                                          uint32_t                       dataType,
                                                                          TISP::ErrorCtxt               &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return std::make_unique<TISP::AUDIOLIB::nullSource<float>>(pInputs, pOutputs, "nullSource", 0U, errorCtx);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      return std::make_unique<TISP::AUDIOLIB::nullSource<double>>(pInputs, pOutputs, "nullSource", 0U, errorCtx);
   }
   else if (dataType == AUDIOLIB_INT32) {
      return std::make_unique<TISP::AUDIOLIB::nullSource<int32_t>>(pInputs, pOutputs, "nullSource", 0U, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_nullSource_createKernelObject",
                                        "unsupported data type for nullSource kernel");
      return nullptr;
   }
}

static TISP::Types TISP_nullSource_toTispType(uint32_t dataType)
{
   if (dataType == AUDIOLIB_FLOAT64) {
      return TISP::Types::kFloat64;
   }
   return (dataType == AUDIOLIB_INT32) ? TISP::Types::kInt32 : TISP::Types::kFloat32;
}

int TISP_nullSource_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   uint32_t k = 0;
   uint32_t testNum;

   TISP_nullSource_testParams_t *prm;
   TISP_nullSource_testParams_t  currPrm;
   TISP_nullSource_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_nullSource");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_nullSource.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "NumOutputs, WidthOut, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   for (tpi = 0; tpi < test_cases; tpi++) {
      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {

         currentTestFail = 0;

         const size_t dataSize   = AUDIOLIB_sizeof(currPrm.dataType);
         const size_t numOutputs = currPrm.numOutputs;
         const size_t widthOut   = currPrm.widthOut;
         const size_t strideOut  = static_cast<size_t>(currPrm.strideOutElements);
         const size_t numBlocks  = currPrm.numBlocks;
         const size_t outSize    = strideOut; // one row of strideOut bytes per output pin

         // Two sets of buffers so setAddr rebinding can be checked
         std::vector<decltype(myL2Heap.allocate64ByteAligned<uint8_t>(0))> outBufs;
         std::vector<decltype(myL2Heap.allocate64ByteAligned<uint8_t>(0))> outBufsAlt;
         bool                                                              allocOk = true;
         for (size_t i = 0; i < numOutputs; i++) {
            outBufs.push_back(myL2Heap.allocate64ByteAligned<uint8_t>(outSize));
            outBufsAlt.push_back(myL2Heap.allocate64ByteAligned<uint8_t>(outSize));
            allocOk = allocOk && outBufs.back().get() && outBufsAlt.back().get();
         }

         /* Only run the test if the buffer allocations fit in the heap */
         if (allocOk) {
            const TISP::Types                 tispType = TISP_nullSource_toTispType(currPrm.dataType);
            std::vector<TISP::TISP_BufDesc2D> outDescs(numOutputs);
            for (size_t i = 0; i < numOutputs; i++) {
               memset(outBufs[i].get(), kSentinel, outSize);
               memset(outBufsAlt[i].get(), kSentinel, outSize);
               outDescs[i].pBuf         = outBufs[i].get();
               outDescs[i].dataType     = tispType;
               outDescs[i].width        = widthOut;
               outDescs[i].height       = 1U;
               outDescs[i].pitchBytes   = strideOut;
               outDescs[i].isInterleave = 0U;
            }
            const TISP::TISP_BufDescList outputList = {outDescs.data(), numOutputs};

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = TISP_nullSource_createKernelObject(nullptr, &outputList, currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

            // pin count and addresses reported by the node
            if (k0->getNumInputs() != 0U || k0->getNumOutputs() != numOutputs) {
               currentTestFail = 1;
            }
            for (size_t i = 0; i < numOutputs; i++) {
               if (k0->getOutputAddr(i) != outBufs[i].get()) {
                  currentTestFail = 1;
               }
            }
            if (k0->getOutputAddr(numOutputs) != nullptr) {
               currentTestFail = 1;
            }

            TISP::SetAddr_t kAddr;

            for (size_t n = 0; n < numBlocks; n++) {
               // alternate between the two buffer sets
               for (size_t i = 0; i < numOutputs; i++) {
                  kAddr.dst[i] = ((n & 1U) != 0U) ? outBufsAlt[i].get() : outBufs[i].get();
               }
               k0->setAddr(kAddr, TISP::kAddrModeOut);

               TI_profile_start(TI_PROFILE_KERNEL_OPT);
               k0->exec();
               TI_profile_stop();

               for (size_t i = 0; i < numOutputs; i++) {
                  if (k0->getOutputAddr(i) != kAddr.dst[i]) {
                     currentTestFail = 1;
                  }
               }
            }

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (k = 0; k < NUM_REPS; k++) {
               for (size_t n = 0; n < numBlocks; n++) {
                  for (size_t i = 0; i < numOutputs; i++) {
                     kAddr.dst[i] = ((n & 1U) != 0U) ? outBufsAlt[i].get() : outBufs[i].get();
                  }

                  TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

                  k0->setAddr(kAddr, TISP::kAddrModeOut);

                  TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
                  k0->exec();
                  TI_profile_stop();
               }
            }

            for (size_t n = 0; n < numBlocks; n++) {
               for (size_t i = 0; i < numOutputs; i++) {
                  kAddr.dst[i] = ((n & 1U) != 0U) ? outBufsAlt[i].get() : outBufs[i].get();
               }
               k0->setAddr(kAddr, TISP::kAddrModeOut);

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
               k0->exec();
               TI_profile_stop();
            }

            // NullSource must leave every output buffer untouched
            for (size_t i = 0; i < numOutputs; i++) {
               for (size_t b = 0; b < outSize; b++) {
                  if (outBufs[i].get()[b] != kSentinel || outBufsAlt[i].get()[b] != kSentinel) {
                     currentTestFail = 1;
                  }
               }
            }

            fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc, "sentinel check | numOutputs=%d, Data size=%d ", (int) numOutputs, (int) dataSize);

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_nullSource, %d, %d,  "
                    "%d, %d, %d, %d, %.2f, %d\n",
                    testNum, 0, (int) numOutputs, (int) widthOut, 0, pProfile[3 * tpi + 1], 0.0, !currentTestFail);

            TI_profile_add_test(testNum++, numOutputs * widthOut, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, numOutputs=%d, widthOut=%d", (int) dataSize, (int) numOutputs, (int) widthOut);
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
   return TISP_nullSource_d(&pProfile[0], 0);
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
