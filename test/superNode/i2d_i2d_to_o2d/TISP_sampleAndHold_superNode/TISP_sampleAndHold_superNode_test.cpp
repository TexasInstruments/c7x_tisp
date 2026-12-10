// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_sampleAndHold_superNode_idat.h"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <dsplib.h>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/DSPLIB_bufParams.h"
#include "drivers/sciclient/include/tisci/lpm/tisci_lpm.h"
#include <TISP_sampleAndHold.hpp>
#include <kernel/dpl/CacheP.h>

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2MB KB
#endif

#define TOTAL_DMA_CHANNELS (3)

#ifdef WIN32
#if defined(__C7504__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[32 * 1024 * 1024];
#elif defined(__C7524__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[1 * 1024 * 1024];
#else
int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
int8_t ddrBuffer[32 * 1024 * 1024];
#endif
#else
#if defined(__C7504__)
__attribute__((section(".l2sramaux"), aligned(64))) int8_t  l2auxBuffer[TISP_L2_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t    ddrBuffer[32 * 1024 * 1024];
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#elif defined(__C7524__)
__attribute__((section(".ddrData"), aligned(128))) int8_t    ddrBuffer[1 * 1024 * 1024];
__attribute__((section(".l2sramData"), aligned(128))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#else
__attribute__((section(".msmcData"), aligned(64))) int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t  ddrBuffer[32 * 1024 * 1024];
#endif
#endif // WIN32

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

void TISP_sampleAndHold_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   return;
}

template <typename T, typename T1>
std::unique_ptr<TISP::VirtualOp> TISP_sampleAndHold_createNode(void            *pInputBlock0,
                                                               void            *pInputBlock1,
                                                               void            *pOutputBlock,
                                                               size_t           blockWidth,
                                                               size_t           blockHeight,
                                                               size_t           trigBlockWidth,
                                                               size_t           trigBlockHeight,
                                                               uint32_t         isInterleave,
                                                               void            *pScratch,
                                                               size_t           scratchBytes,
                                                               TISP::ErrorCtxt &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc[2] = {{pInputBlock0, TISP::ElementDType<T>::value, blockWidth, blockHeight,
                                            blockWidth * sizeof(T), static_cast<uint8_t>(isInterleave)},
                                           {pInputBlock1, TISP::ElementDType<T1>::value, trigBlockWidth,
                                            trigBlockHeight, trigBlockWidth * sizeof(T1),
                                            static_cast<uint8_t>(isInterleave)}};
   const TISP::TISP_BufDesc2D outDesc   = {
         pOutputBlock, TISP::ElementDType<T>::value, blockWidth,
         blockHeight,  blockWidth * sizeof(T),       static_cast<uint8_t>(isInterleave)};

   const TISP::TISP_BufDescList inputs  = {inDesc, 2U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   return std::make_unique<TISP::DSPLIB::SampleAndHold<T, T1>>(&inputs, &outputs, pScratch, scratchBytes,
                                                               "SampleAndHold", 0, errorCtx);
}

template <typename T, typename T1>
TISP::SuperNode::superNodeVec *TISP_sampleAndHold_createSuperNodeT(void            *pIn0,
                                                                   void            *pIn1,
                                                                   void            *pOut,
                                                                   void            *pInputBlock0,
                                                                   void            *pInputBlock1,
                                                                   void            *pOutputBlock,
                                                                   int32_t          widthIn,
                                                                   int32_t          heightIn,
                                                                   int32_t          trigWidth,
                                                                   int32_t          trigHeight,
                                                                   int32_t          outPitch,
                                                                   int32_t          blockWidth,
                                                                   int32_t          blockHeight,
                                                                   int32_t          trigBlockWidth,
                                                                   int32_t          trigBlockHeight,
                                                                   uint32_t         isInterleave,
                                                                   void            *pScratch,
                                                                   size_t           scratchBytes,
                                                                   TISP::ErrorCtxt &errorCtx)
{
   auto k0 = TISP_sampleAndHold_createNode<T, T1>(pInputBlock0, pInputBlock1, pOutputBlock, blockWidth, blockHeight,
                                                  trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
                                                  errorCtx);

   if (!errorCtx.isSuccess()) {
      printf("\nError creating SampleAndHold node: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   auto myOpVec0 = std::make_unique<TISP::opVec>();

   myOpVec0->push_back(std::move(k0));

   // the DMA only moves bytes, and T1 has T's width, so the trigger rides the <T, T> supernode; its pitch uses T1
   auto s0 = std::make_unique<TISP::SuperNode::I2dI2dToO2d<T, T>>(
       std::move(myOpVec0), (T *) pIn0, (T *) pIn1, (T *) pOut, (T *) pInputBlock0, (T *) pInputBlock1,
       (T *) pOutputBlock, widthIn, heightIn, trigWidth, trigHeight, widthIn, heightIn, blockWidth, blockHeight,
       trigBlockWidth, trigBlockHeight, blockWidth, blockHeight, widthIn * sizeof(T), trigWidth * sizeof(T1), outPitch,
       TOTAL_DMA_CHANNELS);

   auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();

   mySuperNodeVec->push_back(std::move(s0));

   return mySuperNodeVec;
}

TISP::SuperNode::superNodeVec *TISP_sampleAndHold_createSuperNode(void            *pIn0,
                                                                  void            *pIn1,
                                                                  void            *pOut,
                                                                  void            *pInputBlock0,
                                                                  void            *pInputBlock1,
                                                                  void            *pOutputBlock,
                                                                  int32_t          widthIn,
                                                                  int32_t          heightIn,
                                                                  int32_t          trigWidth,
                                                                  int32_t          trigHeight,
                                                                  int32_t          outPitch,
                                                                  int32_t          blockWidth,
                                                                  int32_t          blockHeight,
                                                                  int32_t          trigBlockWidth,
                                                                  int32_t          trigBlockHeight,
                                                                  uint32_t         dataType,
                                                                  uint32_t         isInterleave,
                                                                  void            *pScratch,
                                                                  size_t           scratchBytes,
                                                                  TISP::ErrorCtxt &errorCtx)
{
   if (dataType == DSPLIB_INT8) {
      return TISP_sampleAndHold_createSuperNodeT<int8_t, int8_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_UINT8) {
      return TISP_sampleAndHold_createSuperNodeT<uint8_t, uint8_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_INT16) {
      return TISP_sampleAndHold_createSuperNodeT<int16_t, int16_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_UINT16) {
      return TISP_sampleAndHold_createSuperNodeT<uint16_t, uint16_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_INT32) {
      return TISP_sampleAndHold_createSuperNodeT<int32_t, int32_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_UINT32) {
      return TISP_sampleAndHold_createSuperNodeT<uint32_t, uint32_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_INT64) {
      return TISP_sampleAndHold_createSuperNodeT<int64_t, int64_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_UINT64) {
      return TISP_sampleAndHold_createSuperNodeT<uint64_t, uint64_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT32) {
      return TISP_sampleAndHold_createSuperNodeT<float, int32_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT64) {
      return TISP_sampleAndHold_createSuperNodeT<double, int64_t>(
          pIn0, pIn1, pOut, pInputBlock0, pInputBlock1, pOutputBlock, widthIn, heightIn, trigWidth, trigHeight,
          outPitch, blockWidth, blockHeight, trigBlockWidth, trigBlockHeight, isInterleave, pScratch, scratchBytes,
          errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_sampleAndHold_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

// calcScratchSize depends only on the data width, so one instantiation per width covers every data type
static size_t TISP_sampleAndHold_calcScratchSize(size_t dataSize, size_t numChannels, size_t numSamples)
{
   size_t scratchBytes = 0U;
   if (dataSize == 1U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int8_t, int8_t>::calcScratchSize(0U, numChannels, numSamples,
                                                                                  numChannels, numSamples);
   }
   else if (dataSize == 2U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int16_t, int16_t>::calcScratchSize(0U, numChannels, numSamples,
                                                                                    numChannels, numSamples);
   }
   else if (dataSize == 4U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int32_t, int32_t>::calcScratchSize(0U, numChannels, numSamples,
                                                                                    numChannels, numSamples);
   }
   else if (dataSize == 8U) {
      scratchBytes = TISP::DSPLIB::SampleAndHold<int64_t, int64_t>::calcScratchSize(0U, numChannels, numSamples,
                                                                                    numChannels, numSamples);
   }
   else {
      /* Nothing to do here */
   }
   return scratchBytes;
}

int TISP_sampleAndHold_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_sampleAndHold_superNode_testParams_t *prm;
   TISP_sampleAndHold_superNode_testParams_t  currPrm;
   TISP_sampleAndHold_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_sampleAndHold_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_sampleAndHold_superNode.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, "
                        "Data size, Arch cycles, Warm Cycles, Warm/Arch cycles, Performance (GB/s), Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

#ifdef HOST_EMULATION
#if defined(_MSC_VER)
   /* pIntMmeBase = (uint8_t *) _aligned_malloc(L2SRAM_SIZE, L2SRAM_SIZE); */
#else
   /* pIntMmeBase     = (uint8_t *) memalign(128, L2SRAM_SIZE); */
#endif
#elif __C7X_VEC_SIZE_BITS__ == 512
   int32_t                retVal = 0;
   Sciclient_ConfigPrms_t sciClientCfg;
   Sciclient_configPrmsInit(&sciClientCfg);
   retVal = Sciclient_init(&sciClientCfg);
   if (retVal != 0) {
      printf("Sciclient Init Failed \n");
   }

   TISP::test_sciclientDmscGetVersion(NULL, 0);
   TISP::appC7xClecInitDru();
#else
   App_dmautilsClecInitDru();
#endif

   for (tpi = 0; tpi < test_cases; tpi++) {
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;

      currentTestFail = 0;

      size_t widthIn      = currPrm.widthIn;
      size_t heightIn     = currPrm.heightIn;
      size_t blockWidth   = currPrm.blockWidth;
      size_t blockHeight  = currPrm.blockHeight;
      size_t outPitch     = currPrm.outPitch;
      size_t datasize     = DSPLIB_sizeof(currPrm.dataType);
      size_t isInterleave = currPrm.isInterleave;
      if (isInterleave == 1) {
         widthIn  = currPrm.heightIn;
         heightIn = currPrm.widthIn;
      }
      else {
         widthIn  = currPrm.widthIn;
         heightIn = currPrm.heightIn;
      }
      // The trigger has 1 or all channels, and one value per sample or one per block; a block holds every channel,
      // so a trigger dimension matching its frame is split like the input and any other is 1 per block
      size_t numBlocks       = (isInterleave == 1) ? (heightIn / blockHeight) : (widthIn / blockWidth);
      size_t trigSamples     = (currPrm.trigPerBlock == 1) ? numBlocks : ((isInterleave == 1) ? heightIn : widthIn);
      size_t trigWidth       = (isInterleave == 1) ? currPrm.trigChannels : trigSamples;
      size_t trigHeight      = (isInterleave == 1) ? trigSamples : currPrm.trigChannels;
      size_t trigBlockWidth  = (trigWidth == widthIn) ? blockWidth : 1;
      size_t trigBlockHeight = (trigHeight == heightIn) ? blockHeight : 1;
      size_t outputSize      = heightIn * outPitch;
      size_t trigBlockSize = trigBlockHeight * trigBlockWidth * datasize; // the trigger is an integer of the data width

      /* 2x buffer allocation for ping-pong buffers */
      auto pInputBlock0 = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockHeight * blockWidth * datasize);
      auto pInputBlock1 = myL2Heap.allocate64ByteAligned<uint8_t>(2 * trigBlockSize);
      auto pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockHeight * blockWidth * datasize);

      // the master JSON's scratch size over the node's block: the worst case, a per-sample per-channel planar trigger
      size_t blockChannels = (isInterleave == 1) ? blockWidth : blockHeight;
      size_t blockSamples  = (isInterleave == 1) ? blockHeight : blockWidth;
      size_t scratchBytes  = TISP_sampleAndHold_calcScratchSize(datasize, blockChannels, blockSamples);

      TISP::ArenaPtr<uint8_t> pScratch;
      if (scratchBytes > 0U) {
         pScratch = myL2Heap.allocate64ByteAligned<uint8_t>(scratchBytes);
      }

      void *pOut = (void *) ddrBuffer;
      memset(pOut, 0, outputSize);

      /* Only run the test if the buffer allocations fit in the heap */
      if (pInputBlock0.get() && pInputBlock1.get() && pOutputBlock.get() && ((scratchBytes == 0U) || pScratch.get()) &&
          pOut) {

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_sampleAndHold_createSuperNode(
             currPrm.staticIn0, currPrm.staticIn1, pOut, pInputBlock0.get(), pInputBlock1.get(), pOutputBlock.get(),
             widthIn, heightIn, trigWidth, trigHeight, outPitch, blockWidth, blockHeight, trigBlockWidth,
             trigBlockHeight, currPrm.dataType, isInterleave, pScratch.get(), scratchBytes, errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            currentTestFail = 1;
            fail            = 1;
            continue;
         }

         TI_profile_stop();

         TI_profile_start(TI_PROFILE_KERNEL_OPT);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (k = 0; k < NUM_REPS; k++) {

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the SuperNode
            TISP::execute::graph(mySuperNodeVec);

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

         // run warm instruction cache test
         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         if (currPrm.staticOut != nullptr) {
            status_ref_vs_opt = TI_compare_mem_2DDualStride((void *) pOut, (void *) currPrm.staticOut, 0, 0, widthIn,
                                                            heightIn, outPitch, widthIn * datasize, datasize);
         }
         else {
            /* Set to pass since it wasn't supposed to run. */
            status_ref_vs_opt = TI_TEST_KERNEL_PASS;
         }
         /* Set the 'fail' flag based on test vector comparison results */

         currentTestFail = ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;

         fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) (TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM) / NUM_REPS);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc, "%s generated input | Data size=%d ", testPatternString, DSPLIB_sizeof(currPrm.dataType));

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         uint64_t averageWarmCycles = pProfile[3 * tpi + 1];
         uint64_t dataSize          = heightIn * widthIn * DSPLIB_sizeof(currPrm.dataType);
         double   performanceGBPerSec =
             (double) 2 * dataSize /
             (double) averageWarmCycles; // 2*dataSize since we measure DDR/L2 bandwidth - I/P + O/P

         fprintf(fpOutputCSV,
                 "TISP_sampleAndHold_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, dataSize, archCycles, averageWarmCycles, ((double) averageWarmCycles / (double) archCycles),
                 performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.widthIn * currPrm.heightIn, 0, 0, currentTestFail, desc);
         TISP_sampleAndHold_deleteSuperNode(mySuperNodeVec);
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

   } // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_sampleAndHold_superNode_d(&pProfile[0], 0); }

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
