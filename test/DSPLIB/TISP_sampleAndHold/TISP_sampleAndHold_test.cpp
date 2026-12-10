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
#include "TISP_sampleAndHold_cn.h"
#include "TISP_sampleAndHold_idat.h"
#include "common/DSPLIB_bufParams.h"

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

template <typename T, typename T1>
std::unique_ptr<TISP::VirtualOp> TISP_sampleAndHold_createNode(void            *pIn,
                                                               void            *pTrig,
                                                               void            *pOut,
                                                               size_t           widthIn,
                                                               size_t           heightIn,
                                                               size_t           trigWidth,
                                                               size_t           trigHeight,
                                                               size_t           strideIn,
                                                               size_t           strideTrig,
                                                               size_t           strideOut,
                                                               uint8_t          isInterleave,
                                                               void            *pScratch,
                                                               size_t           scratchBytes,
                                                               TISP::ErrorCtxt &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc[2] = {
       {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, isInterleave},
       {pTrig, TISP::ElementDType<T1>::value, trigWidth, trigHeight, strideTrig, isInterleave}};
   const TISP::TISP_BufDesc2D outDesc = {pOut,        TISP::ElementDType<T>::value, widthIn, heightIn, strideOut,
                                         isInterleave};

   const TISP::TISP_BufDescList inputs  = {inDesc, 2U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   return std::make_unique<TISP::DSPLIB::SampleAndHold<T, T1>>(&inputs, &outputs, pScratch, scratchBytes,
                                                               "SampleAndHold", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_sampleAndHold_createKernelObject(void            *pIn,
                                                                       void            *pTrig,
                                                                       void            *pOut,
                                                                       size_t           widthIn,
                                                                       size_t           heightIn,
                                                                       size_t           trigWidth,
                                                                       size_t           trigHeight,
                                                                       size_t           strideIn,
                                                                       size_t           strideTrig,
                                                                       size_t           strideOut,
                                                                       uint8_t          isInterleave,
                                                                       void            *pScratch,
                                                                       size_t           scratchBytes,
                                                                       uint32_t         dataType,
                                                                       uint32_t         trigDataType,
                                                                       TISP::ErrorCtxt &errorCtx)
{
   if ((dataType == DSPLIB_INT8) && (trigDataType == DSPLIB_INT8)) {
      return TISP_sampleAndHold_createNode<int8_t, int8_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                           strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                           scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT8) && (trigDataType == DSPLIB_UINT8)) {
      return TISP_sampleAndHold_createNode<int8_t, uint8_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                            strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                            scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT8) && (trigDataType == DSPLIB_INT8)) {
      return TISP_sampleAndHold_createNode<uint8_t, int8_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                            strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                            scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT8) && (trigDataType == DSPLIB_UINT8)) {
      return TISP_sampleAndHold_createNode<uint8_t, uint8_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                             strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                             scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT16) && (trigDataType == DSPLIB_INT16)) {
      return TISP_sampleAndHold_createNode<int16_t, int16_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                             strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                             scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT16) && (trigDataType == DSPLIB_UINT16)) {
      return TISP_sampleAndHold_createNode<int16_t, uint16_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                              trigHeight, strideIn, strideTrig, strideOut, isInterleave,
                                                              pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT16) && (trigDataType == DSPLIB_INT16)) {
      return TISP_sampleAndHold_createNode<uint16_t, int16_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                              trigHeight, strideIn, strideTrig, strideOut, isInterleave,
                                                              pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT16) && (trigDataType == DSPLIB_UINT16)) {
      return TISP_sampleAndHold_createNode<uint16_t, uint16_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                               trigHeight, strideIn, strideTrig, strideOut,
                                                               isInterleave, pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT32) && (trigDataType == DSPLIB_INT32)) {
      return TISP_sampleAndHold_createNode<int32_t, int32_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                             strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                             scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT32) && (trigDataType == DSPLIB_UINT32)) {
      return TISP_sampleAndHold_createNode<int32_t, uint32_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                              trigHeight, strideIn, strideTrig, strideOut, isInterleave,
                                                              pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT32) && (trigDataType == DSPLIB_INT32)) {
      return TISP_sampleAndHold_createNode<uint32_t, int32_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                              trigHeight, strideIn, strideTrig, strideOut, isInterleave,
                                                              pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT32) && (trigDataType == DSPLIB_UINT32)) {
      return TISP_sampleAndHold_createNode<uint32_t, uint32_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                               trigHeight, strideIn, strideTrig, strideOut,
                                                               isInterleave, pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT64) && (trigDataType == DSPLIB_INT64)) {
      return TISP_sampleAndHold_createNode<int64_t, int64_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                             strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                             scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_INT64) && (trigDataType == DSPLIB_UINT64)) {
      return TISP_sampleAndHold_createNode<int64_t, uint64_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                              trigHeight, strideIn, strideTrig, strideOut, isInterleave,
                                                              pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT64) && (trigDataType == DSPLIB_INT64)) {
      return TISP_sampleAndHold_createNode<uint64_t, int64_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                              trigHeight, strideIn, strideTrig, strideOut, isInterleave,
                                                              pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_UINT64) && (trigDataType == DSPLIB_UINT64)) {
      return TISP_sampleAndHold_createNode<uint64_t, uint64_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth,
                                                               trigHeight, strideIn, strideTrig, strideOut,
                                                               isInterleave, pScratch, scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_FLOAT32) && (trigDataType == DSPLIB_INT32)) {
      return TISP_sampleAndHold_createNode<float, int32_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                           strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                           scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_FLOAT32) && (trigDataType == DSPLIB_UINT32)) {
      return TISP_sampleAndHold_createNode<float, uint32_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                            strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                            scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_FLOAT64) && (trigDataType == DSPLIB_INT64)) {
      return TISP_sampleAndHold_createNode<double, int64_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                            strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                            scratchBytes, errorCtx);
   }
   else if ((dataType == DSPLIB_FLOAT64) && (trigDataType == DSPLIB_UINT64)) {
      return TISP_sampleAndHold_createNode<double, uint64_t>(pIn, pTrig, pOut, widthIn, heightIn, trigWidth, trigHeight,
                                                             strideIn, strideTrig, strideOut, isInterleave, pScratch,
                                                             scratchBytes, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_sampleAndHold_createKernelObject",
                                        "unsupported data type for SampleAndHold kernel");
      return nullptr;
   }
}

