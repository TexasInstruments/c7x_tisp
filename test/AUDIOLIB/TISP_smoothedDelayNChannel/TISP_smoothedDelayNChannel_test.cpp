// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <cmath>
#include <tisp.hpp>

#include "TISP_smoothedDelayNChannel_cn.h"
#include "TISP_smoothedDelayNChannel_idat.h"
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

using TISP::AUDIOLIB::SmoothedDelayNChannel;
using TISP::AUDIOLIB::SmoothedDelayNChannelConfig;
using TISP::AUDIOLIB::SmoothedDelayNChannelParamId;
using TISP::AUDIOLIB::SmoothedDelayNChannelTunableParams;

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_smoothedDelayNChannel_createNode(void                              *pIn,
                                                                       void                              *pDelay,
                                                                       void                              *pScratch,
                                                                       void                              *pOut,
                                                                       size_t                             widthIn,
                                                                       size_t                             heightIn,
                                                                       size_t                             widthD,
                                                                       size_t                             heightD,
                                                                       size_t                             strideIn,
                                                                       size_t                             strideDelay,
                                                                       size_t                             strideOut,
                                                                       uint8_t                            interleave,
                                                                       const SmoothedDelayNChannelConfig &config,
                                                                       void                              *pInitialDelay,
                                                                       float                              smoothingTime,
                                                                       size_t                             scratchBytes,
                                                                       TISP::ErrorCtxt                   &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, interleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut, TISP::ElementDType<T>::value, widthIn, heightIn, strideOut, interleave};
   // The delay line always holds one row per channel, whatever the data layout
   const TISP::TISP_BufDesc2D stateDesc = {pDelay, TISP::ElementDType<T>::value, widthD, heightD, strideDelay, 0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDesc, 1U};

   SmoothedDelayNChannelTunableParams<T> tunable;
   tunable.pDelay        = pInitialDelay;
   tunable.smoothingTime = smoothingTime;

   return std::make_unique<SmoothedDelayNChannel<T>>(&inputs, &outputs, &states, pScratch, scratchBytes, &config,
                                                     &tunable, "SmoothedDelayNChannel", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp>
TISP_smoothedDelayNChannel_createKernelObject(void                              *pIn,
                                              void                              *pDelay,
                                              void                              *pScratch,
                                              void                              *pOut,
                                              size_t                             widthIn,
                                              size_t                             heightIn,
                                              size_t                             widthD,
                                              size_t                             heightD,
                                              size_t                             strideIn,
                                              size_t                             strideDelay,
                                              size_t                             strideOut,
                                              uint8_t                            interleave,
                                              const SmoothedDelayNChannelConfig &config,
                                              void                              *pInitialDelay,
                                              float                              smoothingTime,
                                              size_t                             scratchBytes,
                                              uint32_t                           dataType,
                                              TISP::ErrorCtxt                   &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_smoothedDelayNChannel_createNode<float>(pIn, pDelay, pScratch, pOut, widthIn, heightIn, widthD,
                                                          heightD, strideIn, strideDelay, strideOut, interleave, config,
                                                          pInitialDelay, smoothingTime, scratchBytes, errorCtx);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      return TISP_smoothedDelayNChannel_createNode<double>(
          pIn, pDelay, pScratch, pOut, widthIn, heightIn, widthD, heightD, strideIn, strideDelay, strideOut, interleave,
          config, pInitialDelay, smoothingTime, scratchBytes, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_smoothedDelayNChannel_createKernelObject",
                                        "unsupported data type for SmoothedDelayNChannel kernel");
      return nullptr;
   }
}

// Same conversion as the node: floor(ms * fs / 1000) in double
static uint32_t TISP_smoothedDelayNChannel_msToSamples(float ms, int32_t samplingRate)
{
   return (uint32_t) floor(((double) ms * (double) samplingRate) / 1000.0);
}

static void TISP_smoothedDelayNChannel_toSamples(const TISP_smoothedDelayNChannel_testParams_t &prm,
                                                 const void                                    *pDelays,
                                                 uint32_t                                      *pSamples)
{
   for (uint32_t ch = 0; ch < prm.numChannels; ch++) {
      pSamples[ch] = (prm.delayUnit == 1U)
                         ? TISP_smoothedDelayNChannel_msToSamples(((const float *) pDelays)[ch], prm.samplingRate)
                         : ((const uint32_t *) pDelays)[ch];
   }
}

