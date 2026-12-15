// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_smoothedDelayMixer_superNode_idat.h"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <audiolib.h>
#include <cmath>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <TISP_smoothedDelayMixer.hpp>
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

/* DMA transfer counts (bytes of one block row, rows per block, blocks per dimension) are 16-bit */
#define DMA_ICNT_MAX (0xFFFFU)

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

using TISP::AUDIOLIB::SmoothedDelayMixer;
using TISP::AUDIOLIB::SmoothedDelayMixerConfig;
using TISP::AUDIOLIB::SmoothedDelayMixerParamId;
using TISP::AUDIOLIB::SmoothedDelayMixerTunableParams;

/**
 * Buffer geometry of one test case, in memory layout.
 *
 * The supernode moves whole blocks between DDR and L2 and runs the SmoothedDelayMixer node once per block. The signal
 * is split along the sample axis only, so the N-channel input and the M-channel output have the same number of blocks
 * and block k of the output is produced from block k of the input. The node keeps its delay lines and its fade and
 * gain ramps from one block to the next, so the stitched output equals one pass over the whole signal.
 *
 *   planar      : input N rows of numSamples,   output M rows of numSamples
 *   interleaved : input numSamples rows of N,   output numSamples rows of M
 */
struct SmoothedDelayMixerSuperNodeDims {
   size_t widthIn, heightIn;           /* whole input                   */
   size_t widthOut, heightOut;         /* whole output                  */
   size_t blockWidthIn, blockHeightIn; /* one input block (dense in L2) */
   size_t blockWidthOut, blockHeightOut;
   size_t inPitch;       /* bytes, dense static input  */
   size_t outPitch;      /* bytes, dense DDR output    */
   size_t inBlockBytes;  /* one input block            */
   size_t outBlockBytes; /* one output block           */
   size_t widthD;        /* delay line: maxDelay + blockSamples */
   size_t heightD;       /* delay line: one row per input channel */
   size_t strideDelay;   /* bytes                      */
   size_t delayAlign;    /* bytes                      */
   size_t scratchBytes;
};

static const char *TISP_smoothedDelayMixer_superNode_getDims(const TISP_smoothedDelayMixer_superNode_testParams_t &prm,
                                                             SmoothedDelayMixerSuperNodeDims                      &d)
{
   const size_t elemSize = AUDIOLIB_sizeof(prm.dataType);

   if (elemSize == 0U) {
      return "unsupported data type";
   }
   if ((prm.blockSamples == 0U) || ((prm.numSamples % prm.blockSamples) != 0U)) {
      return "blockSamples must divide numSamples exactly";
   }

   if (prm.interleave == 1U) {
      d.widthIn        = prm.inChannels;
      d.heightIn       = prm.numSamples;
      d.widthOut       = prm.outChannels;
      d.heightOut      = prm.numSamples;
      d.blockWidthIn   = prm.inChannels;
      d.blockHeightIn  = prm.blockSamples;
      d.blockWidthOut  = prm.outChannels;
      d.blockHeightOut = prm.blockSamples;
   }
   else {
      d.widthIn        = prm.numSamples;
      d.heightIn       = prm.inChannels;
      d.widthOut       = prm.numSamples;
      d.heightOut      = prm.outChannels;
      d.blockWidthIn   = prm.blockSamples;
      d.blockHeightIn  = prm.inChannels;
      d.blockWidthOut  = prm.blockSamples;
      d.blockHeightOut = prm.outChannels;
   }

   d.inPitch       = d.widthIn * elemSize;
   d.outPitch      = d.widthOut * elemSize;
   d.inBlockBytes  = d.blockWidthIn * d.blockHeightIn * elemSize;
   d.outBlockBytes = d.blockWidthOut * d.blockHeightOut * elemSize;

   // The delay line always holds one row per input channel
   d.widthD  = prm.maxDelay + prm.blockSamples;
   d.heightD = prm.inChannels;
   size_t rowElems;
   if (prm.mode == 0U) {
      rowElems     = ROUND_UP(d.widthD, 16U);
      d.delayAlign = 64U;
   }
   else {
      // The SE circular block is a power of two of at least 512 bytes, and the ring is aligned to its size
      rowElems = 128U;
      while (rowElems < d.widthD) {
         rowElems *= 2U;
      }
      d.delayAlign = rowElems * elemSize;
   }
   d.strideDelay = rowElems * elemSize;

   // Weight table (blockSamples rounded to 4 vectors), two tap rows and, interleaved, the output staging rows
   const size_t lanes    = __C7X_VEC_SIZE_BYTES__ / elemSize;
   const size_t tapElems = ROUND_UP(prm.blockSamples, lanes);
   d.scratchBytes        = (ROUND_UP(prm.blockSamples, 4U * lanes) + (2U * tapElems)) * elemSize;
   if (prm.interleave == 1U) {
      d.scratchBytes += ROUND_UP(prm.outChannels, lanes) * prm.blockSamples * elemSize;
   }

   if (((d.blockWidthOut * elemSize) > DMA_ICNT_MAX) || (d.blockHeightOut > DMA_ICNT_MAX) ||
       ((d.blockWidthIn * elemSize) > DMA_ICNT_MAX) || (d.blockHeightIn > DMA_ICNT_MAX) ||
       ((prm.numSamples / prm.blockSamples) > DMA_ICNT_MAX)) {
      return "block dimensions exceed the 16-bit DMA transfer counts";
   }

   return nullptr;
}

