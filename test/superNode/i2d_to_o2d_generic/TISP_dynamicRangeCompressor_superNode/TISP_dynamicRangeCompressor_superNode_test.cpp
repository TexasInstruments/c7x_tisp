// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_dynamicRangeCompressor_superNode_idat.h"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <audiolib.h>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include "drivers/sciclient/include/tisci/lpm/tisci_lpm.h"
#include <TISP_dynamicRangeCompressor.hpp>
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

void TISP_dynamicRangeCompressor_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   return;
}

TISP::SuperNode::superNodeVec *
TISP_dynamicRangeCompressor_createSuperNode(void                                                     *pIn,
                                            void                                                     *pOut,
                                            void                                                     *pInputBlock0,
                                            void                                                     *pOutputBlock,
                                            void                                                     *pState,
                                            void                                                     *pScratch,
                                            size_t                                                    scratchBytes,
                                            const TISP_dynamicRangeCompressor_superNode_testParams_t &prm,
                                            TISP::ErrorCtxt                                          &errorCtx)
{
   if (prm.dataType == AUDIOLIB_FLOAT32) {
      // The compressed rows of the tile; the delay line one ring of calcDelayLinePitch bytes per channel, at the first
      // multiple of that pitch in pState. A tile is C channel rows of B samples, or B sample rows of C when interleaved
      const int32_t blockWidth   = static_cast<int32_t>(prm.blockWidth);
      const int32_t blockHeight  = static_cast<int32_t>(prm.blockHeight);
      const size_t  outHeight    = static_cast<size_t>(blockHeight);
      const size_t  blockPitch   = static_cast<size_t>(blockWidth) * AUDIOLIB_sizeof(prm.dataType);
      const uint8_t isInterleave = static_cast<uint8_t>(prm.isInterleave);
      const size_t  numChannels  = (isInterleave == 1U) ? prm.blockWidth : prm.blockHeight;
      const size_t  blockSamples = (isInterleave == 1U) ? prm.blockHeight : prm.blockWidth;
      const size_t  pitchState =
          TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcDelayLinePitch(prm.lookaheadSamples, blockSamples);
      uint8_t *pDelay = static_cast<uint8_t *>(pState) +
                        ((pitchState - (reinterpret_cast<uintptr_t>(pState) % pitchState)) % pitchState);
      const TISP::TISP_BufDesc2D inDesc  = {pInputBlock0,
                                            TISP::ElementDType<float>::value,
                                            static_cast<size_t>(blockWidth),
                                            static_cast<size_t>(blockHeight),
                                            blockPitch,
                                            isInterleave};
      const TISP::TISP_BufDesc2D outDesc = {
          pOutputBlock, TISP::ElementDType<float>::value, static_cast<size_t>(blockWidth), outHeight, blockPitch,
          isInterleave};
      const TISP::TISP_BufDesc2D stateDesc = {
          pDelay, TISP::ElementDType<float>::value, pitchState / sizeof(float), numChannels, pitchState, 0U};

      const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
      const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
      // the channel state (3 rows of calcChannelStateWidth(channels) for kRms, 2 otherwise) after the delay line
      const uint32_t rmsDetector   = static_cast<uint32_t>(TISP::AUDIOLIB::DynamicRangeCompressorLevelDetector::kRms);
      const size_t   numRows       = (prm.levelDetector == rmsDetector) ? 3U : 2U;
      uint8_t       *pChannelState = pDelay + (numChannels * pitchState);
      const size_t   stateWidth    = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcChannelStateWidth(numChannels);
      const TISP::TISP_BufDesc2D channelStateDesc = {pChannelState,
                                                     TISP::ElementDType<float>::value,
                                                     stateWidth,
                                                     numRows,
                                                     stateWidth * sizeof(float),
                                                     0U};
      const TISP::TISP_BufDesc2D   stateDescs[2] = {stateDesc, channelStateDesc};
      const TISP::TISP_BufDescList states        = {stateDescs, 2U};

      TISP::AUDIOLIB::DynamicRangeCompressorConfig config;
      config.samplingRate     = prm.samplingRate;
      config.levelDetector    = prm.levelDetector;
      config.rmsTime          = prm.rmsTime;
      config.lookaheadSamples = prm.lookaheadSamples;

      TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float> defaultParams;
      defaultParams.thresholdDb = prm.thresholdDb;
      defaultParams.ratio       = prm.ratio;
      defaultParams.kneeDb      = prm.kneeDb;
      defaultParams.attackTime  = prm.attackTime;
      defaultParams.releaseTime = prm.releaseTime;
      defaultParams.makeupDb    = prm.makeupDb;
      defaultParams.linkMode    = prm.linkMode;

      auto k0 = std::make_unique<TISP::AUDIOLIB::DynamicRangeCompressor<float>>(&inputs, &outputs, &states, pScratch,
                                                                                scratchBytes, &config, &defaultParams,
                                                                                "DynamicRangeCompressor", 0, errorCtx);

      if (!errorCtx.isSuccess()) {
         printf("\nError creating DynamicRangeCompressor<float> node: %s\n", errorCtx.getMessage());
         return nullptr;
      }

      auto myOpVec0 = std::make_unique<TISP::opVec>();

      myOpVec0->push_back(std::move(k0));
      auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();

      // Each tile covers every channel and one frame of samples; output tile n follows tile n - 1 (beside it when
      // planar, below it when interleaved)
      auto s0 = std::make_unique<TISP::SuperNode::I2dToO2dDiffDims<float, float>>(
          std::move(myOpVec0), (float *) pIn, (float *) pOut, (float *) pInputBlock0, (float *) pOutputBlock,
          prm.widthIn, prm.heightIn, prm.widthIn, prm.heightIn, blockWidth, blockHeight, blockWidth, blockHeight,
          prm.widthIn * sizeof(float), prm.outPitch, TOTAL_DMA_CHANNELS);
      mySuperNodeVec->push_back(std::move(s0));

      return mySuperNodeVec;
   }
   else {
      errorCtx.setInvalidParameterError("TISP_dynamicRangeCompressor_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_dynamicRangeCompressor_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_dynamicRangeCompressor_superNode_testParams_t *prm;
   TISP_dynamicRangeCompressor_superNode_testParams_t  currPrm;
   TISP_dynamicRangeCompressor_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_dynamicRangeCompressor_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_dynamicRangeCompressor_superNode.csv", "w");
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

      size_t widthIn     = currPrm.widthIn;
      size_t heightIn    = currPrm.heightIn;
      size_t blockWidth  = currPrm.blockWidth;
      size_t blockHeight = currPrm.blockHeight;
      size_t outPitch    = currPrm.outPitch;
      size_t datasize    = AUDIOLIB_sizeof(currPrm.dataType);
      // heightIn compressed rows, outPitch bytes apart; the delay line (one pitch of room to align it) with the channel
      // state, and the scratch of the node
      size_t outHeight   = heightIn;
      size_t outputSize  = outHeight * outPitch;
      uint32_t rmsDetector = static_cast<uint32_t>(TISP::AUDIOLIB::DynamicRangeCompressorLevelDetector::kRms);
      size_t   numRows     = (currPrm.levelDetector == rmsDetector) ? 3U : 2U;
      // a tile is numChannels x blockSamples: channel rows, or sample rows when interleaved
      size_t isInterleave = currPrm.isInterleave;
      size_t numChannels  = (isInterleave == 1U) ? blockWidth : blockHeight;
      size_t blockSamples = (isInterleave == 1U) ? blockHeight : blockWidth;
      size_t pitchState =
          TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcDelayLinePitch(currPrm.lookaheadSamples, blockSamples);
      size_t stateWidth  = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcChannelStateWidth(numChannels);
      size_t stateSize   = ((numChannels + 1U) * pitchState) + (numRows * stateWidth * datasize);
      size_t scratchSize = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(
          numChannels, blockSamples, static_cast<uint8_t>(isInterleave));

      /* 2x buffer allocation for ping-pong buffers */
      auto pInputBlock0 = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockHeight * blockWidth * datasize);
      auto pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * outHeight * blockWidth * datasize);
      auto pState       = myL2Heap.allocate64ByteAligned<uint8_t>(stateSize);
      auto pScratch     = myL2Heap.allocate64ByteAligned<uint8_t>(scratchSize);

      void *pOut = (void *) ddrBuffer;
      memset(pOut, 0, outputSize);

      /* Only run the test if the buffer allocations fit in the heap */
      if (pInputBlock0.get() && pOutputBlock.get() && pState.get() && pScratch.get() && pOut) {

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_dynamicRangeCompressor_createSuperNode(
             currPrm.staticIn0, pOut, pInputBlock0.get(), pOutputBlock.get(), pState.get(), pScratch.get(), scratchSize,
             currPrm, errorCtx);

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

         TISP_dynamicRangeCompressor_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (k = 0; k < NUM_REPS; k++) {

            mySuperNodeVec = TISP_dynamicRangeCompressor_createSuperNode(
                currPrm.staticIn0, pOut, pInputBlock0.get(), pOutputBlock.get(), pState.get(), pScratch.get(),
                scratchSize, currPrm, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating supernode: %s\n", errorCtx.getMessage());
               currentTestFail = 1;
               fail            = 1;
               continue;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the SuperNode
            TISP::execute::graph(mySuperNodeVec);

            TISP_dynamicRangeCompressor_deleteSuperNode(mySuperNodeVec);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();

            TI_profile_stop();
         }

         // get output to L1D
         int16_t outSum   = 0;
         int8_t *pOutTemp = (int8_t *) pOut; // treat output as bytes to be data type agnostic
         for (k = 0; k < outputSize; k++) {
            outSum += *pOutTemp;
            pOutTemp++;
         }

         // dummy store of outSum to insurpOutTempe that the compiler does not remove it.
         volatileSum = outSum;

         mySuperNodeVec = TISP_dynamicRangeCompressor_createSuperNode(currPrm.staticIn0, pOut, pInputBlock0.get(),
                                                                      pOutputBlock.get(), pState.get(), pScratch.get(),
                                                                      scratchSize, currPrm, errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            currentTestFail = 1;
            fail            = 1;
            continue;
         }

         // run warm instruction cache test
         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         if (currPrm.staticOut != nullptr) {
            if (currPrm.dataType == AUDIOLIB_FLOAT32) {

               status_ref_vs_opt = TI_compare_mem_2DDualStride_float((void *) pOut, (void *) currPrm.staticOut, 0,
                                                                     (double) 1e-5, widthIn, outHeight, outPitch,
                                                                     widthIn * sizeof(float), sizeof(float));
            }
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

         sprintf(desc, "%s generated input | Data size=%d ", testPatternString, AUDIOLIB_sizeof(currPrm.dataType));

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         uint64_t averageWarmCycles = pProfile[3 * tpi + 1];
         uint64_t dataSize          = heightIn * widthIn * AUDIOLIB_sizeof(currPrm.dataType);
         double   performanceGBPerSec =
             (double) 2 * dataSize /
             (double) averageWarmCycles; // 2*dataSize since we measure DDR/L2 bandwidth - I/P + O/P

         fprintf(fpOutputCSV,
                 "TISP_dynamicRangeCompressor_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, dataSize, archCycles, averageWarmCycles, ((double) averageWarmCycles / (double) archCycles),
                 performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.widthIn * currPrm.heightIn, 0, 0, currentTestFail, desc);
         TISP_dynamicRangeCompressor_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      }
      else {
         sprintf(desc, "Data size=%d, widthIn size=%d, heightIn size=%d", AUDIOLIB_sizeof(currPrm.dataType),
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

int test_main(uint32_t *pProfile) { return TISP_dynamicRangeCompressor_superNode_d(&pProfile[0], 0); }

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[256 * 3] = {0};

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