int TISP_smoothedDelayNChannel_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  fail       = 0;
   uint64_t archCycles = 0;

   TISP_smoothedDelayNChannel_testParams_t *prm;
   TISP_smoothedDelayNChannel_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_smoothedDelayNChannel");

   FILE *fpOutputCSV = fopen("TISP_smoothedDelayNChannel.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "WidthIn, HeightIn, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   for (int32_t tpi = 0; tpi < test_cases; tpi++) {
      TISP_smoothedDelayNChannel_testParams_t currPrm = prm[tpi];
      uint32_t                                testNum = currPrm.testID;

      for (uint32_t repCount = 0; repCount < currPrm.numReps; repCount++) {
         UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

         int32_t status_nat_vs_opt = TI_TEST_KERNEL_FAIL;
         int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
         int32_t currentTestFail   = 0;

         const bool   isDouble    = (currPrm.dataType == AUDIOLIB_FLOAT64);
         const size_t dataSize    = AUDIOLIB_sizeof(currPrm.dataType);
         const size_t numBlocks   = currPrm.numBlocks;
         const size_t numChannels = currPrm.numChannels;
         const size_t numSamples  = currPrm.numSamples;
         const size_t maxDelay    = (currPrm.delayUnit == 1U)
                                        ? TISP_smoothedDelayNChannel_msToSamples(currPrm.maxDelayMs, currPrm.samplingRate)
                                        : currPrm.maxDelaySamples;
         const size_t strideIn    = currPrm.strideIn;
         const size_t strideOut   = currPrm.strideOut;
         size_t       widthIn, heightIn;
         if (currPrm.interleave == 1U) {
            widthIn  = numChannels;
            heightIn = numSamples;
         }
         else {
            widthIn  = numSamples;
            heightIn = numChannels;
         }

         // The delay line always holds one row per channel
         const size_t widthD  = maxDelay + numSamples;
         const size_t heightD = numChannels;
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

         // Weight table (numSamples rounded to 4 vectors) plus, interleaved, numChannels rounded to a vector of rows
         const size_t lanes       = __C7X_VEC_SIZE_BYTES__ / dataSize;
         size_t       scratchSize = ROUND_UP(numSamples, 4U * lanes) * dataSize;
         if (currPrm.interleave == 1U) {
            scratchSize += ROUND_UP(numChannels, lanes) * numSamples * dataSize;
         }

         const size_t frameInBytes   = heightIn * strideIn;
         const size_t frameOutBytes  = heightIn * strideOut;
         const size_t packedFrame    = widthIn * heightIn * dataSize;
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
                                   (uint8_t *) currPrm.staticIn0 + n * packedFrame, widthIn, heightIn, strideIn,
                                   dataSize, testPatternString);
            }
            memset(pOut.get(), 0, outputSize);
            memset(pOutCn, 0, outputSize);
            memset(pDelayCn, 0, delaySizeBytes);

            SmoothedDelayNChannelConfig config;
            config.maxDelaySamples = currPrm.maxDelaySamples;
            config.maxDelayMs      = currPrm.maxDelayMs;
            config.delayUnit       = currPrm.delayUnit;
            config.mode            = currPrm.mode;
            config.samplingRate    = currPrm.samplingRate;

            void *pInitialDelay = currPrm.staticInitialDelay;
            void *pTargetDelay  = currPrm.staticTargetDelay;

            uint32_t bypassMode = currPrm.bypassMode;

            TI_profile_start(TI_PROFILE_KERNEL_INIT);
            TISP::ErrorCtxt                  errorCtx;
            std::unique_ptr<TISP::VirtualOp> k0 = TISP_smoothedDelayNChannel_createKernelObject(
                pIn.get(), pDelay.get(), pScratch.get(), pOut.get(), widthIn, heightIn, widthD, heightD, strideIn,
                strideDelay, strideOut, (uint8_t) currPrm.interleave, config, pInitialDelay, currPrm.smoothingTime,
                scratchSize, currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            // The run starts at the initial delays and fades to the targets from the first frame
            k0->setParams(static_cast<uint16_t>(SmoothedDelayNChannelParamId::kDelay), pTargetDelay,
                          currPrm.numChannels * sizeof(uint32_t), errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError setting delay: %s\n", errorCtx.getMessage());
               return -1;
            }

            k0->setParams(static_cast<uint16_t>(SmoothedDelayNChannelParamId::kBypass), &bypassMode,
                          sizeof(bypassMode), errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError setting bypass mode: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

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

            // Natural C: same start (initial delays, applied at once) and the same set before the first frame
            uint32_t initialSamples[TISP::AUDIOLIB::kSmoothedDelayNChannelMaxChannels];
            uint32_t targetSamples[TISP::AUDIOLIB::kSmoothedDelayNChannelMaxChannels];
            TISP_smoothedDelayNChannel_toSamples(currPrm, currPrm.staticInitialDelay, initialSamples);
            TISP_smoothedDelayNChannel_toSamples(currPrm, currPrm.staticTargetDelay, targetSamples);
            TISP_smoothedDelayNChannel_cnState cnState;
            AUDIOLIB_smoothedDelayNChannel_cn_init(&cnState, currPrm.mode, currPrm.interleave, currPrm.numChannels,
                                                   currPrm.numSamples, (uint32_t) maxDelay, currPrm.samplingRate,
                                                   strideDelay / dataSize);
            AUDIOLIB_smoothedDelayNChannel_cn_set(&cnState, initialSamples, 0.0f);
            AUDIOLIB_smoothedDelayNChannel_cn_set(&cnState, targetSamples, currPrm.smoothingTime);
            for (size_t n = 0; n < numBlocks; n++) {
               if (bypassMode != 0U) {
                  // bypass copies the input to the output, leaving the delay unapplied
                  uint8_t *pSrcCn = (uint8_t *) pIn.get() + n * heightIn * strideIn;
                  uint8_t *pDstCn = (uint8_t *) pOutCn + n * heightIn * strideOut;
                  for (size_t i = 0; i < heightIn; i++) {
                     memcpy(&pDstCn[i * strideOut], &pSrcCn[i * strideIn], widthIn * dataSize);
                  }
               }
               else {
                  if (isDouble) {
                     AUDIOLIB_smoothedDelayNChannel_cn<double>(pIn.get() + n * frameInBytes, pDelayCn,
                                                               pOutCn + n * frameOutBytes, &cnState,
                                                               strideIn / dataSize, strideOut / dataSize,
                                                               strideDelay / dataSize);
                  }
                  else {
                     AUDIOLIB_smoothedDelayNChannel_cn<float>(pIn.get() + n * frameInBytes, pDelayCn,
                                                              pOutCn + n * frameOutBytes, &cnState,
                                                              strideIn / dataSize, strideOut / dataSize,
                                                              strideDelay / dataSize);
                  }
               }
            }
            status_nat_vs_opt = TI_compare_mem_2D_float(pOut.get(), pOutCn, 0.001, (double) powf(2, -10), widthIn,
                                                        numBlocks * heightIn, strideOut, dataSize);

            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_compare_mem_2DDualStride_float(
                   pOut.get(), currPrm.staticOut, 0.001, (double) powf(2, -10), widthIn, numBlocks * heightIn,
                   strideOut, widthIn * dataSize, dataSize);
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
                    "%s generated input | %s mode=%u interleave=%u ch=%u N=%u maxDelay=%u unit=%s bypass=%u "
                    "smoothing=%.2fms",
                    testPatternString, isDouble ? "double" : "float", currPrm.mode, currPrm.interleave,
                    currPrm.numChannels, currPrm.numSamples, (uint32_t) maxDelay, (currPrm.delayUnit == 1U) ? "ms" : "smp",
                    currPrm.bypassMode, (double) currPrm.smoothingTime);

            fprintf(fpOutputCSV,
                    "TISP_smoothedDelayNChannel, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, (int) widthIn, (int) heightIn, archCycles, pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.numSamples * currPrm.numChannels, 0, 0, currentTestFail, desc);
            k0.reset();
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "numChannels=%u, numSamples=%u: buffers do not fit", currPrm.numChannels, currPrm.numSamples);
            TI_profile_skip_test(desc);
            TI_profile_clear_run_stats();
         }
      }
   }

   fclose(fpOutputCSV);
   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_smoothedDelayNChannel_d(&pProfile[0], 0); }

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