void TISP_smoothedDelayMixer_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   TISP::handleAllocator().reset();
   TISP::nodeAllocator().reset();
}

template <typename T>
TISP::SuperNode::superNodeVec *
TISP_smoothedDelayMixer_createSuperNodeT(const TISP_smoothedDelayMixer_superNode_testParams_t &prm,
                                         const SmoothedDelayMixerSuperNodeDims                &d,
                                         void                                                 *pOut,
                                         void                                                 *pInputBlock0,
                                         void                                                 *pOutputBlock,
                                         void                                                 *pDelay,
                                         void                                                 *pScratch,
                                         TISP::ErrorCtxt                                      &errorCtx)
{
   // The node works on one dense L2 block: pitch is the block row
   const TISP::TISP_BufDesc2D inDesc    = {pInputBlock0,    TISP::ElementDType<T>::value, d.blockWidthIn,
                                           d.blockHeightIn, d.blockWidthIn * sizeof(T),   (uint8_t) prm.interleave};
   const TISP::TISP_BufDesc2D outDesc   = {pOutputBlock,     TISP::ElementDType<T>::value, d.blockWidthOut,
                                           d.blockHeightOut, d.blockWidthOut * sizeof(T),  (uint8_t) prm.interleave};
   const TISP::TISP_BufDesc2D stateDesc = {pDelay, TISP::ElementDType<T>::value, d.widthD, d.heightD, d.strideDelay,
                                           0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDesc, 1U};

   SmoothedDelayMixerConfig config;
   config.maxDelay     = prm.maxDelay;
   config.mode         = prm.mode;
   config.samplingRate = prm.samplingRate;

   // A null initial array builds the node with its defaults (delay 0, gain 1)
   SmoothedDelayMixerTunableParams<T> tunable;
   tunable.pDelay             = static_cast<uint32_t *>(prm.staticInitialDelay);
   tunable.pGain              = static_cast<float *>(prm.staticInitialGain);
   tunable.smoothingTimeDelay = prm.smoothingTimeDelay;
   tunable.smoothingTimeGain  = prm.smoothingTimeGain;

   auto k0 = std::make_unique<SmoothedDelayMixer<T>>(&inputs, &outputs, &states, pScratch, d.scratchBytes, &config,
                                                     &tunable, "SmoothedDelayMixer", 0, errorCtx);
   if (!errorCtx.isSuccess()) {
      printf("\nError creating SmoothedDelayMixer node: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   // The graph starts at the initial values and moves to the targets from its first block
   SmoothedDelayMixerTunableParams<T> target;
   target.pDelay             = static_cast<uint32_t *>(prm.staticTargetDelay);
   target.pGain              = static_cast<float *>(prm.staticTargetGain);
   target.smoothingTimeDelay = prm.smoothingTimeDelay;
   target.smoothingTimeGain  = prm.smoothingTimeGain;
   k0->setParams(static_cast<uint16_t>(SmoothedDelayMixerParamId::kAll), &target, sizeof(target), errorCtx);
   if (!errorCtx.isSuccess()) {
      printf("\nError setting SmoothedDelayMixer params: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   auto myOpVec0 = std::make_unique<TISP::opVec>();
   myOpVec0->push_back(std::move(k0));

   // Output rows (M channels) differ from input rows (N channels), so the generic supernode is used
   auto s0 = std::make_unique<TISP::SuperNode::I2dToO2dDiffDims<T, T>>(
       std::move(myOpVec0), (T *) prm.staticIn0, (T *) pOut, (T *) pInputBlock0, (T *) pOutputBlock, d.widthIn,
       d.heightIn, d.widthOut, d.heightOut, d.blockWidthIn, d.blockHeightIn, d.blockWidthOut, d.blockHeightOut,
       d.inPitch, d.outPitch, TOTAL_DMA_CHANNELS);

   auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();
   mySuperNodeVec->push_back(std::move(s0));
   return mySuperNodeVec;
}

TISP::SuperNode::superNodeVec *
TISP_smoothedDelayMixer_createSuperNode(const TISP_smoothedDelayMixer_superNode_testParams_t &prm,
                                        const SmoothedDelayMixerSuperNodeDims                &d,
                                        void                                                 *pOut,
                                        void                                                 *pInputBlock0,
                                        void                                                 *pOutputBlock,
                                        void                                                 *pDelay,
                                        void                                                 *pScratch,
                                        TISP::ErrorCtxt                                      &errorCtx)
{
   if (prm.dataType == AUDIOLIB_FLOAT32) {
      return TISP_smoothedDelayMixer_createSuperNodeT<float>(prm, d, pOut, pInputBlock0, pOutputBlock, pDelay, pScratch,
                                                             errorCtx);
   }
   else if (prm.dataType == AUDIOLIB_FLOAT64) {
      return TISP_smoothedDelayMixer_createSuperNodeT<double>(prm, d, pOut, pInputBlock0, pOutputBlock, pDelay,
                                                              pScratch, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_smoothedDelayMixer_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_smoothedDelayMixer_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  fail       = 0;
   uint64_t archCycles = 0;

   TISP_smoothedDelayMixer_superNode_testParams_t *prm;
   TISP_smoothedDelayMixer_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_smoothedDelayMixer_superNode");

   FILE *fpOutputCSV = fopen("TISP_smoothedDelayMixer_superNode.csv", "w");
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
      const TISP_smoothedDelayMixer_superNode_testParams_t currPrm = prm[tpi];
      uint32_t                                             testNum = currPrm.testID;

      UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

      int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
      int32_t currentTestFail   = 0;

      const size_t                    elemSize = AUDIOLIB_sizeof(currPrm.dataType);
      SmoothedDelayMixerSuperNodeDims d        = {};
      const char                     *dimsErr  = TISP_smoothedDelayMixer_superNode_getDims(currPrm, d);
      if (dimsErr != nullptr) {
         printf("\nTest %u: invalid test case: %s\n", testNum, dimsErr);
         fail = 1;
         continue;
      }

      const size_t outputSize = d.heightOut * d.outPitch;

      /* 2x buffer allocation for ping-pong buffers */
      auto  pInputBlock0 = myL2Heap.allocate64ByteAligned<uint8_t>(2 * d.inBlockBytes);
      auto  pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * d.outBlockBytes);
      auto  pScratch     = myL2Heap.allocate64ByteAligned<uint8_t>(d.scratchBytes);
      auto  pDelay       = myL2Heap.allocateCustomAligned<uint8_t>(d.heightD * d.strideDelay, d.delayAlign);
      void *pOut         = (void *) ddrBuffer;

      if (pInputBlock0.get() && pOutputBlock.get() && pScratch.get() && pDelay.get() &&
          (outputSize <= sizeof(ddrBuffer))) {
         TISP::ErrorCtxt errorCtx;

         // Cold run; the constructor clears the delay state, so every run starts from silence
         TI_profile_start(TI_PROFILE_KERNEL_INIT);
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_smoothedDelayMixer_createSuperNode(
             currPrm, d, pOut, pInputBlock0.get(), pOutputBlock.get(), pDelay.get(), pScratch.get(), errorCtx);
         TI_profile_stop();
         if (mySuperNodeVec == nullptr) {
            fail = 1;
            continue;
         }
         memset(pOut, 0, outputSize);
         TI_profile_start(TI_PROFILE_KERNEL_OPT);
         TISP::execute::graph(mySuperNodeVec);
         TI_profile_stop();
         TISP_smoothedDelayMixer_deleteSuperNode(mySuperNodeVec);

         for (uint32_t k = 0; (k < NUM_REPS) && (currentTestFail == 0); k++) {
            mySuperNodeVec = TISP_smoothedDelayMixer_createSuperNode(
                currPrm, d, pOut, pInputBlock0.get(), pOutputBlock.get(), pDelay.get(), pScratch.get(), errorCtx);
            if (mySuperNodeVec == nullptr) {
               currentTestFail = 1;
               break;
            }
            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
            TISP::execute::graph(mySuperNodeVec);
            TI_profile_stop();
            TISP_smoothedDelayMixer_deleteSuperNode(mySuperNodeVec);
         }

         // Last run is the one compared: a fresh graph, output cleared first
         mySuperNodeVec = TISP_smoothedDelayMixer_createSuperNode(
             currPrm, d, pOut, pInputBlock0.get(), pOutputBlock.get(), pDelay.get(), pScratch.get(), errorCtx);
         if (mySuperNodeVec != nullptr) {
            memset(pOut, 0, outputSize);
            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
            TISP::execute::graph(mySuperNodeVec);
            TI_profile_stop();
            TISP_smoothedDelayMixer_deleteSuperNode(mySuperNodeVec);

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut;
            for (size_t k = 0; k < outputSize; k++) {
               outSum += pOutTemp[k];
            }
            volatileSum = outSum;

            status_ref_vs_opt =
                TI_compare_mem_2DDualStride_float(pOut, currPrm.staticOut, 0.001, (double) powf(2, -10), d.widthOut,
                                                  d.heightOut, d.outPitch, d.widthOut * elemSize, elemSize);
         }

         currentTestFail = ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;
         fail            = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) (TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM) / NUM_REPS);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc,
                 "%s generated input | %s mode=%u interleave=%u in=%u out=%u N=%u block=%u maxDelay=%u "
                 "smoothing delay=%.2fms gain=%.2fms",
                 testPatternString, (elemSize == sizeof(double)) ? "double" : "float", currPrm.mode, currPrm.interleave,
                 currPrm.inChannels, currPrm.outChannels, currPrm.numSamples, currPrm.blockSamples, currPrm.maxDelay,
                 (double) currPrm.smoothingTimeDelay, (double) currPrm.smoothingTimeGain);

         uint64_t averageWarmCycles = pProfile[3 * tpi + 1];
         uint64_t inDataSize        = d.heightIn * d.widthIn * elemSize;
         uint64_t outDataSize       = d.heightOut * d.widthOut * elemSize;
         double   performanceGBPerSec =
             (double) (inDataSize + outDataSize) / (double) averageWarmCycles; // DDR/L2 bandwidth - I/P + O/P

         fprintf(fpOutputCSV,
                 "TISP_smoothedDelayMixer_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, outDataSize, archCycles, averageWarmCycles,
                 ((double) averageWarmCycles / (double) archCycles), performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.numSamples * currPrm.outChannels, 0, 0, currentTestFail, desc);
      }
      else {
         sprintf(desc, "inChannels=%u, outChannels=%u, numSamples=%u: buffers do not fit", currPrm.inChannels,
                 currPrm.outChannels, currPrm.numSamples);
         TI_profile_skip_test(desc);
         TI_profile_clear_run_stats();
      }
   }

   fclose(fpOutputCSV);

   (void) LevelOfFeedback;

   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_smoothedDelayMixer_superNode_d(&pProfile[0], 0); }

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
