// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_smoothedDelayNChannel_superNode_idat.h"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <audiolib.h>
#include <cmath>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <TISP_smoothedDelayNChannel.hpp>
#include <kernel/dpl/CacheP.h>

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2MB KB
#endif

#define TOTAL_DMA_CHANNELS (2)
#define ROUND_UP(x, y) ((((x) + (y) - 1U) / (y)) * (y))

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

using TISP::AUDIOLIB::SmoothedDelayNChannel;
using TISP::AUDIOLIB::SmoothedDelayNChannelConfig;
using TISP::AUDIOLIB::SmoothedDelayNChannelParamId;
using TISP::AUDIOLIB::SmoothedDelayNChannelTunableParams;

void TISP_smoothedDelayNChannel_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   TISP::handleAllocator().reset();
   TISP::nodeAllocator().reset();
}

template <typename T>
TISP::SuperNode::superNodeVec *
TISP_smoothedDelayNChannel_createSuperNodeT(const TISP_smoothedDelayNChannel_superNode_testParams_t &prm,
                                            size_t                                                   widthIn,
                                            size_t                                                   heightIn,
                                            size_t                                                   blockWidth,
                                            size_t                                                   blockHeight,
                                            size_t                                                   widthD,
                                            size_t                                                   heightD,
                                            size_t                                                   strideDelay,
                                            size_t                                                   scratchBytes,
                                            void                                                    *pOut,
                                            void                                                    *pInputBlock0,
                                            void                                                    *pOutputBlock,
                                            void                                                    *pDelay,
                                            void                                                    *pScratch,
                                            TISP::ErrorCtxt                                         &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc    = {pInputBlock0, TISP::ElementDType<T>::value, blockWidth,
                                           blockHeight,  blockWidth * sizeof(T),       (uint8_t) prm.interleave};
   const TISP::TISP_BufDesc2D outDesc   = {pOutputBlock, TISP::ElementDType<T>::value, blockWidth,
                                           blockHeight,  blockWidth * sizeof(T),       (uint8_t) prm.interleave};
   const TISP::TISP_BufDesc2D stateDesc = {pDelay, TISP::ElementDType<T>::value, widthD, heightD, strideDelay, 0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDesc, 1U};

   SmoothedDelayNChannelConfig config;
   config.maxDelaySamples = prm.maxDelaySamples;
   config.mode            = prm.mode;
   config.samplingRate    = prm.samplingRate;
   config.delayUnit       = prm.delayUnit;
   config.maxDelayMs      = prm.maxDelayMs;

   SmoothedDelayNChannelTunableParams<T> tunable;
   tunable.bypassMode    = prm.bypassMode;
   tunable.pDelay        = prm.staticInitialDelay;
   tunable.smoothingTime = prm.smoothingTime;

   auto k0 = std::make_unique<SmoothedDelayNChannel<T>>(&inputs, &outputs, &states, pScratch, scratchBytes, &config,
                                                        &tunable, "SmoothedDelayNChannel", 0, errorCtx);
   if (!errorCtx.isSuccess()) {
      printf("\nError creating SmoothedDelayNChannel node: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   // The graph starts at the initial delays and fades to the targets from its first block
   k0->setParams(static_cast<uint16_t>(SmoothedDelayNChannelParamId::kDelay), prm.staticTargetDelay,
                 prm.numChannels * sizeof(uint32_t), errorCtx);
   if (!errorCtx.isSuccess()) {
      printf("\nError setting SmoothedDelayNChannel params: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   auto myOpVec0 = std::make_unique<TISP::opVec>();
   myOpVec0->push_back(std::move(k0));

   auto s0 = std::make_unique<TISP::SuperNode::I2dToO2d<T, T>>(
       std::move(myOpVec0), (T *) prm.staticIn0, (T *) pOut, (T *) pInputBlock0, (T *) pOutputBlock, widthIn, heightIn,
       blockWidth, blockHeight, widthIn * sizeof(T), widthIn * sizeof(T), TOTAL_DMA_CHANNELS);

   auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();
   mySuperNodeVec->push_back(std::move(s0));
   return mySuperNodeVec;
}

TISP::SuperNode::superNodeVec *
TISP_smoothedDelayNChannel_createSuperNode(const TISP_smoothedDelayNChannel_superNode_testParams_t &prm,
                                           size_t                                                   widthIn,
                                           size_t                                                   heightIn,
                                           size_t                                                   blockWidth,
                                           size_t                                                   blockHeight,
                                           size_t                                                   widthD,
                                           size_t                                                   heightD,
                                           size_t                                                   strideDelay,
                                           size_t                                                   scratchBytes,
                                           void                                                    *pOut,
                                           void                                                    *pInputBlock0,
                                           void                                                    *pOutputBlock,
                                           void                                                    *pDelay,
                                           void                                                    *pScratch,
                                           TISP::ErrorCtxt                                         &errorCtx)
{
   if (prm.dataType == AUDIOLIB_FLOAT32) {
      return TISP_smoothedDelayNChannel_createSuperNodeT<float>(prm, widthIn, heightIn, blockWidth, blockHeight, widthD,
                                                                heightD, strideDelay, scratchBytes, pOut, pInputBlock0,
                                                                pOutputBlock, pDelay, pScratch, errorCtx);
   }
   else if (prm.dataType == AUDIOLIB_FLOAT64) {
      return TISP_smoothedDelayNChannel_createSuperNodeT<double>(
          prm, widthIn, heightIn, blockWidth, blockHeight, widthD, heightD, strideDelay, scratchBytes, pOut,
          pInputBlock0, pOutputBlock, pDelay, pScratch, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_smoothedDelayNChannel_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_smoothedDelayNChannel_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  fail       = 0;
   uint64_t archCycles = 0;

   TISP_smoothedDelayNChannel_superNode_testParams_t *prm;
   TISP_smoothedDelayNChannel_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_smoothedDelayNChannel_superNode");

   FILE *fpOutputCSV = fopen("TISP_smoothedDelayNChannel_superNode.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, "
                        "Data size, Arch cycles, Warm Cycles, Warm/Arch cycles, Performance (GB/s), Pass/Fail\n");

#ifdef HOST_EMULATION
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

   for (int32_t tpi = 0; tpi < test_cases; tpi++) {
      const TISP_smoothedDelayNChannel_superNode_testParams_t currPrm = prm[tpi];
      uint32_t                                                testNum = currPrm.testID;

      UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

      int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
      int32_t currentTestFail   = 0;

      const size_t elemSize     = AUDIOLIB_sizeof(currPrm.dataType);
      const size_t numChannels  = currPrm.numChannels;
      const size_t blockSamples = currPrm.blockSamples;
      // Same conversion as the node (floor in double): the delay state rows are sized in samples
      const size_t maxDelay =
          (currPrm.delayUnit == 0U)
              ? currPrm.maxDelaySamples
              : (size_t) std::floor(((double) currPrm.maxDelayMs * (double) currPrm.samplingRate) / 1000.0);
      size_t widthIn, heightIn, blockWidth, blockHeight;
      if (currPrm.interleave == 1U) {
         widthIn     = numChannels;
         heightIn    = currPrm.numSamples;
         blockWidth  = numChannels;
         blockHeight = blockSamples;
      }
      else {
         widthIn     = currPrm.numSamples;
         heightIn    = numChannels;
         blockWidth  = blockSamples;
         blockHeight = numChannels;
      }

      // The delay line always holds one row per channel
      const size_t widthD  = maxDelay + blockSamples;
      const size_t heightD = numChannels;
      size_t       rowElems, delayAlign;
      if (currPrm.mode == 0U) {
         rowElems   = ROUND_UP(maxDelay + blockSamples, 16U);
         delayAlign = 64U;
      }
      else {
         // The SE circular block is a power of two of at least 512 bytes, and the ring is aligned to its size
         rowElems = 128U;
         while (rowElems < (maxDelay + blockSamples)) {
            rowElems *= 2U;
         }
         delayAlign = rowElems * elemSize;
      }
      const size_t strideDelay = rowElems * elemSize;

      // Weight table (blockSamples rounded to 4 vectors) plus, interleaved, numChannels rounded to a vector of rows
      const size_t lanes       = __C7X_VEC_SIZE_BYTES__ / elemSize;
      size_t       scratchSize = ROUND_UP(blockSamples, 4U * lanes) * elemSize;
      if (currPrm.interleave == 1U) {
         scratchSize += ROUND_UP(numChannels, lanes) * blockSamples * elemSize;
      }
      const size_t blockBytes = blockWidth * blockHeight * elemSize;
      const size_t outPitch   = widthIn * elemSize;
      const size_t outputSize = heightIn * outPitch;

      /* 2x buffer allocation for ping-pong buffers */
      auto  pInputBlock0 = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockBytes);
      auto  pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockBytes);
      auto  pScratch     = myL2Heap.allocate64ByteAligned<uint8_t>(scratchSize);
      auto  pDelay       = myL2Heap.allocateCustomAligned<uint8_t>(heightD * strideDelay, delayAlign);
      void *pOut         = (void *) ddrBuffer;

      if (pInputBlock0.get() && pOutputBlock.get() && pScratch.get() && pDelay.get()) {
         TISP::ErrorCtxt errorCtx;

         // Cold run; the constructor clears the delay state, so every run starts from silence
         TI_profile_start(TI_PROFILE_KERNEL_INIT);
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_smoothedDelayNChannel_createSuperNode(
             currPrm, widthIn, heightIn, blockWidth, blockHeight, widthD, heightD, strideDelay, scratchSize, pOut,
             pInputBlock0.get(), pOutputBlock.get(), pDelay.get(), pScratch.get(), errorCtx);
         TI_profile_stop();
         if (mySuperNodeVec == nullptr) {
            fail = 1;
            continue;
         }
         memset(pOut, 0, outputSize);
         TI_profile_start(TI_PROFILE_KERNEL_OPT);
         TISP::execute::graph(mySuperNodeVec);
         TI_profile_stop();
         TISP_smoothedDelayNChannel_deleteSuperNode(mySuperNodeVec);

         for (uint32_t k = 0; (k < NUM_REPS) && (currentTestFail == 0); k++) {
            mySuperNodeVec = TISP_smoothedDelayNChannel_createSuperNode(
                currPrm, widthIn, heightIn, blockWidth, blockHeight, widthD, heightD, strideDelay, scratchSize, pOut,
                pInputBlock0.get(), pOutputBlock.get(), pDelay.get(), pScratch.get(), errorCtx);
            if (mySuperNodeVec == nullptr) {
               currentTestFail = 1;
               break;
            }
            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
            TISP::execute::graph(mySuperNodeVec);
            TI_profile_stop();
            TISP_smoothedDelayNChannel_deleteSuperNode(mySuperNodeVec);
         }

         // Last run is the one compared: a fresh graph, output cleared first
         mySuperNodeVec = TISP_smoothedDelayNChannel_createSuperNode(
             currPrm, widthIn, heightIn, blockWidth, blockHeight, widthD, heightD, strideDelay, scratchSize, pOut,
             pInputBlock0.get(), pOutputBlock.get(), pDelay.get(), pScratch.get(), errorCtx);
         if (mySuperNodeVec != nullptr) {
            memset(pOut, 0, outputSize);
            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
            TISP::execute::graph(mySuperNodeVec);
            TI_profile_stop();
            TISP_smoothedDelayNChannel_deleteSuperNode(mySuperNodeVec);

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut;
            for (size_t k = 0; k < outputSize; k++) {
               outSum += pOutTemp[k];
            }
            volatileSum = outSum;

            status_ref_vs_opt =
                TI_compare_mem_2DDualStride_float(pOut, currPrm.staticOut, 0.001, (double) powf(2, -10), widthIn,
                                                  heightIn, outPitch, widthIn * elemSize, elemSize);
         }

         currentTestFail = ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;
         fail            = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) (TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM) / NUM_REPS);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc,
                 "%s generated input | %s mode=%u interleave=%u ch=%u N=%u block=%u maxDelay=%u samples "
                 "delayUnit=%u "
                 "smoothing=%.2fms bypass=%u",
                 testPatternString, (elemSize == sizeof(double)) ? "double" : "float", currPrm.mode, currPrm.interleave,
                 currPrm.numChannels, currPrm.numSamples, currPrm.blockSamples, (uint32_t) maxDelay,
                 currPrm.delayUnit, (double) currPrm.smoothingTime, currPrm.bypassMode);

         uint64_t averageWarmCycles   = pProfile[3 * tpi + 1];
         uint64_t dataSize            = heightIn * widthIn * elemSize;
         double   performanceGBPerSec = 2 * (double) dataSize / (double) averageWarmCycles; // I/P + O/P traffic

         fprintf(fpOutputCSV,
                 "TISP_smoothedDelayNChannel_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, dataSize, archCycles, averageWarmCycles, ((double) averageWarmCycles / (double) archCycles),
                 performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.numSamples * currPrm.numChannels, 0, 0, currentTestFail, desc);
      }
      else {
         sprintf(desc, "numChannels=%u, numSamples=%u: buffers do not fit", currPrm.numChannels, currPrm.numSamples);
         TI_profile_skip_test(desc);
         TI_profile_clear_run_stats();
      }
   }

   fclose(fpOutputCSV);
   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_smoothedDelayNChannel_superNode_d(&pProfile[0], 0); }

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int      fail = 1;
   uint32_t profile[256 * 3];

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   if (fail == 0)
      printf("Test Pass!\n");
   else
      printf("Test Fail!\n");

   for (int i = 0; i < test_cases; i++) {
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
