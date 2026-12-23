// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include <algorithm>
#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <cstring>
#include <memory>
#include <vector>
#include <tisp.hpp>

// include test data for this kernel
#include "TISP_multiplexerSmooth_cn.h"
#include "TISP_multiplexerSmooth_idat.h"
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

#define AUDIOLIB_ROW_STRIDE(x, y) (((x + y) / y) * y)

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_multiplexerSmooth_createKernel(const TISP::TISP_BufDescList &inputs,
                                                                     void                         *pScratch,
                                                                     size_t                        scratchBytes,
                                                                     T                            *pGainFadeIn,
                                                                     T                            *pGainFadeOut,
                                                                     void                         *pOut,
                                                                     size_t                        widthOut,
                                                                     size_t                        heightOut,
                                                                     size_t                        strideOut,
                                                                     uint8_t                       isInterleave,
                                                                     size_t                        currentIdx,
                                                                     size_t                        sampleRate,
                                                                     float                         fadeTime,
                                                                     TISP::ErrorCtxt              &errorCtx)
{
   const TISP::TISP_BufDesc2D   outDesc = {pOut, TISP::ElementDType<T>::value, widthOut, heightOut, strideOut,
                                           isInterleave};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   const TISP::AUDIOLIB::MultiplexerSmoothTunableParams<T> tunableParams = {static_cast<uint32_t>(currentIdx)};
   return std::make_unique<TISP::AUDIOLIB::MultiplexerSmooth<T>>(&inputs, &outputs, pScratch, scratchBytes,
                                                                 pGainFadeIn, pGainFadeOut, &tunableParams, sampleRate,
                                                                 fadeTime, "MultiplexerSmooth", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_multiplexerSmooth_createKernelObject(const TISP::TISP_BufDescList &inputs,
                                                                           void                         *pScratch,
                                                                           size_t                        scratchBytes,
                                                                           void                         *pGainFadeIn,
                                                                           void                         *pGainFadeOut,
                                                                           void                         *pOut,
                                                                           size_t                        widthOut,
                                                                           size_t                        heightOut,
                                                                           size_t                        strideOut,
                                                                           uint8_t                       isInterleave,
                                                                           size_t                        currentIdx,
                                                                           size_t                        sampleRate,
                                                                           float                         fadeTime,
                                                                           uint32_t                      dataType,
                                                                           TISP::ErrorCtxt              &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_multiplexerSmooth_createKernel<float>(inputs, pScratch, scratchBytes,
                                                        static_cast<float *>(pGainFadeIn),
                                                        static_cast<float *>(pGainFadeOut), pOut, widthOut, heightOut,
                                                        strideOut, isInterleave, currentIdx, sampleRate, fadeTime,
                                                        errorCtx);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      return TISP_multiplexerSmooth_createKernel<double>(inputs, pScratch, scratchBytes,
                                                         static_cast<double *>(pGainFadeIn),
                                                         static_cast<double *>(pGainFadeOut), pOut, widthOut,
                                                         heightOut, strideOut, isInterleave, currentIdx, sampleRate,
                                                         fadeTime, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_multiplexerSmooth_createKernelObject",
                                        "unsupported data type for MultiplexerSmooth kernel");
      return nullptr;
   }
}

int TISP_multiplexerSmooth_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_multiplexerSmooth_testParams_t *prm;
   TISP_multiplexerSmooth_testParams_t  currPrm;
   TISP_multiplexerSmooth_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_multiplexerSmooth");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_multiplexerSmooth.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "widthIn, heightIn, Est cycles, EVM "
                        "cycles, EVM/Est cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);
   for (tpi = 0; tpi < test_cases; tpi++) {
      myL2Heap.reset();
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
         currentTestFail        = 0;
         size_t prevIdx         = 0;

         const size_t  dataSize     = AUDIOLIB_sizeof(currPrm.dataType);
         const size_t  numInputs    = currPrm.numInput;
         const size_t  numBlocks    = currPrm.numBlocks;
         const size_t  isInterleave = currPrm.isInterleave;
         const size_t  inSamples    = currPrm.inSamples;
         const size_t  currentIdx0  = currPrm.currentIdx;
         const size_t  sampleRate   = static_cast<size_t>(currPrm.samplingRate);
         const float   fadeTime     = currPrm.currentFadeTime;
         const size_t  widthIn      = (isInterleave == 1) ? currPrm.inChannels : inSamples;
         const size_t  heightIn     = (isInterleave == 1) ? inSamples : currPrm.inChannels;
         const size_t  strideIn     = currPrm.strideIn;  // bytes
         const size_t  strideOut    = currPrm.strideOut; // bytes
         const size_t  strideInElements  = strideIn / dataSize;
         const size_t  strideOutElements = strideOut / dataSize;
         const size_t  maxSmoothedSamples =
             (currPrm.dataType == AUDIOLIB_FLOAT64)
                 ? TISP::AUDIOLIB::MultiplexerSmooth<double>::calcSmoothedSamples(inSamples, sampleRate, fadeTime)
                 : TISP::AUDIOLIB::MultiplexerSmooth<float>::calcSmoothedSamples(inSamples, sampleRate, fadeTime);

         // the node's scratch: history and crossfade workspaces
         const size_t nodeScratchBytes =
             (currPrm.dataType == AUDIOLIB_FLOAT64)
                 ? TISP::AUDIOLIB::MultiplexerSmooth<double>::calcScratchBytes(currPrm.inChannels, inSamples,
                                                                               sampleRate, fadeTime)
                 : TISP::AUDIOLIB::MultiplexerSmooth<float>::calcScratchBytes(currPrm.inChannels, inSamples,
                                                                              sampleRate, fadeTime);

         const size_t inBlockBytes    = heightIn * strideIn;
         const size_t outBlockBytes   = heightIn * strideOut;
         const size_t gainElements    = (maxSmoothedSamples == 0) ? 1 : maxSmoothedSamples; // static tables keep one element
         const size_t historyBytes    = ((maxSmoothedSamples * currPrm.inChannels * dataSize) == 0)
                                            ? dataSize
                                            : (maxSmoothedSamples * currPrm.inChannels * dataSize);

         auto muxInput = std::make_unique<TISP::TISP_BufDesc2D[]>(numInputs);
         std::vector<decltype(myL2Heap.allocate64ByteAligned<uint8_t>(0))> inputBuffers;
         const TISP::Types elemType = (currPrm.dataType == AUDIOLIB_FLOAT64) ? TISP::Types::kFloat64
                                                                              : TISP::Types::kFloat32;
         for (size_t i = 0; i < numInputs; i++) {
            auto input             = myL2Heap.allocate64ByteAligned<uint8_t>(numBlocks * inBlockBytes);
            muxInput[i].pBuf       = input.get();
            muxInput[i].dataType   = elemType;
            muxInput[i].width      = widthIn;
            muxInput[i].height     = heightIn;
            muxInput[i].pitchBytes = strideIn;
            muxInput[i].isInterleave = static_cast<uint8_t>(isInterleave);
            inputBuffers.push_back(std::move(input));
         }

         auto  pGainFadeIn  = myL2Heap.allocate64ByteAligned<uint8_t>(gainElements * dataSize);
         auto  pGainFadeOut = myL2Heap.allocate64ByteAligned<uint8_t>(gainElements * dataSize);
         auto  pOut         = myL2Heap.allocate64ByteAligned<uint8_t>(numBlocks * outBlockBytes);
         auto  pNodeScratch = myL2Heap.allocate64ByteAligned<uint8_t>(nodeScratchBytes == 0 ? 64 : nodeScratchBytes);
         auto  pHistoryCn   = myL2Heap.allocate64ByteAligned<uint8_t>(historyBytes);
         void *pOutCn       = (void *) ddrBuffer;

         memset(pOutCn, 0, numBlocks * outBlockBytes);

         bool inputsAllocated = true;
         for (size_t i = 0; i < numInputs; i++) {
            inputsAllocated = inputsAllocated && (muxInput[i].pBuf != nullptr);
         }

         /* Only run the test if the buffer allocations fit in the heap */
         if (inputsAllocated && pGainFadeIn.get() && pGainFadeOut.get() && pOut.get() && pNodeScratch.get() &&
             pHistoryCn.get() && pOutCn) {
            for (size_t n = 0; n < numBlocks; n++) {
               for (size_t i = 0; i < numInputs; i++) {
                  TI_fillBuffer_float(currPrm.testPattern, 0, (uint8_t *) muxInput[i].pBuf + n * inBlockBytes,
                                      (uint8_t *) currPrm.staticIn[i] + n * heightIn * widthIn * dataSize, widthIn,
                                      heightIn, strideIn, dataSize, testPatternString);
               }
            }
            TI_fillBuffer_float(currPrm.testPattern, 0, pGainFadeIn.get(), currPrm.staticGainFadeIn, gainElements, 1,
                                0, dataSize, testPatternString);
            TI_fillBuffer_float(currPrm.testPattern, 0, pGainFadeOut.get(), currPrm.staticGainFadeOut, gainElements,
                                1, 0, dataSize, testPatternString);

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode = TISP::kAddrModeInOut;

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt              errorCtx;
            const TISP::TISP_BufDescList inputList = {muxInput.get(), numInputs};
            auto                         k0        = TISP_multiplexerSmooth_createKernelObject(
                inputList, pNodeScratch.get(), nodeScratchBytes, pGainFadeIn.get(), pGainFadeOut.get(), pOut.get(),
                widthIn, heightIn, strideOut, static_cast<uint8_t>(isInterleave), currentIdx0, sampleRate, fadeTime,
                currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

            uint16_t paramId = static_cast<uint16_t>(TISP::AUDIOLIB::MultiplexerSmoothParamId::kSrcIndex);

            /* Prepare run time control settings */
            size_t              step = (int) (numBlocks / 5);
            std::vector<size_t> changeTime;
            for (size_t v = 1; v < numBlocks; v += step) {
               changeTime.push_back(v);
            }
            std::vector<int> chnageIdx = {(int) numInputs - 1, (int) static_cast<int>((numInputs - 1) / 2),
                                          (int) numInputs, -1, 0};

            /* Runs every block through the node, switching the source at run time */
            auto runBlocks = [&](int profileId) {
               for (size_t n = 0; n < numBlocks; n++) {
                  /* Switch scrIdx in run time */
                  auto it = std::find(changeTime.begin(), changeTime.end(), n);
                  if (it != changeTime.end()) {
                     std::size_t idx = static_cast<std::size_t>(it - changeTime.begin());
                     k0->setParams(paramId, &chnageIdx[idx], sizeof(chnageIdx[idx]), errorCtx);
                     if (!errorCtx.isSuccess()) {
                        if (chnageIdx[idx] >= 0 && chnageIdx[idx] < (int) numInputs) {
                           printf("\nError setting parameters: %s\n", errorCtx.getMessage());
                        }
                        errorCtx.reset();
                     }
                  }

                  // set address for block to process
                  for (size_t i = 0; i < numInputs; i++) {
                     kAddr.src[i] = (uint8_t *) muxInput[i].pBuf + n * inBlockBytes;
                  }
                  kAddr.dst[0] = (uint8_t *) pOut.get() + n * outBlockBytes;
                  k0->setAddr(kAddr, kAddrMode);

                  TI_profile_start(profileId);

                  // Execute the kernel
                  k0->exec();

                  TI_profile_stop();
               }
            };

            runBlocks(TI_PROFILE_KERNEL_OPT);

            /* Reference: same source schedule, own zeroed history */
            memset(pHistoryCn.get(), 0, historyBytes);
            size_t currentIdx = (currentIdx0 >= numInputs) ? 0 : currentIdx0;
            prevIdx           = currentIdx;

            std::unique_ptr<void *[]> cnInputPtrs(new void *[numInputs]);
            for (size_t n = 0; n < numBlocks; n++) {
               /* Switch scrIdx in run time */
               auto it = std::find(changeTime.begin(), changeTime.end(), n);
               if (it != changeTime.end()) {
                  std::size_t idx = static_cast<std::size_t>(it - changeTime.begin());
                  currentIdx      = chnageIdx[idx];
               }
               for (size_t i = 0; i < numInputs; i++) {
                  cnInputPtrs[i] = (uint8_t *) muxInput[i].pBuf + n * inBlockBytes;
               }

               AUDIOLIB_multiplexerSmooth_cn(cnInputPtrs.get(), pHistoryCn.get(), pGainFadeOut.get(),
                                             pGainFadeIn.get(), ((uint8_t *) pOutCn + n * outBlockBytes), widthIn,
                                             heightIn, numInputs, strideInElements, strideOutElements, &prevIdx,
                                             &currentIdx, maxSmoothedSamples, isInterleave, currPrm.dataType);
               prevIdx = currentIdx;
            }

            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               if (currPrm.dataType == AUDIOLIB_FLOAT32 || currPrm.dataType == AUDIOLIB_FLOAT64) {
                  status_nat_vs_opt &=
                      TI_compare_mem_2D_float((void *) ((uint8_t *) pOut.get() + n * outBlockBytes),
                                              (void *) ((uint8_t *) pOutCn + n * outBlockBytes), 0,
                                              (double) powf(2, -10), widthIn, heightIn, strideOut, dataSize);
               }
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  if (currPrm.dataType == AUDIOLIB_FLOAT32 || currPrm.dataType == AUDIOLIB_FLOAT64) {
                     status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                         (void *) ((uint8_t *) pOut.get() + n * outBlockBytes),
                         (void *) ((uint8_t *) currPrm.staticOut + n * widthIn * heightIn * dataSize), 0,
                         (double) powf(2, -10), widthIn, heightIn, strideOut, widthIn * dataSize, dataSize);
                  }
               }
            }
            else {
               /* Set to pass since it wasn't supposed to run. */
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
            }

            for (uint32_t k = 0; k < NUM_REPS; k++) {

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               currentIdx = (currentIdx0 >= numInputs) ? 0 : currentIdx0;

               k0->setParams(paramId, &currentIdx, sizeof(currentIdx), errorCtx);
               if (!errorCtx.isSuccess()) {
                  printf("\nError setting parameters: %s\n", errorCtx.getMessage());
                  errorCtx.reset();
               }
               k0->exec();
               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);
               runBlocks(TI_PROFILE_KERNEL_OPT_WARM);
            }

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut.get(); // treat output as bytes to be data type agnostic
            for (uint32_t k = 0; k < numBlocks * outBlockBytes; k++) {
               outSum += *pOutTemp;
               pOutTemp++;
            }

            // dummy store of outSum to insure that the compiler does not remove it.
            volatileSum = outSum;

            currentIdx = (currentIdx0 >= numInputs) ? 0 : currentIdx0;

            k0->setParams(paramId, &currentIdx, sizeof(currentIdx), errorCtx);
            if (!errorCtx.isSuccess()) {
               printf("\nError setting parameters: %s\n", errorCtx.getMessage());
               errorCtx.reset();
            }
            k0->exec();

            runBlocks(TI_PROFILE_KERNEL_OPT_WARMWRB);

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
                    "TISP_multiplexerSmooth, %d, %d, "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.inSamples, currPrm.inChannels, (unsigned long) estCycles,
                    pProfile[3 * tpi + 1], ((float) cycles[TI_PROFILE_KERNEL_OPT_WARM]) / ((float) archCycles),
                    !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.inSamples * currPrm.inChannels, 0, 0, currentTestFail, desc);
         }
         else {
            sprintf(desc, "Data size=%d, widthIn size=%d, heightInIn size=%d", AUDIOLIB_sizeof(currPrm.dataType),
                    currPrm.inSamples, currPrm.inChannels);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      } // end repetitions
   }    // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_multiplexerSmooth_d(&pProfile[0], 0);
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