// calcScratchSize depends only on the data width, so one instantiation per width covers every data type
static size_t TISP_sampleAndHold_calcScratchSize(size_t dataSize, const TISP_sampleAndHold_testParams_t &prm)
{
   uint8_t isInterleave = static_cast<uint8_t>(prm.isInterleave);
   size_t  scratchBytes = 0U;
   if (dataSize == 1U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int8_t, int8_t>::calcScratchSize(
          isInterleave, prm.heightIn, prm.widthIn, prm.trigChannels, prm.trigSamples);
   }
   else if (dataSize == 2U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int16_t, int16_t>::calcScratchSize(
          isInterleave, prm.heightIn, prm.widthIn, prm.trigChannels, prm.trigSamples);
   }
   else if (dataSize == 4U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int32_t, int32_t>::calcScratchSize(
          isInterleave, prm.heightIn, prm.widthIn, prm.trigChannels, prm.trigSamples);
   }
   else if (dataSize == 8U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int64_t, int64_t>::calcScratchSize(
          isInterleave, prm.heightIn, prm.widthIn, prm.trigChannels, prm.trigSamples);
   }
   else {
      /* Nothing to do here */
   }
   return scratchBytes;
}

int TISP_sampleAndHold_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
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

   TISP_sampleAndHold_testParams_t *prm;
   TISP_sampleAndHold_testParams_t  currPrm;
   TISP_sampleAndHold_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_sampleAndHold");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_sampleAndHold.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "WidthIn, HeightIn, Arch cycles, EVM "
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
         size_t trigDataSize = dataSize; // the trigger is an integer of the data width
         size_t strideIn     = currPrm.strideInElements;
         size_t strideTrig   = currPrm.strideTrigElements;
         size_t strideOut    = currPrm.strideOutElements;
         size_t isInterleave = currPrm.isInterleave;
         size_t numBlocks    = currPrm.numBlocks;
         size_t numChannels  = currPrm.heightIn;
         size_t numSamples   = currPrm.widthIn;
         size_t widthIn      = currPrm.widthIn;
         size_t heightIn     = currPrm.heightIn;
         size_t trigWidth    = currPrm.trigSamples;
         size_t trigHeight   = currPrm.trigChannels;
         if (isInterleave == 1) {
            widthIn    = currPrm.heightIn;
            heightIn   = currPrm.widthIn;
            trigWidth  = currPrm.trigChannels;
            trigHeight = currPrm.trigSamples;
         }
         size_t inputSize          = numBlocks * heightIn * strideIn;
         size_t trigSize           = numBlocks * trigHeight * strideTrig;
         size_t outputSize         = numBlocks * heightIn * strideOut;
         size_t strideInElements   = strideIn / dataSize;
         size_t strideTrigElements = strideTrig / trigDataSize;
         size_t strideOutElements  = strideOut / dataSize;

         auto pIn     = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pTrig   = myL2Heap.allocate64ByteAligned<uint8_t>(trigSize);
         auto pOut    = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
         auto pHeldCn = myL2Heap.allocate64ByteAligned<uint8_t>(numChannels * dataSize);

         size_t scratchBytes = TISP_sampleAndHold_calcScratchSize(dataSize, currPrm);

         TISP::ArenaPtr<uint8_t> pScratch;
         if (scratchBytes > 0U) {
            pScratch = myL2Heap.allocate64ByteAligned<uint8_t>(scratchBytes);
         }

         void *pOutCn = (void *) ddrBuffer;
         memset(pOutCn, 0, outputSize);

         /* Only run the test if the buffer allocations fit in the heap */
         if (pIn.get() && pTrig.get() && pOut.get() && pHeldCn.get() && ((scratchBytes == 0U) || pScratch.get()) &&
             pOutCn) {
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
               TI_fillBuffer(prm[tpi].testPattern, 0, pTrig.get() + n * trigHeight * strideTrig,
                             prm[tpi].staticIn1 + n * trigHeight * trigWidth * trigDataSize, trigWidth, trigHeight,
                             strideTrig, trigDataSize, testPatternString);
            }
            memset(pHeldCn.get(), 0, numChannels * dataSize);

            TISP::ErrorCtxt errorCtx;

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            auto k0 = TISP_sampleAndHold_createKernelObject(
                pIn.get(), pTrig.get(), pOut.get(), widthIn, heightIn, trigWidth, trigHeight, strideIn, strideTrig,
                strideOut, static_cast<uint8_t>(isInterleave), pScratch.get(), scratchBytes, currPrm.dataType,
                currPrm.trigDataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               fclose(fpOutputCSV);
               return -1;
            }

            TI_profile_stop();

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // Each block runs once, in order, so the held values carry from one block to the next
            kAddrMode    = TISP::kAddrModeInOut;
            kAddr.src[0] = (uint8_t *) pIn.get();
            kAddr.src[1] = (uint8_t *) pTrig.get();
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
               kAddr.src[1] = (uint8_t *) pTrig.get() + n * trigHeight * strideTrig;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * heightIn * strideOut;

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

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
               kAddr.src[1] = (uint8_t *) pTrig.get() + (numBlocks - 1) * trigHeight * strideTrig;
               kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * heightIn * strideOut;
               k0->setAddr(kAddr, kAddrMode);

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            for (size_t n = 0; n < numBlocks; n++) {
               DSPLIB_sampleAndHold_cn(pIn.get() + n * heightIn * strideIn, pTrig.get() + n * trigHeight * strideTrig,
                                       pOutCn + n * heightIn * strideOut, pHeldCn.get(), currPrm.dataType, numChannels,
                                       numSamples, currPrm.trigChannels, currPrm.trigSamples, strideInElements,
                                       strideTrigElements, strideOutElements, currPrm.isInterleave);
            }

            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D((void *) pOut.get() + n * heightIn * strideOut,
                                                      (void *) pOutCn + n * heightIn * strideOut, 0, 0, widthIn,
                                                      heightIn, strideOut, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  status_ref_vs_opt &=
                      TI_compare_mem_2DDualStride((void *) pOut.get() + n * heightIn * strideOut,
                                                  (void *) currPrm.staticOut + n * widthIn * heightIn * dataSize, 0, 0,
                                                  widthIn, heightIn, strideOut, widthIn * dataSize, dataSize);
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

            sprintf(desc, "%s generated input | Data size=%d ", testPatternString, DSPLIB_sizeof(currPrm.dataType));

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_sampleAndHold, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.widthIn, currPrm.heightIn, archCycles, pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.widthIn * currPrm.heightIn, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, widthIn size=%d, heightIn size=%d", DSPLIB_sizeof(currPrm.dataType),
                    currPrm.widthIn, currPrm.heightIn);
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

int test_main(uint32_t *pProfile) { return TISP_sampleAndHold_d(&pProfile[0], 0); }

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
   return fail;
}

#ifdef __cplusplus
}
#endif
