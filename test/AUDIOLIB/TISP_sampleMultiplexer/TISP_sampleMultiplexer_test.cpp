// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include "../common/TISP_test.h"
#include "../common/TISP_unit_test_l2_heap.hpp"
#include "../common/TI_profile.h"
#include "TISP_sampleMultiplexer.hpp"
#include "TISP_sampleMultiplexer_cn.h"
#include "TISP_sampleMultiplexer_idat.h"
#include <TISP_ErrorCtxt.hpp>
#include <audiolib.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <tisp.hpp>
#include <vector>

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024)
#elif SOC == AM62A || SOC == AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024)
#elif SOC == AM275
// 800 KB: the cases need under 100 KB, and a 1 MB heap fills the whole L2SRAM of the Loki memory map
#define L2SRAM_HEAP_SIZE (800 * 1024)
#else
#define L2SRAM_HEAP_SIZE (1024 * 1024)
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
#endif

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

// byte written into every output buffer, padding included, before each exec: the padding must keep it
constexpr int kOutputFillByte = 0xA5;

std::unique_ptr<TISP::VirtualOp> TISP_sampleMultiplexer_createKernelObject(const TISP::TISP_BufDescList *pInputs,
                                                                           const TISP::TISP_BufDescList *pOutputs,
                                                                           uint32_t         sampleDataType,
                                                                           TISP::ErrorCtxt &errorCtx)
{
   if (sampleDataType == AUDIOLIB_FLOAT32) {
      return std::make_unique<TISP::AUDIOLIB::SampleMultiplexer<float>>(pInputs, pOutputs, "SampleMultiplexer", 0,
                                                                         errorCtx);
   }
   else if (sampleDataType == AUDIOLIB_FLOAT64) {
      return std::make_unique<TISP::AUDIOLIB::SampleMultiplexer<double>>(pInputs, pOutputs, "SampleMultiplexer", 0,
                                                                          errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_sampleMultiplexer_createKernelObject",
                                        "unsupported data type for SampleMultiplexer kernel");
      return nullptr;
   }
}

/* Constructs nodes with one invalid argument each (null lists, descriptor array or buffer, too few or too many inputs,
 * a signal or control of the wrong type, a control of two rows or the wrong length, signals of different width or
 * pitch, interleaved buffers, an output of the wrong height or type, an output that is a signal or the control, two
 * outputs); every one must fail, and the unchanged arguments must succeed. Returns true on the expected behaviour. */
