// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include DSPLIB
#include <dsplib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

#include "TISP_node_factory.hpp"

// include test data for this kernel
#include "TISP_blockSizeConverter_cn.h"
#include "TISP_blockSizeConverter_idat.h"
#include "common/DSPLIB_bufParams.h"

#include <algorithm>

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

/* Describes the state buffer as packed rows; a copy needs no state, but a descriptor has at least one element */
static TISP::TISP_BufDesc2D TISP_blockSizeConverter_getStateDesc(const TISP_blockSizeConverter_testParams_t &prm,
                                                                 uint32_t                                   *pAlign)
{
   DSPLIB_bufParams2D_t bufParamsState = {};
   DSPLIB_blockSizeConverter_getStateBufferDesc(prm.dataType, prm.isInterleave, prm.inChannels, prm.inSamples,
                                                prm.outSamples, &bufParamsState, pAlign);

   const size_t         dataSize  = DSPLIB_sizeof(prm.dataType);
   TISP::TISP_BufDesc2D stateDesc = {};
   stateDesc.width                = std::max<size_t>(bufParamsState.stride_y / dataSize, 1U);
   stateDesc.height               = std::max<size_t>(bufParamsState.dim_y, 1U);
   stateDesc.pitchBytes           = stateDesc.width * dataSize;
   stateDesc.isInterleave         = static_cast<uint8_t>(prm.isInterleave);
   *pAlign                        = std::max<uint32_t>(*pAlign, 64U);
   return stateDesc;
}

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_blockSizeConverter_createNode(void                                       *pIn,
                                                                    void                                       *pOut,
                                                                    void                                       *pState,
                                                                    const TISP_blockSizeConverter_testParams_t &prm,
                                                                    TISP::ErrorCtxt &errorCtx)
{
   const uint8_t isInterleave = static_cast<uint8_t>(prm.isInterleave);
   const size_t  strideIn     = prm.strideInElements;
   const size_t  strideOut    = prm.strideOutElements;
   const size_t  widthIn      = (isInterleave == 1U) ? prm.inChannels : prm.inSamples;
   const size_t  heightIn     = (isInterleave == 1U) ? prm.inSamples : prm.inChannels;
   const size_t  widthOut     = (isInterleave == 1U) ? prm.inChannels : prm.outSamples;
   const size_t  heightOut    = (isInterleave == 1U) ? prm.outSamples : prm.inChannels;

   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, isInterleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut,        TISP::ElementDType<T>::value, widthOut, heightOut, strideOut,
                                         isInterleave};

   uint32_t             stateAlign = 0U;
   TISP::TISP_BufDesc2D stateDesc  = TISP_blockSizeConverter_getStateDesc(prm, &stateAlign);
   stateDesc.pBuf                  = pState;
   stateDesc.dataType              = TISP::ElementDType<T>::value;

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDesc, 1U};

   TISP::DSPLIB::BlockSizeConverterConfig config;
   config.outBlockSize = prm.outBlockSize;

   return std::make_unique<TISP::DSPLIB::BlockSizeConverter<T>>(&inputs, &outputs, &states, &config,
                                                                "BlockSizeConverter", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp>
TISP_blockSizeConverter_createKernelObject(void                                       *pIn,
                                           void                                       *pOut,
                                           void                                       *pState,
                                           const TISP_blockSizeConverter_testParams_t &prm,
                                           uint32_t                                    dataType,
                                           TISP::ErrorCtxt                            &errorCtx)
{
   if (dataType == DSPLIB_INT8) {
      return TISP_blockSizeConverter_createNode<int8_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_UINT8) {
      return TISP_blockSizeConverter_createNode<uint8_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_INT16) {
      return TISP_blockSizeConverter_createNode<int16_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_UINT16) {
      return TISP_blockSizeConverter_createNode<uint16_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_INT32) {
      return TISP_blockSizeConverter_createNode<int32_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_UINT32) {
      return TISP_blockSizeConverter_createNode<uint32_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_INT64) {
      return TISP_blockSizeConverter_createNode<int64_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_UINT64) {
      return TISP_blockSizeConverter_createNode<uint64_t>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT32) {
      return TISP_blockSizeConverter_createNode<float>(pIn, pOut, pState, prm, errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT64) {
      return TISP_blockSizeConverter_createNode<double>(pIn, pOut, pState, prm, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_blockSizeConverter_createKernelObject",
                                        "unsupported data type for BlockSizeConverter kernel");
      return nullptr;
   }
}

int TISP_blockSizeConverter_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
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

   TISP_blockSizeConverter_testParams_t *prm;
   TISP_blockSizeConverter_testParams_t  currPrm;
   TISP_blockSizeConverter_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_blockSizeConverter");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_blockSizeConverter.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "InSamples, InChannels, Arch cycles, EVM "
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

         currentTestFail     = 0;
         size_t dataSize     = DSPLIB_sizeof(currPrm.dataType);
         size_t strideIn     = currPrm.strideInElements;
         size_t strideOut    = currPrm.strideOutElements;
         size_t isInterleave = currPrm.isInterleave;
         size_t numBlocks    = currPrm.numBlocks;
         size_t numChannels  = currPrm.inChannels;
         size_t inSamples    = currPrm.inSamples;
         size_t outSamples   = currPrm.outSamples;
         size_t widthIn      = inSamples;
         size_t heightIn     = numChannels;
         size_t widthOut     = outSamples;
         size_t heightOut    = numChannels;
         if (isInterleave == 1) {
            widthIn   = numChannels;
            heightIn  = inSamples;
            widthOut  = numChannels;
            heightOut = outSamples;
         }
         size_t inputSize         = numBlocks * heightIn * strideIn;
         size_t outputSize        = numBlocks * heightOut * strideOut;
         size_t strideInElements  = strideIn / dataSize;
         size_t strideOutElements = strideOut / dataSize;

         // A circular state buffer must be aligned to its own size
         uint32_t             stateAlign = 0U;
         TISP::TISP_BufDesc2D stateDesc  = TISP_blockSizeConverter_getStateDesc(currPrm, &stateAlign);
         size_t               stateSize  = stateDesc.height * stateDesc.pitchBytes;
         // At least one byte: a zero-size allocation fails and would skip the test
         size_t overlapSize = std::max<size_t>(numChannels * (outSamples - inSamples) * dataSize, 1U);

         auto pIn        = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pOut       = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
         auto pState     = myL2Heap.allocateCustomAligned<uint8_t>(stateSize, stateAlign);
         auto pOverlapCn = myL2Heap.allocate64ByteAligned<uint8_t>(overlapSize);

         void *pOutCn = (void *) ddrBuffer;
         memset(pOutCn, 0, outputSize);

         /* Only run the test if the buffer allocations fit in the heap */
         if (pIn.get() && pOut.get() && pState.get() && pOverlapCn.get() && pOutCn) {
            for (size_t n = 0; n < numBlocks; n++) {
               if (currPrm.dataType == DSPLIB_FLOAT32 || currPrm.dataType == DSPLIB_FLOAT64) {
                  // fill input buffers
                  TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * heightIn * strideIn,
                                      prm[tpi].staticIn0 + n * heightIn * widthIn * dataSize, widthIn, heightIn,
                                      strideIn, dataSize, testPatternString);
               }
               else {
                  // fill input buffers
                  TI_fillBuffer(prm[tpi].testPattern, 0, pIn.get() + n * heightIn * strideIn,
                                prm[tpi].staticIn0 + n * heightIn * widthIn * dataSize, widthIn, heightIn, strideIn,
                                dataSize, testPatternString);
               }
            }
            memset(pOut.get(), 0, outputSize);
            memset(pState.get(), 0xA5, stateSize); // the constructor must clear it
            memset(pOverlapCn.get(), 0, overlapSize);

            TISP::ErrorCtxt errorCtx;

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            auto k0 = TISP_blockSizeConverter_createKernelObject(pIn.get(), pOut.get(), pState.get(), currPrm,
                                                                 currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               fclose(fpOutputCSV);
               return -1;
            }

            TI_profile_stop();

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // Each block runs once, in order, so the overlap carries from one block to the next
            kAddrMode    = TISP::kAddrModeInOut;
            kAddr.src[0] = (uint8_t *) pIn.get();
            kAddr.dst[0] = (uint8_t *) pOut.get();

            k0->setAddr(kAddr, kAddrMode);

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (size_t n = 1; (n + 1) < numBlocks; n++) {

               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + n * heightIn * strideIn;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * heightOut * strideOut;

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

               if (currPrm.resetBlock == n) {
                  k0->cleanInternalBuffers();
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

            if (numBlocks != 1) {
               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + (numBlocks - 1) * heightIn * strideIn;
               kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * heightOut * strideOut;
               k0->setAddr(kAddr, kAddrMode);

               if (currPrm.resetBlock == (numBlocks - 1U)) {
                  k0->cleanInternalBuffers();
               }

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            for (size_t n = 0; n < numBlocks; n++) {
               if ((currPrm.resetBlock != 0U) && (currPrm.resetBlock == n)) {
                  memset(pOverlapCn.get(), 0, overlapSize);
               }
               DSPLIB_blockSizeConverter_cn(pIn.get() + n * heightIn * strideIn, pOutCn + n * heightOut * strideOut,
                                            pOverlapCn.get(), currPrm.dataType, numChannels, inSamples, outSamples,
                                            strideInElements, strideOutElements, currPrm.isInterleave);
            }

            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D((void *) pOut.get() + n * heightOut * strideOut,
                                                      (void *) pOutCn + n * heightOut * strideOut, 0, 0, widthOut,
                                                      heightOut, strideOut, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  status_ref_vs_opt &=
                      TI_compare_mem_2DDualStride((void *) pOut.get() + n * heightOut * strideOut,
                                                  (void *) currPrm.staticOut + n * widthOut * heightOut * dataSize, 0,
                                                  0, widthOut, heightOut, strideOut, widthOut * dataSize, dataSize);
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

            sprintf(desc, "%s generated input | Data size=%d | outBlockSize=%d", testPatternString,
                    DSPLIB_sizeof(currPrm.dataType), currPrm.outBlockSize);

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_blockSizeConverter, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.inSamples, currPrm.inChannels, archCycles,
                    pProfile[3 * tpi + 1], ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles),
                    !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.inSamples * currPrm.inChannels, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, inSamples size=%d, inChannels size=%d", DSPLIB_sizeof(currPrm.dataType),
                    currPrm.inSamples, currPrm.inChannels);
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

int test_main(uint32_t *pProfile) { return TISP_blockSizeConverter_d(&pProfile[0], 0); }

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[512 * 3];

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
   return fail;
}

#ifdef __cplusplus
}
#endif
