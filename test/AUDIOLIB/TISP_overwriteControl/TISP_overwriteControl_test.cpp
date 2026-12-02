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
#include "TISP_overwriteControl_idat.h"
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



static std::unique_ptr<TISP::VirtualOp>
TISP_overwriteControl_createKernelObject(const TISP::TISP_BufDescList                          *pInputs,
                                         const TISP::TISP_BufDescList                          *pOutputs,
                                         uint32_t                                                dataType,
                                         int32_t                                                *pOverwrite,
                                         float                                                  *pValue,
                                         TISP::ErrorCtxt                                        &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      TISP::AUDIOLIB::OverwriteControlTunableParams<float> params;
      params.pOverwrite = pOverwrite;
      params.pValue     = pValue;
      return std::make_unique<TISP::AUDIOLIB::OverwriteControl<float>>(pInputs, pOutputs, &params, "overwriteControl",
                                                                       0U, errorCtx);
   }
   else if (dataType == AUDIOLIB_INT32) {
      TISP::AUDIOLIB::OverwriteControlTunableParams<int32_t> params;
      params.pOverwrite = pOverwrite;
      params.pValue     = pValue;
      return std::make_unique<TISP::AUDIOLIB::OverwriteControl<int32_t>>(pInputs, pOutputs, &params,
                                                                         "overwriteControl", 0U, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_overwriteControl_createKernelObject",
                                        "unsupported data type for overwriteControl kernel");
      return nullptr;
   }
}