static bool TISP_sampleMultiplexer_checkConstructorErrors(UnitTestHeap &heap)
{
   const size_t numInputs   = 3U;
   const size_t numChannels = 2U;
   const size_t numSamples  = 16U;
   const size_t rowBytes    = numSamples * sizeof(float);
   const size_t frameBytes  = numChannels * rowBytes;
   auto         pSignals    = heap.allocate64ByteAligned<uint8_t>(numInputs * frameBytes);
   auto         pCtrl       = heap.allocate64ByteAligned<uint8_t>(rowBytes);
   auto         pOut        = heap.allocate64ByteAligned<uint8_t>(frameBytes);
   bool         pass        = (pSignals.get() != nullptr) && (pCtrl.get() != nullptr) && (pOut.get() != nullptr);
   const int    numCases    = 20;

   for (int i = 0; pass && (i < numCases); i++) {
      // one descriptor more than kMaxSrcAddr, so the too-many-inputs case points at valid memory
      TISP::TISP_BufDesc2D inDescs[TISP::kMaxSrcAddr + 1] = {};
      for (size_t j = 0U; j < numInputs; j++) {
         inDescs[j] = {pSignals.get() + (j * frameBytes), TISP::ElementDType<float>::value, numSamples, numChannels,
                       rowBytes, 0U};
      }
      inDescs[numInputs] = {pCtrl.get(), TISP::ElementDType<int32_t>::value, numSamples, 1U, rowBytes, 0U};
      TISP::TISP_BufDesc2D outDesc = {pOut.get(), TISP::ElementDType<float>::value, numSamples, numChannels, rowBytes,
                                      0U};
      TISP::TISP_BufDescList        inputs   = {inDescs, numInputs + 1U};
      TISP::TISP_BufDescList        outputs  = {&outDesc, 1U};
      const TISP::TISP_BufDescList *pInputs  = &inputs;
      const TISP::TISP_BufDescList *pOutputs = &outputs;

      switch (i) {
      case 1: pInputs = nullptr; break;
      case 2: inputs.numBufs = 1U; break; // the control only, no signal
      case 3: inputs.numBufs = static_cast<size_t>(TISP::kMaxSrcAddr) + 1U; break;
      case 4: inputs.pDesc = nullptr; break;
      case 5: inDescs[1].pBuf = nullptr; break;
      case 6: inDescs[1].dataType = TISP::ElementDType<int32_t>::value; break;
      case 7: inDescs[numInputs].dataType = TISP::ElementDType<float>::value; break;
      case 8: inDescs[numInputs].height = 2U; break;
      case 9: inDescs[numInputs].width = numSamples - 1U; break;
      case 10: inDescs[2].width = numSamples - 1U; break;
      case 11: inDescs[1].pitchBytes = rowBytes + sizeof(float); break;
      case 12: inDescs[0].isInterleave = 1U; break;
      case 13: outDesc.isInterleave = 1U; break;
      case 14: outDesc.height = numChannels + 1U; break;
      case 15: outDesc.dataType = TISP::ElementDType<int32_t>::value; break;
      case 16: outDesc.pBuf = inDescs[1].pBuf; break;
      case 17: outDesc.pBuf = pCtrl.get(); break;
      case 18: pOutputs = nullptr; break;
      case 19: outputs.numBufs = 2U; break;
      default: break;
      }

      TISP::ErrorCtxt                          errorCtx;
      TISP::AUDIOLIB::SampleMultiplexer<float> node(pInputs, pOutputs, "SampleMultiplexer", 0, errorCtx);
      pass = (i == 0) ? errorCtx.isSuccess() : !errorCtx.isSuccess();
      if (!pass) {
         printf("\nConstructor check %d: expected %s, got \"%s\"\n", i, (i == 0) ? "success" : "an error",
                errorCtx.getMessage());
      }
   }
   return pass;
}

