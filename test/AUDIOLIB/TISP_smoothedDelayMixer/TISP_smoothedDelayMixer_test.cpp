// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <cmath>
#include <tisp.hpp>

#include "TISP_smoothedDelayMixer_cn.h"
#include "TISP_smoothedDelayMixer_idat.h"
#include "common/AUDIOLIB_bufParams.h"

#define ROUND_UP(x, y) ((((x) + (y) - 1U) / (y)) * (y))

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

using TISP::AUDIOLIB::kSmoothedDelayMixerMaxPaths;
using TISP::AUDIOLIB::SmoothedDelayMixer;
using TISP::AUDIOLIB::SmoothedDelayMixerConfig;
using TISP::AUDIOLIB::SmoothedDelayMixerParamId;
using TISP::AUDIOLIB::SmoothedDelayMixerTunableParams;

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_smoothedDelayMixer_createNode(void                           *pIn,
                                                                    void                           *pDelay,
                                                                    void                           *pScratch,
                                                                    void                           *pOut,
                                                                    size_t                          widthIn,
                                                                    size_t                          heightIn,
                                                                    size_t                          widthOut,
                                                                    size_t                          heightOut,
                                                                    size_t                          widthD,
                                                                    size_t                          heightD,
                                                                    size_t                          strideIn,
                                                                    size_t                          strideDelay,
                                                                    size_t                          strideOut,
                                                                    uint8_t                         interleave,
                                                                    const SmoothedDelayMixerConfig &config,
                                                                    uint32_t                       *pInitialDelay,
                                                                    float                          *pInitialGain,
                                                                    float                           smoothingTimeDelay,
                                                                    float                           smoothingTimeGain,
                                                                    size_t                          scratchBytes,
                                                                    TISP::ErrorCtxt                &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, interleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut,      TISP::ElementDType<T>::value, widthOut, heightOut, strideOut,
                                         interleave};
   // The delay line always holds one row per input channel, whatever the data layout
   const TISP::TISP_BufDesc2D stateDesc = {pDelay, TISP::ElementDType<T>::value, widthD, heightD, strideDelay, 0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDesc, 1U};

   SmoothedDelayMixerTunableParams<T> tunable;
   tunable.pDelay             = pInitialDelay;
   tunable.pGain              = pInitialGain;
   tunable.smoothingTimeDelay = smoothingTimeDelay;
   tunable.smoothingTimeGain  = smoothingTimeGain;

   return std::make_unique<SmoothedDelayMixer<T>>(&inputs, &outputs, &states, pScratch, scratchBytes, &config, &tunable,
                                                  "SmoothedDelayMixer", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_smoothedDelayMixer_createKernelObject(void                           *pIn,
                                                                            void                           *pDelay,
                                                                            void                           *pScratch,
                                                                            void                           *pOut,
                                                                            size_t                          widthIn,
                                                                            size_t                          heightIn,
                                                                            size_t                          widthOut,
                                                                            size_t                          heightOut,
                                                                            size_t                          widthD,
                                                                            size_t                          heightD,
                                                                            size_t                          strideIn,
                                                                            size_t                          strideDelay,
                                                                            size_t                          strideOut,
                                                                            uint8_t                         interleave,
                                                                            const SmoothedDelayMixerConfig &config,
                                                                            uint32_t        *pInitialDelay,
                                                                            float           *pInitialGain,
                                                                            float            smoothingTimeDelay,
                                                                            float            smoothingTimeGain,
                                                                            size_t           scratchBytes,
                                                                            uint32_t         dataType,
                                                                            TISP::ErrorCtxt &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_smoothedDelayMixer_createNode<float>(pIn, pDelay, pScratch, pOut, widthIn, heightIn, widthOut,
                                                       heightOut, widthD, heightD, strideIn, strideDelay, strideOut,
                                                       interleave, config, pInitialDelay, pInitialGain,
                                                       smoothingTimeDelay, smoothingTimeGain, scratchBytes, errorCtx);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      return TISP_smoothedDelayMixer_createNode<double>(pIn, pDelay, pScratch, pOut, widthIn, heightIn, widthOut,
                                                        heightOut, widthD, heightD, strideIn, strideDelay, strideOut,
                                                        interleave, config, pInitialDelay, pInitialGain,
                                                        smoothingTimeDelay, smoothingTimeGain, scratchBytes, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_smoothedDelayMixer_createKernelObject",
                                        "unsupported data type for SmoothedDelayMixer kernel");
      return nullptr;
   }
}