int TISP_overwriteControl_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   uint32_t k = 0;
   uint32_t testNum;

   TISP_overwriteControl_testParams_t *prm;
   TISP_overwriteControl_testParams_t  currPrm;
   TISP_overwriteControl_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_overwriteControl");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_overwriteControl.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "IsInterleave, NumChannels, NumSamples, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   for (tpi = 0; tpi < test_cases; tpi++) {
      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {

         currentTestFail = 0;

         const bool   isInterleave = (currPrm.isInterleave == 1U);
         const size_t numChannels  = currPrm.numChannels;
         const size_t numSamples   = currPrm.numSamples;
         const size_t width        = isInterleave ? numChannels : numSamples;
         const size_t height       = isInterleave ? numSamples : numChannels;
         const size_t pitchIn      = static_cast<size_t>(currPrm.strideInBytes);
         const size_t pitchOut     = static_cast<size_t>(currPrm.strideOutBytes);
         const size_t inSize       = height * pitchIn;
         const size_t outSize      = height * pitchOut;
         const size_t numBlocks    = currPrm.numBlocks;

         auto inBuf  = myL2Heap.allocate64ByteAligned<uint8_t>(inSize);
         auto outBuf = myL2Heap.allocate64ByteAligned<uint8_t>(outSize);
         auto inAlt  = myL2Heap.allocate64ByteAligned<uint8_t>(inSize);
         auto outAlt = myL2Heap.allocate64ByteAligned<uint8_t>(outSize);

         /* Only run the test if the buffer allocations fit in the heap */
         if (inBuf.get() && outBuf.get() && inAlt.get() && outAlt.get()) {
            const int32_t *pFlags  = static_cast<const int32_t *>(currPrm.staticFlags);
            const float   *pValues = static_cast<const float *>(currPrm.staticValues);
            // caller-owned parameter arrays, they must outlive the node
            std::vector<int32_t> flags(pFlags, pFlags + numChannels);
            std::vector<float>   values(pValues, pValues + numChannels);
            std::vector<int32_t> flagsNew(pFlags + numChannels, pFlags + 2U * numChannels), flagsGot(numChannels);
            std::vector<float>   valuesNew(pValues + numChannels, pValues + 2U * numChannels), valuesGot(numChannels);
            const size_t         blockBytesIn  = height * pitchIn;
            const size_t         blockBytesOut = height * pitchOut;
            const size_t         updateBlock   = currPrm.updateBlock;

            const TISP::Types tispType =
                (currPrm.dataType == AUDIOLIB_INT32) ? TISP::Types::kInt32 : TISP::Types::kFloat32;
            TISP::TISP_BufDesc2D inDesc{inBuf.get(), tispType, width, height, pitchIn, currPrm.isInterleave};
            TISP::TISP_BufDesc2D outDesc{outBuf.get(), tispType, width, height, pitchOut, currPrm.isInterleave};
            const TISP::TISP_BufDescList inputList  = {&inDesc, 1U};
            const TISP::TISP_BufDescList outputList = {&outDesc, 1U};

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = TISP_overwriteControl_createKernelObject(&inputList, &outputList, currPrm.dataType,
                                                                          flags.data(), values.data(), errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

            if (k0->getNumInputs() != 1U || k0->getNumOutputs() != 1U || k0->getInputAddr(0) != inBuf.get() ||
                k0->getOutputAddr(0) != outBuf.get() || k0->getInputAddr(1) != nullptr ||
                k0->getOutputAddr(1) != nullptr) {
               currentTestFail = 1;
            }

            const uint8_t *pStaticIn  = static_cast<const uint8_t *>(currPrm.staticIn0);
            const uint8_t *pStaticOut = static_cast<const uint8_t *>(currPrm.staticOut);
            const size_t   rowBytes   = width * sizeof(uint32_t);

            TISP::SetAddr_t kAddr;
            const size_t    nBytesFlag = numChannels * sizeof(int32_t);
            const size_t    nBytesVal  = numChannels * sizeof(float);

            for (size_t n = 0; n < numBlocks; n++) {
               // alternate between two buffer sets, to check setAddr
               uint8_t *pI = ((n & 1U) != 0U) ? inAlt.get() : inBuf.get();
               uint8_t *pO = ((n & 1U) != 0U) ? outAlt.get() : outBuf.get();
               // the static data is packed (rows of width elements), the buffers have their own pitch
               for (size_t r = 0; r < height; r++) {
                  memcpy(pI + r * pitchIn, pStaticIn + (n * height + r) * rowBytes, rowBytes);
               }
               memset(pO, 0x5A, blockBytesOut);

               if ((updateBlock > 0U) && (n == updateBlock)) {
                  TISP::ErrorCtxt upd;
                  bool            ok;
                  if (currPrm.updateMode == 1U) {
                     if (currPrm.dataType == AUDIOLIB_INT32) {
                        TISP::AUDIOLIB::OverwriteControlTunableParams<int32_t> all;
                        all.pOverwrite = flagsNew.data();
                        all.pValue     = valuesNew.data();
                        ok = k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kAll), &all,
                                           sizeof(all), upd);
                     }
                     else {
                        TISP::AUDIOLIB::OverwriteControlTunableParams<float> all;
                        all.pOverwrite = flagsNew.data();
                        all.pValue     = valuesNew.data();
                        ok = k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kAll), &all,
                                           sizeof(all), upd);
                     }
                  }
                  else {
                     ok = k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kOverwrite),
                                        flagsNew.data(), nBytesFlag, upd);
                     ok = ok && k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kValue),
                                              valuesNew.data(), nBytesVal, upd);
                  }
                  if (!ok || !upd.isSuccess()) {
                     currentTestFail = 1;
                  }
               }

               kAddr.src[0] = pI;
               kAddr.dst[0] = pO;
               k0->setAddr(kAddr, TISP::kAddrModeInOut);

               TI_profile_start(TI_PROFILE_KERNEL_OPT);
               k0->exec();
               TI_profile_stop();

               if (k0->getInputAddr(0) != pI || k0->getOutputAddr(0) != pO) {
                  currentTestFail = 1;
               }
               // compare the active elements only, the row padding is not part of the result
               for (size_t r = 0; r < height; r++) {
                  if (memcmp(pO + r * pitchOut, pStaticOut + (n * height + r) * rowBytes, rowBytes) != 0) {
                     currentTestFail = 1;
                  }
               }
            }

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (k = 0; k < NUM_REPS; k++) {
               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
               k0->exec();
               TI_profile_stop();
            }

            // run warm instruction cache test
            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
            k0->exec();
            TI_profile_stop();

            // getParams returns what is set now: the initial parameters, or the update if the test has one
            {
               TISP::ErrorCtxt upd;
               const int32_t  *pWantF = (updateBlock > 0U) ? flagsNew.data() : flags.data();
               const float    *pWantV = (updateBlock > 0U) ? valuesNew.data() : values.data();
               size_t          sz     = nBytesFlag;
               bool ok = k0->getParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kOverwrite),
                                       flagsGot.data(), &sz, upd);
               sz      = nBytesVal;
               ok      = ok && k0->getParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kValue),
                                             valuesGot.data(), &sz, upd);
               if (!ok || memcmp(flagsGot.data(), pWantF, nBytesFlag) != 0 ||
                   memcmp(valuesGot.data(), pWantV, nBytesVal) != 0) {
                  currentTestFail = 1;
               }

               // invalid calls are rejected
               TISP::ErrorCtxt bad;
               if (k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kOverwrite),
                                 flagsNew.data(), nBytesFlag - 1U, bad) ||
                   bad.isSuccess()) {
                  currentTestFail = 1;
               }
               bad.reset();
               if (k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::OverwriteControlParamId::kValue), nullptr,
                                 nBytesVal, bad) ||
                   bad.isSuccess()) {
                  currentTestFail = 1;
               }
               bad.reset();
               if (k0->setParams(99U, flagsNew.data(), nBytesFlag, bad) || bad.isSuccess()) {
                  currentTestFail = 1;
               }
            }

            // Constructor rejects a null array and an output of another size
            {
               TISP::ErrorCtxt bad;
               auto            k1 = TISP_overwriteControl_createKernelObject(&inputList, &outputList,
                                                                             currPrm.dataType, nullptr, values.data(), bad);
               if (bad.isSuccess()) {
                  currentTestFail = 1;
               }
               TISP::ErrorCtxt      bad2;
               TISP::TISP_BufDesc2D smallOut = outDesc;
               smallOut.width                = width - 1U;
               const TISP::TISP_BufDescList smallList = {&smallOut, 1U};
               auto k2 = TISP_overwriteControl_createKernelObject(&inputList, &smallList, currPrm.dataType,
                                                                  flags.data(), values.data(), bad2);
               if (bad2.isSuccess()) {
                  currentTestFail = 1;
               }
            }

            fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc, "%s | channels=%d, samples=%d, dtype=%d, updateBlock=%d, updateMode=%d ",
                    isInterleave ? "interleaved" : "non-interleaved", (int) numChannels, (int) numSamples,
                    (int) currPrm.dataType, (int) currPrm.updateBlock, (int) currPrm.updateMode);

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_overwriteControl, %d, %d,  "
                    "%d, %d, %d, %d, %d, %.2f, %d\n",
                    testNum, 0, (int) isInterleave, (int) numChannels, (int) numSamples, 0, pProfile[3 * tpi + 1],
                    0.0, !currentTestFail);

            TI_profile_add_test(testNum++, numChannels * numSamples, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "channels=%d, samples=%d", (int) numChannels, (int) numSamples);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?
      }    // end repetitions
   }        // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_overwriteControl_d(&pProfile[0], 0);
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