int TISP_sampleMultiplexer_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_sampleMultiplexer_testParams_t *prm;
   TISP_sampleMultiplexer_testParams_t  currPrm;
   TISP_sampleMultiplexer_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_sampleMultiplexer");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_sampleMultiplexer.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "NumInputs, NumChannels, NumSamples, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   for (int tpi = 0; tpi < test_cases; tpi++) {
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

         const size_t dataSize    = AUDIOLIB_sizeof(currPrm.dataType);
         const size_t numInputs   = currPrm.numInputs;
         const size_t numChannels = currPrm.numChannels;
         const size_t numSamples  = currPrm.numSamples;
         const size_t numFrames   = currPrm.numFrames;
         const size_t strideIn    = currPrm.strideIn;
         const size_t strideOut   = currPrm.strideOut;
         const size_t rowBytes    = numSamples * dataSize;
         const size_t frameBytes  = numChannels * rowBytes;

         // Two buffer sets: the frames alternate between them, so setAddr must rebind every pointer
         std::vector<decltype(myL2Heap.allocate64ByteAligned<uint8_t>(0))> signalBuffers;
         std::vector<decltype(myL2Heap.allocate64ByteAligned<uint8_t>(0))> ctrlBuffers;
         std::vector<decltype(myL2Heap.allocate64ByteAligned<uint8_t>(0))> outBuffers;
         bool                                                              isAllocated = true;
         for (size_t set = 0U; set < 2U; set++) {
            for (size_t i = 0U; i < numInputs; i++) {
               signalBuffers.push_back(myL2Heap.allocate64ByteAligned<uint8_t>(numChannels * strideIn));
               isAllocated = isAllocated && (signalBuffers.back().get() != nullptr);
            }
            ctrlBuffers.push_back(myL2Heap.allocate64ByteAligned<uint8_t>(numSamples * sizeof(int32_t)));
            outBuffers.push_back(myL2Heap.allocate64ByteAligned<uint8_t>(numChannels * strideOut));
            isAllocated = isAllocated && (ctrlBuffers.back().get() != nullptr) && (outBuffers.back().get() != nullptr);
         }
         void *pOutCn = (void *) ddrBuffer;

         /* Only run the test if the buffer allocations fit in the heap */
         if (isAllocated) {

            // Input descriptors (signals, then the control) and the output descriptor, on buffer set 0
            const TISP::Types dataTypeTisp =
                (currPrm.dataType == AUDIOLIB_FLOAT64) ? TISP::Types::kFloat64 : TISP::Types::kFloat32;
            std::vector<TISP::TISP_BufDesc2D> nodeInputs(numInputs + 1U);
            for (size_t i = 0; i < numInputs; i++) {
               nodeInputs[i] = {signalBuffers[i].get(), dataTypeTisp, numSamples, numChannels, strideIn, 0U};
            }
            nodeInputs[numInputs] = {ctrlBuffers[0].get(), TISP::Types::kInt32, numSamples, 1U,
                                     numSamples * sizeof(int32_t), 0U};
            const TISP::TISP_BufDesc2D nodeOutput = {outBuffers[0].get(), dataTypeTisp, numSamples, numChannels,
                                                     strideOut, 0U};
            const TISP::TISP_BufDescList inputList  = {nodeInputs.data(), numInputs + 1U};
            const TISP::TISP_BufDescList outputList = {&nodeOutput, 1U};

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto k0 = TISP_sampleMultiplexer_createKernelObject(&inputList, &outputList, currPrm.dataType, errorCtx);

            TI_profile_stop();

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               currentTestFail = 1;
            }
            else {
               status_nat_vs_opt = TI_TEST_KERNEL_PASS;
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               void *signalPtrs[TISP::kMaxSrcAddr] = {nullptr};

               for (size_t frame = 0U; frame < numFrames; frame++) {
                  const size_t set = frame % 2U;

                  // Copy frame `frame` of the static data into buffer set `set`; fill the output, padding included
                  for (size_t i = 0U; i < numInputs; i++) {
                     uint8_t       *pSignal = signalBuffers[(set * numInputs) + i].get();
                     const uint8_t *pStatic = static_cast<const uint8_t *>(currPrm.staticIn[i]) + (frame * frameBytes);
                     memset(pSignal, 0, numChannels * strideIn);
                     for (size_t c = 0U; c < numChannels; c++) {
                        memcpy(pSignal + (c * strideIn), pStatic + (c * rowBytes), rowBytes);
                     }
                     signalPtrs[i] = pSignal;
                  }
                  memcpy(ctrlBuffers[set].get(), &currPrm.staticCtrl[frame * numSamples], numSamples * sizeof(int32_t));
                  memset(outBuffers[set].get(), kOutputFillByte, numChannels * strideOut);

                  TISP::SetAddr_t kAddr;
                  for (size_t i = 0U; i < numInputs; i++) {
                     kAddr.src[i] = signalPtrs[i];
                  }
                  kAddr.src[numInputs] = ctrlBuffers[set].get();
                  kAddr.dst[0]         = outBuffers[set].get();
                  k0->setAddr(kAddr, TISP::kAddrModeInOut);

                  // the node reports the pointers setAddr gave it
                  bool isAddrSet = (k0->getNumInputs() == (numInputs + 1U)) && (k0->getNumOutputs() == 1U) &&
                                   (k0->getInputAddr(numInputs) == ctrlBuffers[set].get()) &&
                                   (k0->getInputAddr(numInputs + 1U) == nullptr) &&
                                   (k0->getOutputAddr(0) == outBuffers[set].get()) &&
                                   (k0->getOutputAddr(1) == nullptr);
                  for (size_t i = 0U; i < numInputs; i++) {
                     isAddrSet = isAddrSet && (k0->getInputAddr(i) == signalPtrs[i]);
                  }
                  if (!isAddrSet) {
                     printf("\nTest %d frame %zu: buffer addresses differ from setAddr\n", testNum, frame);
                     currentTestFail = 1;
                  }

                  // cold cycles from frame 0, warm cycles from frame 1 (one exec each: the profiler adds up runs)
                  if (frame == 0U) {
                     TI_profile_start(TI_PROFILE_KERNEL_OPT);
                     k0->exec();
                     TI_profile_stop();
                  }
                  else if (frame == 1U) {
                     TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
                     k0->exec();
                     TI_profile_stop();
                  }
                  else {
                     k0->exec();
                  }

                  // Run reference C implementation; it writes the samples only, so the padding keeps the fill byte
                  memset(pOutCn, kOutputFillByte, numChannels * strideOut);
                  AUDIOLIB_sampleMultiplexer_cn(signalPtrs, reinterpret_cast<const int32_t *>(ctrlBuffers[set].get()),
                                                pOutCn, currPrm.dataType, static_cast<uint32_t>(numInputs),
                                                static_cast<uint32_t>(numChannels), static_cast<uint32_t>(numSamples),
                                                static_cast<uint32_t>(strideIn / dataSize),
                                                static_cast<uint32_t>(strideOut / dataSize));

                  // bit-exact, padding included, against the C reference; bit-exact against the static output
                  status_nat_vs_opt &= TI_compare_mem_2D(outBuffers[set].get(), pOutCn, 0, 0,
                                                         static_cast<uint32_t>(strideOut / dataSize),
                                                         static_cast<uint32_t>(numChannels),
                                                         static_cast<uint32_t>(strideOut), dataSize);
                  status_ref_vs_opt &= TI_compare_mem_2DDualStride(
                      outBuffers[set].get(), static_cast<uint8_t *>(currPrm.staticOut) + (frame * frameBytes), 0, 0,
                      static_cast<uint32_t>(numSamples), static_cast<uint32_t>(numChannels),
                      static_cast<uint32_t>(strideOut), static_cast<uint32_t>(rowBytes), dataSize);
               }

               // The node keeps no state: running the last frame again gives the same output
               const size_t lastSet = (numFrames - 1U) % 2U;
               memset(outBuffers[lastSet].get(), kOutputFillByte, numChannels * strideOut);
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
               k0->exec();
               TI_profile_stop();
               status_nat_vs_opt &= TI_compare_mem_2D(
                   outBuffers[lastSet].get(), pOutCn, 0, 0, static_cast<uint32_t>(strideOut / dataSize),
                   static_cast<uint32_t>(numChannels), static_cast<uint32_t>(strideOut), dataSize);
               comparisonDone = 1;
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

            sprintf(desc, "%s generated input | Data size=%d | N=%d ", testPatternString,
                    AUDIOLIB_sizeof(currPrm.dataType), currPrm.numInputs);

            // write to CSV, must happen prior to write to screen because
            fprintf(fpOutputCSV,
                    "TISP_sampleMultiplexer, %d, %d,  "
                    "%d, %d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.numInputs, currPrm.numChannels, currPrm.numSamples,
                    archCycles, pProfile[3 * tpi + 1], ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles),
                    !currentTestFail);

            TI_profile_add_test(testNum++, numSamples * numChannels, 0, 0, currentTestFail, desc);
         }
         else {
            sprintf(desc, "Data size=%d, numInputs=%d, numChannels=%d, numSamples=%d", AUDIOLIB_sizeof(currPrm.dataType),
                    currPrm.numInputs, currPrm.numChannels, currPrm.numSamples);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      } // end repetitions
   } // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   // the constructor's error paths, once per run
   const bool constructorPass = TISP_sampleMultiplexer_checkConstructorErrors(myL2Heap);
   fail                       = (constructorPass && (fail == 0)) ? 0 : 1;
   TISP::handleAllocator().reset();
   TISP::nodeAllocator().reset();
   printf("\nConstructor error checks: %s\n", constructorPass ? "PASS" : "FAIL");

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_sampleMultiplexer_d(&pProfile[0], 0);
}

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int32_t test_main_d()
{
   int32_t fail = 1;

   uint32_t profile[256 * 3] = {0};

   /* TISP_TEST_init(); */

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   if (fail == 0)
      printf("Test Pass!\n");
   else
      printf("Test Fail!\n");

   int32_t i;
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