int TISP_smoothedDelayMixer_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  fail       = 0;
   uint64_t archCycles = 0;

   TISP_smoothedDelayMixer_testParams_t *prm;
   TISP_smoothedDelayMixer_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_smoothedDelayMixer");

   FILE *fpOutputCSV = fopen("TISP_smoothedDelayMixer.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "WidthIn, HeightIn, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   for (int32_t tpi = 0; tpi < test_cases; tpi++) {
      TISP_smoothedDelayMixer_testParams_t currPrm = prm[tpi];
      uint32_t                             testNum = currPrm.testID;

      for (uint32_t repCount = 0; repCount < currPrm.numReps; repCount++) {
         UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

         int32_t status_nat_vs_opt = TI_TEST_KERNEL_FAIL;
         int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
         int32_t currentTestFail   = 0;

         const bool   isDouble    = (currPrm.dataType == AUDIOLIB_FLOAT64);
         const size_t dataSize    = AUDIOLIB_sizeof(currPrm.dataType);
         const size_t numBlocks   = currPrm.numBlocks;
         const size_t inChannels  = currPrm.inChannels;
         const size_t outChannels = currPrm.outChannels;
         const size_t numPaths    = inChannels * outChannels;
         const size_t numSamples  = currPrm.numSamples;
         const size_t maxDelay    = currPrm.maxDelay;
         const size_t strideIn    = currPrm.strideIn;
         const size_t strideOut   = currPrm.strideOut;
         size_t       widthIn, heightIn, widthOut, heightOut;
         if (currPrm.interleave == 1U) {
            widthIn   = inChannels;
            heightIn  = numSamples;
            widthOut  = outChannels;
            heightOut = numSamples;
         }
         else {
            widthIn   = numSamples;
            heightIn  = inChannels;
            widthOut  = numSamples;
            heightOut = outChannels;
         }

         // The delay line always holds one row per input channel
         const size_t widthD  = maxDelay + numSamples;
         const size_t heightD = inChannels;
         size_t       rowElems, delayAlign;
         if (currPrm.mode == 0U) {
            rowElems   = ROUND_UP(maxDelay + numSamples, 16U);
            delayAlign = 64U;
         }
         else {
            // The SE circular block is a power of two of at least 512 bytes, and the ring is aligned to its size
            rowElems = 128U;
            while (rowElems < (maxDelay + numSamples)) {
               rowElems *= 2U;
            }
            delayAlign = rowElems * dataSize;
         }
         const size_t strideDelay = rowElems * dataSize;

         // Weight table (numSamples rounded to 4 vectors), two tap rows and, interleaved, the output staging rows
         const size_t lanes       = __C7X_VEC_SIZE_BYTES__ / dataSize;
         const size_t tapElems    = ROUND_UP(numSamples, lanes);
         size_t       scratchSize = (ROUND_UP(numSamples, 4U * lanes) + (2U * tapElems)) * dataSize;
         if (currPrm.interleave == 1U) {
            scratchSize += ROUND_UP(outChannels, lanes) * numSamples * dataSize;
         }

         const size_t frameInBytes   = heightIn * strideIn;
         const size_t frameOutBytes  = heightOut * strideOut;
         const size_t packedFrameIn  = widthIn * heightIn * dataSize;
         const size_t inputSize      = numBlocks * frameInBytes;
         const size_t outputSize     = numBlocks * frameOutBytes;
         const size_t delaySizeBytes = heightD * strideDelay;

         auto pIn      = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pScratch = myL2Heap.allocate64ByteAligned<uint8_t>(scratchSize);
         auto pOut     = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
         auto pDelay   = myL2Heap.allocateCustomAligned<uint8_t>(delaySizeBytes, delayAlign);

         // Natural C buffers live in DDR: output, then the delay rows
         uint8_t   *pOutCn   = (uint8_t *) ddrBuffer;
         uint8_t   *pDelayCn = (uint8_t *) ROUND_UP((uintptr_t) (pOutCn + outputSize), (uintptr_t) 64U);
         const bool ddrFits  = (pDelayCn + delaySizeBytes) <= ((uint8_t *) ddrBuffer + sizeof(ddrBuffer));

         if (pIn.get() && pDelay.get() && pScratch.get() && pOut.get() && ddrFits) {
            for (size_t n = 0; n < numBlocks; n++) {
               TI_fillBuffer_float(currPrm.testPattern, 0, pIn.get() + n * frameInBytes,
                                   (uint8_t *) currPrm.staticIn0 + n * packedFrameIn, widthIn, heightIn, strideIn,
                                   dataSize, testPatternString);
            }
            memset(pOut.get(), 0, outputSize);
            memset(pOutCn, 0, outputSize);
            memset(pDelayCn, 0, delaySizeBytes);

            SmoothedDelayMixerConfig config;
            config.maxDelay     = currPrm.maxDelay;
            config.mode         = currPrm.mode;
            config.samplingRate = currPrm.samplingRate;

            // A null initial array builds the node with its defaults (delay 0, gain 1)
            uint32_t *pInitialDelay = static_cast<uint32_t *>(currPrm.staticInitialDelay);
            float    *pInitialGain  = static_cast<float *>(currPrm.staticInitialGain);
            uint32_t *pTargetDelay  = static_cast<uint32_t *>(currPrm.staticTargetDelay);
            float    *pTargetGain   = static_cast<float *>(currPrm.staticTargetGain);

            TI_profile_start(TI_PROFILE_KERNEL_INIT);
            TISP::ErrorCtxt                  errorCtx;
            std::unique_ptr<TISP::VirtualOp> k0 = TISP_smoothedDelayMixer_createKernelObject(
                pIn.get(), pDelay.get(), pScratch.get(), pOut.get(), widthIn, heightIn, widthOut, heightOut, widthD,
                heightD, strideIn, strideDelay, strideOut, (uint8_t) currPrm.interleave, config, pInitialDelay,
                pInitialGain, currPrm.smoothingTimeDelay, currPrm.smoothingTimeGain, scratchSize, currPrm.dataType,
                errorCtx);
            TI_profile_stop();

            if (!errorCtx.isSuccess()) {
               printf("\nTest %u: error creating node: %s\n", testNum, errorCtx.getMessage());
               return -1;
            }

            // The run starts at the initial values and moves to the targets from the first frame
            SmoothedDelayMixerTunableParams<float> target;
            target.pDelay             = pTargetDelay;
            target.pGain              = pTargetGain;
            target.smoothingTimeDelay = currPrm.smoothingTimeDelay;
            target.smoothingTimeGain  = currPrm.smoothingTimeGain;
            k0->setParams(static_cast<uint16_t>(SmoothedDelayMixerParamId::kAll), &target, sizeof(target), errorCtx);
            if (!errorCtx.isSuccess()) {
               printf("\nTest %u: setParams failed: %s\n", testNum, errorCtx.getMessage());
               currentTestFail = 1;
            }

            uint32_t delayBack[kSmoothedDelayMixerMaxPaths];
            size_t   delaySize = sizeof(delayBack);
            if (!k0->getParams((uint16_t) SmoothedDelayMixerParamId::kDelay, delayBack, &delaySize, errorCtx) ||
                (memcmp(delayBack, pTargetDelay, numPaths * sizeof(uint32_t)) != 0)) {
               printf("\nTest %u: getParams did not return the target delays\n", testNum);
               currentTestFail = 1;
            }
            float  gainBack[kSmoothedDelayMixerMaxPaths];
            size_t gainSize = sizeof(gainBack);
            if (!k0->getParams((uint16_t) SmoothedDelayMixerParamId::kGain, gainBack, &gainSize, errorCtx) ||
                (memcmp(gainBack, pTargetGain, numPaths * sizeof(float)) != 0)) {
               printf("\nTest %u: getParams did not return the target gains\n", testNum);
               currentTestFail = 1;
            }

            TISP::SetAddr_t kAddr;
            for (size_t n = 0; n < numBlocks; n++) {
               kAddr.src[0] = pIn.get() + n * frameInBytes;
               kAddr.dst[0] = pOut.get() + n * frameOutBytes;
               k0->setAddr(kAddr, TISP::kAddrModeInOut);

               const uint32_t profilePoint = (n == 0U)               ? TI_PROFILE_KERNEL_OPT
                                             : (n + 1U == numBlocks) ? TI_PROFILE_KERNEL_OPT_WARMWRB
                                                                     : TI_PROFILE_KERNEL_OPT_WARM;
               if (profilePoint == TI_PROFILE_KERNEL_OPT_WARM) {
                  TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);
               }
               TI_profile_start(profilePoint);
               k0->exec();
               TI_profile_stop();
            }

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut.get();
            for (size_t k = 0; k < outputSize; k++) {
               outSum += pOutTemp[k];
            }
            volatileSum = outSum;

            // Natural C: same start (initial values, applied at once) and the same set before the first frame
            uint32_t defaultDelay[kSmoothedDelayMixerMaxPaths];
            float    defaultGain[kSmoothedDelayMixerMaxPaths];
            for (size_t p = 0; p < numPaths; p++) {
               defaultDelay[p] = 0U;
               defaultGain[p]  = 1.0f;
            }
            TISP_smoothedDelayMixer_cnState cnState;
            AUDIOLIB_smoothedDelayMixer_cn_init(&cnState, currPrm.mode, currPrm.interleave, currPrm.inChannels,
                                                currPrm.outChannels, currPrm.numSamples, currPrm.maxDelay,
                                                currPrm.samplingRate, strideDelay / dataSize);
            AUDIOLIB_smoothedDelayMixer_cn_set(&cnState, (pInitialDelay != nullptr) ? pInitialDelay : defaultDelay,
                                               (pInitialGain != nullptr) ? pInitialGain : defaultGain, 0.0f, 0.0f);
            AUDIOLIB_smoothedDelayMixer_cn_set(&cnState, pTargetDelay, pTargetGain, currPrm.smoothingTimeDelay,
                                               currPrm.smoothingTimeGain);
            for (size_t n = 0; n < numBlocks; n++) {
               if (isDouble) {
                  AUDIOLIB_smoothedDelayMixer_cn<double>(pIn.get() + n * frameInBytes, pDelayCn,
                                                         pOutCn + n * frameOutBytes, &cnState, strideIn / dataSize,
                                                         strideOut / dataSize, strideDelay / dataSize);
               }
               else {
                  AUDIOLIB_smoothedDelayMixer_cn<float>(pIn.get() + n * frameInBytes, pDelayCn,
                                                        pOutCn + n * frameOutBytes, &cnState, strideIn / dataSize,
                                                        strideOut / dataSize, strideDelay / dataSize);
               }
            }
            status_nat_vs_opt = TI_compare_mem_2D_float(pOut.get(), pOutCn, 0.001, (double) powf(2, -10), widthOut,
                                                        numBlocks * heightOut, strideOut, dataSize);

            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_compare_mem_2DDualStride_float(
                   pOut.get(), currPrm.staticOut, 0.001, (double) powf(2, -10), widthOut, numBlocks * heightOut,
                   strideOut, widthOut * dataSize, dataSize);
            }
            else {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
            }

            currentTestFail = ((status_nat_vs_opt == TI_TEST_KERNEL_FAIL) ||
                               (status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1))
                                  ? 1
                                  : 0;
            fail            = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc,
                    "%s generated input | %s mode=%u interleave=%u in=%u out=%u N=%u maxDelay=%u "
                    "smoothing delay=%.2fms gain=%.2fms",
                    testPatternString, isDouble ? "double" : "float", currPrm.mode, currPrm.interleave,
                    currPrm.inChannels, currPrm.outChannels, currPrm.numSamples, currPrm.maxDelay,
                    (double) currPrm.smoothingTimeDelay, (double) currPrm.smoothingTimeGain);

            fprintf(fpOutputCSV,
                    "TISP_smoothedDelayMixer, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, (int) widthIn, (int) heightIn, archCycles, pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.numSamples * currPrm.inChannels, 0, 0, currentTestFail, desc);
            k0.reset();
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "inChannels=%u, outChannels=%u, numSamples=%u: buffers do not fit", currPrm.inChannels,
                    currPrm.outChannels, currPrm.numSamples);
            TI_profile_skip_test(desc);
            TI_profile_clear_run_stats();
         }
      }
   }

   fclose(fpOutputCSV);
   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_smoothedDelayMixer_d(&pProfile[0], 0); }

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
