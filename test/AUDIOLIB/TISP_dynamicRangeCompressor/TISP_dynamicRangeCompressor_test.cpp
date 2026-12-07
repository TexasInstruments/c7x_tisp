// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

#include <algorithm>
#include <cmath>

#include "TISP_node_factory.hpp"

// include test data for this kernel
#include "TISP_dynamicRangeCompressor_cn.h"
#include "TISP_dynamicRangeCompressor_idat.h"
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

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

float     rmsCoefficient, attackCoefficient, releaseCoefficient, thresholdDb, slope, kneeDb, halfKnee, kneeScale;
float     makeupDb;
uint32_t  linkMode, bypassMode;
float    *rmsLevel  = nullptr;
float    *gainDb    = nullptr;
float    *gainPrev  = nullptr;
float    *delayLine = nullptr;
float    *getRmsCoefficient() { return &rmsCoefficient; }
float    *getAttackCoefficient() { return &attackCoefficient; }
float    *getReleaseCoefficient() { return &releaseCoefficient; }
float    *getThresholdDb() { return &thresholdDb; }
float    *getSlope() { return &slope; }
float    *getKneeDb() { return &kneeDb; }
float    *getHalfKnee() { return &halfKnee; }
float    *getKneeScale() { return &kneeScale; }
float    *getMakeupDb() { return &makeupDb; }
uint32_t *getLinkMode() { return &linkMode; }
uint32_t *getBypassMode() { return &bypassMode; }
float    *getRmsLevel() { return rmsLevel; }
float    *getGainDb() { return gainDb; }
float    *getGainPrev() { return gainPrev; }
float    *getDelayLine() { return delayLine; }

template <typename T>
std::unique_ptr<TISP::VirtualOp>
TISP_dynamicRangeCompressor_createNode(void                                           *pIn,
                                       void                                           *pOut,
                                       void                                           *pState,
                                       void                                           *pScratch,
                                       size_t                                          strideIn,
                                       size_t                                          strideOut,
                                       size_t                                          strideState,
                                       size_t                                          scratchBytes,
                                       const TISP_dynamicRangeCompressor_testParams_t &prm,
                                       TISP::ErrorCtxt                                &errorCtx)
{
   // state 0: the delay line, one ring of strideState bytes (calcDelayLinePitch) per channel, starting at the first
   // multiple of strideState in pState; state 1: the channel state, 3 rows of calcChannelStateWidth(heightIn) for kRms,
   // 2 otherwise, after it
   const uint32_t rmsDetector = static_cast<uint32_t>(TISP::AUDIOLIB::DynamicRangeCompressorLevelDetector::kRms);
   const size_t   numRows     = (prm.levelDetector == rmsDetector) ? 3U : 2U;
   const size_t   stateWidth  = TISP::AUDIOLIB::DynamicRangeCompressor<T>::calcChannelStateWidth(prm.heightIn);
   // prm holds B samples (widthIn) and C channels (heightIn); interleaved buffers have B rows of C
   const size_t               widthIn      = (prm.isInterleave == 1U) ? prm.heightIn : prm.widthIn;
   const size_t               heightIn     = (prm.isInterleave == 1U) ? prm.widthIn : prm.heightIn;
   const uint8_t              isInterleave = static_cast<uint8_t>(prm.isInterleave);
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, isInterleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut,        TISP::ElementDType<T>::value, widthIn, heightIn, strideOut,
                                         isInterleave};
   uint8_t *pDelay = static_cast<uint8_t *>(pState) +
                     ((strideState - (reinterpret_cast<uintptr_t>(pState) % strideState)) % strideState);
   const TISP::TISP_BufDesc2D stateDesc = {pDelay,       TISP::ElementDType<T>::value, strideState / sizeof(T),
                                           prm.heightIn, strideState,                  0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   uint8_t                   *pChannelState     = pDelay + (prm.heightIn * strideState);
   const TISP::TISP_BufDesc2D channelStateDesc  = {pChannelState,         TISP::ElementDType<T>::value, stateWidth,
                                                   numRows,               stateWidth * sizeof(T),       0U};
   const TISP::TISP_BufDesc2D   stateDescs[2] = {stateDesc, channelStateDesc};
   const TISP::TISP_BufDescList states        = {stateDescs, 2U};

   TISP::AUDIOLIB::DynamicRangeCompressorConfig config;
   config.samplingRate     = prm.samplingRate;
   config.levelDetector    = prm.levelDetector;
   config.rmsTime          = prm.rmsTime;
   config.lookaheadSamples = prm.lookaheadSamples;

   TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<T> defaultParams;
   defaultParams.thresholdDb = prm.thresholdDb;
   defaultParams.ratio       = prm.ratio;
   defaultParams.kneeDb      = prm.kneeDb;
   defaultParams.attackTime  = prm.attackTime;
   defaultParams.releaseTime = prm.releaseTime;
   defaultParams.makeupDb    = prm.makeupDb;
   defaultParams.linkMode    = prm.linkMode;
   defaultParams.bypassMode  = 0U;

   return std::make_unique<TISP::AUDIOLIB::DynamicRangeCompressor<T>>(&inputs, &outputs, &states, pScratch,
                                                                      scratchBytes, &config, &defaultParams,
                                                                      "DynamicRangeCompressor", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp>
TISP_dynamicRangeCompressor_createKernelObject(void                                           *pIn,
                                               void                                           *pOut,
                                               void                                           *pState,
                                               void                                           *pScratch,
                                               size_t                                          strideIn,
                                               size_t                                          strideOut,
                                               size_t                                          strideState,
                                               size_t                                          scratchBytes,
                                               const TISP_dynamicRangeCompressor_testParams_t &prm,
                                               TISP::ErrorCtxt                                &errorCtx)
{
   if (prm.dataType == AUDIOLIB_FLOAT32) {
      return TISP_dynamicRangeCompressor_createNode<float>(pIn, pOut, pState, pScratch, strideIn, strideOut,
                                                           strideState, scratchBytes, prm, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_dynamicRangeCompressor_createKernelObject",
                                        "unsupported data type for DynamicRangeCompressor kernel");
      return nullptr;
   }
}

/* Applies the parameter changes scheduled before block n (0-based): nextThresholdDb, nextRatio and nextLinkMode at
 * changeFrame (one setParams per parameter), bypass on at bypassFrame and off at unbypassFrame (the frames are 1-based,
 * 0 means never). The levels, the gain and the delay line are kept; switching bypass on clears them. Returns
 * false if setParams failed. */
static bool TISP_dynamicRangeCompressor_applyFrameParams(TISP::VirtualOp                                *k0,
                                                         const TISP_dynamicRangeCompressor_testParams_t &prm,
                                                         size_t                                          n,
                                                         TISP::ErrorCtxt                                &errorCtx)
{
   if ((prm.changeFrame != 0U) && (n == (size_t) (prm.changeFrame - 1U))) {
      float    nextThreshold = prm.nextThresholdDb;
      float    nextRatio     = prm.nextRatio;
      uint32_t nextLink      = prm.nextLinkMode;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kThresholdDb), &nextThreshold,
                    sizeof(nextThreshold), errorCtx);
      if (errorCtx.isSuccess()) {
         k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kRatio), &nextRatio,
                       sizeof(nextRatio), errorCtx);
      }
      if (errorCtx.isSuccess()) {
         k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kLinkMode), &nextLink,
                       sizeof(nextLink), errorCtx);
      }
   }
   if (errorCtx.isSuccess() && (prm.bypassFrame != 0U) && (n == (size_t) (prm.bypassFrame - 1U))) {
      uint32_t bypass = 1U;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kBypass), &bypass,
                    sizeof(bypass), errorCtx);
   }
   if (errorCtx.isSuccess() && (prm.unbypassFrame != 0U) && (n == (size_t) (prm.unbypassFrame - 1U))) {
      uint32_t bypass = 0U;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kBypass), &bypass,
                    sizeof(bypass), errorCtx);
   }
   if (!errorCtx.isSuccess()) {
      printf("\nError setting parameters before block %zu: %s\n", n, errorCtx.getMessage());
   }
   return errorCtx.isSuccess();
}

/* getParams with a null value must fail but still report the size it needs, and NaN tunables must be rejected without
 * changing the node's params. Returns true on the expected behaviour. */
static bool TISP_dynamicRangeCompressor_checkParamApi(TISP::VirtualOp *k0)
{
   TISP::ErrorCtxt                               errorCtx;
   TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float> before;
   size_t                                        size = sizeof(before);

   const uint16_t kThresholdDb = static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kThresholdDb);
   const uint16_t kLinkMode    = static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kLinkMode);
   const uint16_t kAll         = static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kAll);
   k0->getParams(kAll, &before, &size, errorCtx);
   errorCtx.reset();

   size          = 0U;
   bool sizePass = !k0->getParams(kThresholdDb, nullptr, &size, errorCtx) && (size == sizeof(float));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kAll, nullptr, &size, errorCtx) &&
              (size == sizeof(TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float>));
   errorCtx.reset();
   if (!sizePass) {
      printf("\ngetParams with a null value did not report the required size\n");
   }

   // every float tunable (kThresholdDb .. kMakeupDb) on its own, then inside kAll
   bool  nanPass = true;
   float notANum = NAN;
   for (uint16_t paramId = kThresholdDb; paramId < kLinkMode; paramId++) {
      nanPass = nanPass && !k0->setParams(paramId, &notANum, sizeof(notANum), errorCtx);
      errorCtx.reset();
   }
   TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float> params;
   size = sizeof(params);
   k0->getParams(kAll, &params, &size, errorCtx);
   params.ratio = NAN;
   nanPass          = nanPass && errorCtx.isSuccess() && !k0->setParams(kAll, &params, sizeof(params), errorCtx);
   errorCtx.reset();

   TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float> readBack;
   size = sizeof(readBack);
   k0->getParams(kAll, &readBack, &size, errorCtx);
   nanPass = nanPass && errorCtx.isSuccess() && (memcmp(&readBack, &before, sizeof(before)) == 0);
   if (!nanPass) {
      printf("\nNaN params were accepted, or the params changed\n");
   }
   return sizePass && nanPass;
}

/* Runs a second node over the same frames with the output buffer equal to the input buffer (a copy of the input); its
 * output must equal the out-of-place output pOut bit for bit. Needs strideIn == strideOut. Returns true on the expected
 * behaviour. */
static bool TISP_dynamicRangeCompressor_checkInPlace(UnitTestHeap                      &heap,
                                        const uint8_t                     *pIn,
                                        const uint8_t                     *pOut,
                                        size_t                             blockBytes,
                                        size_t                             strideIn,
                                        size_t                             strideState,
                                        size_t                             stateSize,
                                        size_t                             scratchSize,
                                        const TISP_dynamicRangeCompressor_testParams_t &prm)
{
   bool   pass     = false;
   size_t numBytes = prm.numBlocks * blockBytes;
   auto   pInOut   = heap.allocate64ByteAligned<uint8_t>(numBytes);
   auto   pState   = heap.allocate64ByteAligned<uint8_t>(stateSize);
   auto   pScratch = heap.allocate64ByteAligned<uint8_t>(scratchSize);

   if (pInOut.get() && pState.get() && pScratch.get()) {
      memcpy(pInOut.get(), pIn, numBytes);
      TISP::ErrorCtxt errorCtx;
      auto k1 = TISP_dynamicRangeCompressor_createKernelObject(pInOut.get(), pInOut.get(), pState.get(), pScratch.get(), strideIn,
                                                  strideIn, strideState, scratchSize, prm, errorCtx);
      pass    = errorCtx.isSuccess();
      for (size_t n = 0; pass && (n < prm.numBlocks); n++) {
         TISP::SetAddr_t kAddr;
         kAddr.src[0] = pInOut.get() + n * blockBytes;
         kAddr.dst[0] = pInOut.get() + n * blockBytes;
         k1->setAddr(kAddr, TISP::kAddrModeInOut);
         pass = TISP_dynamicRangeCompressor_applyFrameParams(k1.get(), prm, n, errorCtx);
         k1->exec();
      }
      const size_t rows = (prm.isInterleave == 1U) ? prm.widthIn : prm.heightIn;
      const size_t cols = (prm.isInterleave == 1U) ? prm.heightIn : prm.widthIn;
      for (size_t row = 0; pass && (row < prm.numBlocks * rows); row++) {
         pass = (memcmp(pInOut.get() + row * strideIn, pOut + row * strideIn, cols * sizeof(float)) == 0);
      }
      if (!errorCtx.isSuccess()) {
         printf("\nError in the in-place node: %s\n", errorCtx.getMessage());
      }
   }

   if (!pass) {
      printf("\nThe in-place output differs from the out-of-place output, or the in-place node failed\n");
   }
   return pass;
}

/* Runs a planar node on the audio of an interleaved case (channels as rows, unpadded) with the same frame parameters;
 * its output, transposed, must equal the interleaved output pOut bit for bit, since the same kernels compute it in the
 * same order. strideIn and strideOut are the interleaved row pitches in bytes. Returns true on the expected behaviour.
 */
static bool TISP_dynamicRangeCompressor_checkPlanarMatch(UnitTestHeap                                   &heap,
                                                         const uint8_t                                  *pIn,
                                                         const uint8_t                                  *pOut,
                                                         size_t                                          strideIn,
                                                         size_t                                          strideOut,
                                                         size_t                                          strideState,
                                                         size_t                                          stateSize,
                                                         const TISP_dynamicRangeCompressor_testParams_t &prm)
{
   TISP_dynamicRangeCompressor_testParams_t planarPrm = prm;
   planarPrm.isInterleave                             = 0U;
   const size_t numSamples                            = prm.widthIn;
   const size_t numChannels                           = prm.heightIn;
   const size_t planarStride                          = numSamples * sizeof(float);
   const size_t planarBlock                           = numChannels * planarStride;
   const size_t scratchBytes =
       TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(numChannels, numSamples, 0U);
   bool pass       = false;
   auto pPlanarIn  = heap.allocate64ByteAligned<uint8_t>(prm.numBlocks * planarBlock);
   auto pPlanarOut = heap.allocate64ByteAligned<uint8_t>(prm.numBlocks * planarBlock);
   auto pState     = heap.allocate64ByteAligned<uint8_t>(stateSize);
   auto pScratch   = heap.allocate64ByteAligned<uint8_t>(scratchBytes);

   if (pPlanarIn.get() && pPlanarOut.get() && pState.get() && pScratch.get()) {
      for (size_t n = 0; n < prm.numBlocks; n++) {
         for (size_t ch = 0; ch < numChannels; ch++) {
            for (size_t k = 0; k < numSamples; k++) {
               memcpy(pPlanarIn.get() + (n * planarBlock) + (ch * planarStride) + (k * sizeof(float)),
                      pIn + (((n * numSamples) + k) * strideIn) + (ch * sizeof(float)), sizeof(float));
            }
         }
      }
      TISP::ErrorCtxt errorCtx;
      auto kPlanar = TISP_dynamicRangeCompressor_createKernelObject(pPlanarIn.get(), pPlanarOut.get(), pState.get(),
                                                                    pScratch.get(), planarStride, planarStride,
                                                                    strideState, scratchBytes, planarPrm, errorCtx);
      pass         = errorCtx.isSuccess();
      for (size_t n = 0; pass && (n < prm.numBlocks); n++) {
         TISP::SetAddr_t kAddr;
         kAddr.src[0] = pPlanarIn.get() + n * planarBlock;
         kAddr.dst[0] = pPlanarOut.get() + n * planarBlock;
         kPlanar->setAddr(kAddr, TISP::kAddrModeInOut);
         pass = TISP_dynamicRangeCompressor_applyFrameParams(kPlanar.get(), planarPrm, n, errorCtx);
         kPlanar->exec();
      }
      for (size_t n = 0; pass && (n < prm.numBlocks); n++) {
         for (size_t ch = 0; pass && (ch < numChannels); ch++) {
            for (size_t k = 0; pass && (k < numSamples); k++) {
               pass = (memcmp(pPlanarOut.get() + (n * planarBlock) + (ch * planarStride) + (k * sizeof(float)),
                              pOut + (((n * numSamples) + k) * strideOut) + (ch * sizeof(float)), sizeof(float)) == 0);
            }
         }
      }
      if (!errorCtx.isSuccess()) {
         printf("\nError in the planar node: %s\n", errorCtx.getMessage());
      }
   }

   if (!pass) {
      printf("\nThe interleaved output differs from the planar node's output on the same audio\n");
   }
   return pass;
}

/* Restores the case's initial tunable parameters, clears the node with cleanInternalBuffers() and runs the same frames
 * again into a second output buffer; the output must equal the first run pOut bit for bit, as from a fresh node.
 * Returns true on the expected behaviour. */
static bool TISP_dynamicRangeCompressor_checkCleanInternalBuffers(UnitTestHeap                                   &heap,
                                                                  TISP::VirtualOp                                *k0,
                                                                  uint8_t                                        *pIn,
                                                                  const uint8_t                                  *pOut,
                                                                  size_t                                          inBlockBytes,
                                                                  size_t                                          outBlockBytes,
                                                                  const TISP_dynamicRangeCompressor_testParams_t &prm)
{
   bool pass  = false;
   auto pOut2 = heap.allocate64ByteAligned<uint8_t>(prm.numBlocks * outBlockBytes);

   if (pOut2.get()) {
      TISP::ErrorCtxt                                            errorCtx;
      TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float> params;
      params.thresholdDb = prm.thresholdDb;
      params.ratio       = prm.ratio;
      params.kneeDb      = prm.kneeDb;
      params.attackTime  = prm.attackTime;
      params.releaseTime = prm.releaseTime;
      params.makeupDb    = prm.makeupDb;
      params.linkMode    = prm.linkMode;
      params.bypassMode  = 0U;
      pass = k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::DynamicRangeCompressorParamId::kAll), &params,
                           sizeof(params), errorCtx);
      k0->cleanInternalBuffers();
      for (size_t n = 0; pass && (n < prm.numBlocks); n++) {
         TISP::SetAddr_t kAddr;
         kAddr.src[0] = pIn + n * inBlockBytes;
         kAddr.dst[0] = pOut2.get() + n * outBlockBytes;
         k0->setAddr(kAddr, TISP::kAddrModeInOut);
         pass = TISP_dynamicRangeCompressor_applyFrameParams(k0, prm, n, errorCtx);
         k0->exec();
      }
      const size_t rows = (prm.isInterleave == 1U) ? prm.widthIn : prm.heightIn;
      const size_t cols = (prm.isInterleave == 1U) ? prm.heightIn : prm.widthIn;
      for (size_t row = 0; pass && (row < prm.numBlocks * rows); row++) {
         pass = (memcmp(pOut2.get() + row * prm.strideOutElements, pOut + row * prm.strideOutElements,
                        cols * sizeof(float)) == 0);
      }
   }

   if (!pass) {
      printf("\nThe output after cleanInternalBuffers() differs from the first run\n");
   }
   return pass;
}

/* Test parameters of the self-contained checks below: 2 channels of 32 samples at 48 kHz, lookahead 32, fast times */
static TISP_dynamicRangeCompressor_testParams_t TISP_dynamicRangeCompressor_checkParams(uint32_t levelDetector,
                                                                                        uint32_t linkMode)
{
   TISP_dynamicRangeCompressor_testParams_t prm;
   memset(&prm, 0, sizeof(prm));
   prm.widthIn           = 32U;
   prm.heightIn          = 2U;
   prm.samplingRate      = 48000;
   prm.levelDetector     = levelDetector;
   prm.rmsTime           = 0.001f;
   prm.lookaheadSamples  = 32U;
   prm.thresholdDb       = -20.0f;
   prm.ratio             = 4.0f;
   prm.kneeDb            = 0.0f;
   prm.attackTime        = 0.001f;
   prm.releaseTime       = 0.001f;
   prm.makeupDb          = 0.0f;
   prm.linkMode          = linkMode;
   prm.strideInElements  = (int32_t) (prm.widthIn * sizeof(float));
   prm.strideOutElements = (int32_t) (prm.widthIn * sizeof(float));
   prm.dataType          = AUDIOLIB_FLOAT32;
   prm.numBlocks         = 300U;
   return prm;
}

/* Constructs nodes with one invalid argument each (null pointers, a short scratch, a lookahead shorter than the frame
 * or longer than samplingRate, a delay line of the wrong pitch, misaligned or with too few rows, one state only, too
 * few channel state rows for kRms, channel state rows narrower than calcChannelStateWidth, an interleaved input with a
 * planar output, a mismatched output, out-of-range or NaN config and tunable values, isInterleave 2); every one must
 * fail, and the unchanged arguments must succeed. Returns true on the expected behaviour. */
static bool TISP_dynamicRangeCompressor_checkConstructorErrors(UnitTestHeap &heap)
{
   const TISP_dynamicRangeCompressor_testParams_t prm = TISP_dynamicRangeCompressor_checkParams(2U, 0U);
   const size_t pitch        = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcDelayLinePitch(prm.lookaheadSamples,
                                                                                                  prm.widthIn);
   const size_t scratchBytes =
       TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(prm.heightIn, prm.widthIn, 0U);
   const size_t stateWidth   = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcChannelStateWidth(prm.heightIn);
   const size_t frameBytes   = prm.heightIn * prm.widthIn * sizeof(float);
   auto         pIn          = heap.allocate64ByteAligned<uint8_t>(frameBytes);
   auto         pOut         = heap.allocate64ByteAligned<uint8_t>(frameBytes);
   auto         pState       = heap.allocate64ByteAligned<uint8_t>(((prm.heightIn + 1U) * pitch) +
                                                                   (3U * stateWidth * sizeof(float)));
   auto         pScratch     = heap.allocate64ByteAligned<uint8_t>(scratchBytes);
   bool         pass         = (pIn.get() != nullptr) && (pOut.get() != nullptr) && (pState.get() != nullptr) &&
                               (pScratch.get() != nullptr);
   const int numCases = 23;

   for (int i = 0; pass && (i < numCases); i++) {
      uint8_t *pDelay = pState.get() + ((pitch - (reinterpret_cast<uintptr_t>(pState.get()) % pitch)) % pitch);
      TISP::TISP_BufDesc2D inDesc  = {pIn.get(), TISP::ElementDType<float>::value, prm.widthIn, prm.heightIn,
                                      prm.widthIn * sizeof(float), 0U};
      TISP::TISP_BufDesc2D outDesc = {pOut.get(), TISP::ElementDType<float>::value, prm.widthIn, prm.heightIn,
                                      prm.widthIn * sizeof(float), 0U};
      TISP::TISP_BufDesc2D stateDescs[2] = {
          {pDelay, TISP::ElementDType<float>::value, pitch / sizeof(float), prm.heightIn, pitch, 0U},
          {pDelay + (prm.heightIn * pitch), TISP::ElementDType<float>::value, stateWidth, 3U,
           stateWidth * sizeof(float), 0U}};
      TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
      TISP::TISP_BufDescList outputs = {&outDesc, 1U};
      TISP::TISP_BufDescList states  = {stateDescs, 2U};
      TISP::AUDIOLIB::DynamicRangeCompressorConfig config;
      config.samplingRate     = prm.samplingRate;
      config.levelDetector    = prm.levelDetector;
      config.rmsTime          = prm.rmsTime;
      config.lookaheadSamples = prm.lookaheadSamples;
      TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float>  params;
      const TISP::TISP_BufDescList                               *pInputs  = &inputs;
      const TISP::AUDIOLIB::DynamicRangeCompressorConfig         *pConfig  = &config;
      const TISP::AUDIOLIB::DynamicRangeCompressorTunableParams<float> *pParams = &params;
      void                                                       *pScr     = pScratch.get();
      size_t                                                      scrBytes = scratchBytes;

      switch (i) {
      case 1: pInputs = nullptr; break;
      case 2: pConfig = nullptr; break;
      case 3: pParams = nullptr; break;
      case 4: pScr = nullptr; break;
      case 5: scrBytes = scratchBytes - 1U; break;
      case 6: config.lookaheadSamples = prm.widthIn - 1U; break; // shorter than the frame
      case 7: config.samplingRate = 16; break;                   // lookahead longer than samplingRate
      case 8: stateDescs[0].pitchBytes = pitch / 2U; break;
      case 9: stateDescs[0].pBuf = pDelay + 64; break;           // not aligned to the pitch
      case 10: stateDescs[0].height = prm.heightIn - 1U; break;
      case 11: states.numBufs = 1U; break;
      case 12: stateDescs[1].height = 2U; break;                 // kRms needs 3 rows
      case 13:
         inDesc.isInterleave = 1U;
         break; // output 0 layout must match input 0
      case 14: outDesc.height = prm.heightIn - 1U; break;
      case 15: inDesc.height = 0U; outDesc.height = 0U; break;
      case 16: config.samplingRate = 0; break;
      case 17: config.levelDetector = 3U; break;
      case 18: config.rmsTime = NAN; break;
      case 19: params.thresholdDb = NAN; break;
      case 20: params.ratio = 0.5f; break;
      case 21: stateDescs[1].width = prm.heightIn; break;    // narrower than calcChannelStateWidth
      case 22:
         inDesc.isInterleave  = 2U;
         outDesc.isInterleave = 2U;
         break;
      default: break;
      }

      TISP::ErrorCtxt errorCtx;
      TISP::AUDIOLIB::DynamicRangeCompressor<float> node(pInputs, &outputs, &states, pScr, scrBytes, pConfig, pParams,
                                                         "DynamicRangeCompressor", 0, errorCtx);
      pass = (i == 0) ? errorCtx.isSuccess() : !errorCtx.isSuccess();
      if (!pass) {
         printf("\nConstructor check %d: expected %s, got \"%s\"\n", i, (i == 0) ? "success" : "an error",
                errorCtx.getMessage());
      }
   }
   return pass;
}

/* Feeds a node frames with NaN samples (frame 20) and with samples of 3e38, whose energy overflows to Inf (frame 40),
 * on channel 0, otherwise the clean audio that a second node gets alone. Once the bad samples have left the delay line
 * every output sample must be finite, and the last 10 frames must equal the clean node's within 1e-4 of its peak: the
 * levels and the gain recover. Every level detector, linked and per channel. Returns true on the expected behaviour. */
static bool TISP_dynamicRangeCompressor_checkBadLevelRecovery(UnitTestHeap &heap)
{
   bool pass = true;

   for (uint32_t run = 0; pass && (run < 6U); run++) {
      const TISP_dynamicRangeCompressor_testParams_t prm = TISP_dynamicRangeCompressor_checkParams(run / 2U, run % 2U);
      const size_t frameElems = prm.heightIn * prm.widthIn;
      const size_t pitch  = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcDelayLinePitch(prm.lookaheadSamples,
                                                                                              prm.widthIn);
      const size_t stateBytes   = ((prm.heightIn + 1U) * pitch) +
                                  (3U * TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcChannelStateWidth(prm.heightIn) *
                                   sizeof(float));
      const size_t scratchBytes =
          TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(prm.heightIn, prm.widthIn, 0U);
      auto         pClean       = heap.allocate64ByteAligned<float>(prm.numBlocks * frameElems);
      auto         pBad         = heap.allocate64ByteAligned<float>(prm.numBlocks * frameElems);
      auto         pOutClean    = heap.allocate64ByteAligned<float>(prm.numBlocks * frameElems);
      auto         pOutBad      = heap.allocate64ByteAligned<float>(prm.numBlocks * frameElems);
      auto         pStateClean  = heap.allocate64ByteAligned<uint8_t>(stateBytes);
      auto         pStateBad    = heap.allocate64ByteAligned<uint8_t>(stateBytes);
      auto         pScratch     = heap.allocate64ByteAligned<uint8_t>(scratchBytes);
      if (!pClean.get() || !pBad.get() || !pOutClean.get() || !pOutBad.get() || !pStateClean.get() ||
          !pStateBad.get() || !pScratch.get()) {
         printf("\nNo memory for the bad-level check\n");
         return false;
      }

      // a 1 kHz tone, amplitude 0.5 on channel 0 and 0.25 on channel 1 (about -9 and -15 dB, above the threshold)
      for (size_t n = 0; n < prm.numBlocks; n++) {
         for (size_t ch = 0; ch < prm.heightIn; ch++) {
            for (size_t k = 0; k < prm.widthIn; k++) {
               const double t = (double) (n * prm.widthIn + k) / (double) prm.samplingRate;
               const size_t i = (n * frameElems) + (ch * prm.widthIn) + k;
               pClean.get()[i] = (float) ((0.5 / (double) (ch + 1U)) * sin(2.0 * 3.14159265358979 * 1000.0 * t));
               pBad.get()[i]   = pClean.get()[i];
            }
         }
      }
      pBad.get()[(20U * frameElems) + 3U]  = NAN;
      pBad.get()[(20U * frameElems) + 17U] = -NAN;
      for (size_t k = 0; k < prm.widthIn; k++) {
         pBad.get()[(40U * frameElems) + k] = ((k % 2U) == 0U) ? 3e38f : -3e38f;
      }

      TISP::ErrorCtxt errorCtx;
      auto kClean = TISP_dynamicRangeCompressor_createKernelObject(pClean.get(), pOutClean.get(), pStateClean.get(),
                                                                   pScratch.get(), prm.strideInElements,
                                                                   prm.strideOutElements, pitch, scratchBytes, prm,
                                                                   errorCtx);
      auto kBad   = TISP_dynamicRangeCompressor_createKernelObject(pBad.get(), pOutBad.get(), pStateBad.get(),
                                                                   pScratch.get(), prm.strideInElements,
                                                                   prm.strideOutElements, pitch, scratchBytes, prm,
                                                                   errorCtx);
      pass = errorCtx.isSuccess();
      for (size_t n = 0; pass && (n < prm.numBlocks); n++) {
         TISP::SetAddr_t kAddr;
         kAddr.src[0] = pClean.get() + n * frameElems;
         kAddr.dst[0] = pOutClean.get() + n * frameElems;
         kClean->setAddr(kAddr, TISP::kAddrModeInOut);
         kClean->exec();
         kAddr.src[0] = pBad.get() + n * frameElems;
         kAddr.dst[0] = pOutBad.get() + n * frameElems;
         kBad->setAddr(kAddr, TISP::kAddrModeInOut);
         kBad->exec();
      }

      // frame 40's samples leave the delay line in output frame 41
      float peak = 0.0f;
      for (size_t i = 42U * frameElems; i < prm.numBlocks * frameElems; i++) {
         pass = pass && std::isfinite(pOutBad.get()[i]);
         peak = std::max(peak, std::fabs(pOutClean.get()[i]));
      }
      for (size_t i = (prm.numBlocks - 10U) * frameElems; pass && (i < prm.numBlocks * frameElems); i++) {
         pass = (std::fabs(pOutBad.get()[i] - pOutClean.get()[i]) <= (1e-4f * peak));
      }
      if (!pass) {
         printf("\nBad-level check (levelDetector %u, linkMode %u): the output did not recover\n", prm.levelDetector,
                prm.linkMode);
      }
   }
   return pass;
}

/* For 1 .. 64 channels and frames of 1, 5, 32 and 256 samples, the AUDIOLIB_delayNChannelGain part of calcScratchSize
 * (what is left after the three rows and the planar copy) must hold the getScratchSize of an interleaved circular
 * kernel of that shape. Returns true on the expected behaviour. */
static bool TISP_dynamicRangeCompressor_checkInterleaveScratch(UnitTestHeap &heap)
{
   const size_t                        numSamplesList[4] = {1U, 5U, 32U, 256U};
   AUDIOLIB_delayNChannelGain_InitArgs initArgs;
   memset(&initArgs, 0, sizeof(initArgs));
   initArgs.funcStyle  = AUDIOLIB_FUNCTION_OPTIMIZED;
   initArgs.interleave = 1U;
   initArgs.mode       = AUDIOLIB_DELAYNCHANNELGAIN_MODE_CIRCULAR;
   initArgs.numSamples = 256U;
   auto pHandle        = heap.allocate64ByteAligned<uint8_t>(AUDIOLIB_delayNChannelGain_getHandleSize(&initArgs));
   bool pass           = (pHandle.get() != nullptr);

   for (size_t numChannels = 1U; pass && (numChannels <= 64U); numChannels++) {
      for (size_t i = 0; pass && (i < 4U); i++) {
         const size_t numSamples = numSamplesList[i];
         const size_t pitch      = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcDelayLinePitch(
                  static_cast<uint32_t>(numSamples), numSamples);
         initArgs.numSamples = static_cast<uint32_t>(numSamples);
         for (size_t ch = 0; ch < numChannels; ch++) {
            initArgs.delaySize[ch] = static_cast<uint32_t>(numSamples);
         }
         AUDIOLIB_bufParams2D_t bufParamsIn    = {AUDIOLIB_FLOAT32, static_cast<uint32_t>(numChannels),
                                                  static_cast<uint32_t>(numSamples),
                                                  static_cast<int32_t>(numChannels * sizeof(float))};
         AUDIOLIB_bufParams2D_t bufParamsDelay = {AUDIOLIB_FLOAT32, static_cast<uint32_t>(pitch / sizeof(float)),
                                                  static_cast<uint32_t>(numChannels), static_cast<int32_t>(pitch)};
         const AUDIOLIB_STATUS  status =
             AUDIOLIB_delayNChannelGain_init(pHandle.get(), &bufParamsIn, &bufParamsDelay, &bufParamsIn, &initArgs);
         const size_t planarBytes =
             numChannels * ((((numSamples * sizeof(float)) + TISP_SE_SA_ALIGN_BYTES) - 1U) / TISP_SE_SA_ALIGN_BYTES) *
             TISP_SE_SA_ALIGN_BYTES;
         const size_t kernelPart =
             TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(numChannels, numSamples, 1U) -
             TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(numChannels, numSamples, 0U) - planarBytes;
         const int32_t kernelBytes = AUDIOLIB_delayNChannelGain_getScratchSize(pHandle.get());
         pass = (status == AUDIOLIB_SUCCESS) && (kernelBytes >= 0) && (static_cast<size_t>(kernelBytes) <= kernelPart);
         if (!pass) {
            printf("\nInterleave scratch check: %zu channels x %zu samples, kernel status %d needs %d bytes, the node "
                   "gives %zu\n",
                   numChannels, numSamples, (int) status, (int) kernelBytes, kernelPart);
         }
      }
   }
   return pass;
}

int TISP_dynamicRangeCompressor_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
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

   TISP_dynamicRangeCompressor_testParams_t *prm;
   TISP_dynamicRangeCompressor_testParams_t  currPrm;
   TISP_dynamicRangeCompressor_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_dynamicRangeCompressor");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_dynamicRangeCompressor.csv", "w");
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

         currentTestFail           = 0;
         size_t   dataSize         = AUDIOLIB_sizeof(currPrm.dataType);
         size_t   strideIn         = currPrm.strideInElements;
         size_t   strideOut        = currPrm.strideOutElements;
         size_t   numBlocks        = currPrm.numBlocks;
         size_t   isInterleave     = currPrm.isInterleave;
         size_t   numSamples       = currPrm.widthIn;
         size_t   numChannels      = currPrm.heightIn;
         size_t   widthIn          = currPrm.widthIn;
         size_t   heightIn         = currPrm.heightIn;
         int32_t  samplingRate     = currPrm.samplingRate;
         uint32_t levelDetector    = currPrm.levelDetector;
         uint32_t lookaheadSamples = currPrm.lookaheadSamples;
         float    frameThresholdDb = currPrm.thresholdDb;
         float    frameRatio       = currPrm.ratio;
         uint32_t frameLinkMode    = currPrm.linkMode;
         // interleaved buffers have numSamples rows of numChannels
         if (isInterleave == 1) {
            widthIn  = currPrm.heightIn;
            heightIn = currPrm.widthIn;
         }
         // one frame: heightIn rows in and out; the delay line one ring of calcDelayLinePitch bytes per channel,
         // aligned to its pitch (one pitch of room for the alignment), then the channel state; the scratch from
         // calcScratchSize
         size_t inBlockSize       = heightIn * strideIn;
         size_t outBlockSize      = heightIn * strideOut;
         size_t inputSize         = numBlocks * inBlockSize;
         size_t outputSize        = numBlocks * outBlockSize;
         size_t strideState =
             TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcDelayLinePitch(lookaheadSamples, numSamples);
         uint32_t rmsDetector = static_cast<uint32_t>(TISP::AUDIOLIB::DynamicRangeCompressorLevelDetector::kRms);
         size_t   numRows     = (currPrm.levelDetector == rmsDetector) ? 3U : 2U;
         size_t   stateWidth  = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcChannelStateWidth(numChannels);
         size_t   stateSize   = ((numChannels + 1U) * strideState) + (numRows * stateWidth * dataSize);
         size_t   scratchSize = TISP::AUDIOLIB::DynamicRangeCompressor<float>::calcScratchSize(
               numChannels, numSamples, static_cast<uint8_t>(isInterleave));
         size_t strideInElements  = strideIn / dataSize;
         size_t strideOutElements = strideOut / dataSize;
         // reference state of this test case: the gain of silence (makeupDb, the ramp start 10^(makeupDb / 20)), levels
         // and delay line at 0
         bypassMode = 0U;
         rmsLevel   = (float *) calloc(numChannels, sizeof(float));
         gainDb     = (float *) calloc(numChannels, sizeof(float));
         gainPrev   = (float *) calloc(numChannels, sizeof(float));
         delayLine  = (float *) calloc(numChannels * lookaheadSamples, sizeof(float));
         for (size_t ch = 0; (gainDb != nullptr) && (gainPrev != nullptr) && (ch < numChannels); ch++) {
            gainDb[ch]   = currPrm.makeupDb;
            gainPrev[ch] = (float) pow(10.0, (double) currPrm.makeupDb / 20.0);
         }

         auto pIn      = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pOut     = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
         auto pState   = myL2Heap.allocate64ByteAligned<uint8_t>(stateSize);
         auto pScratch = myL2Heap.allocate64ByteAligned<uint8_t>(scratchSize);

         void *pOutCn = (void *) ddrBuffer;
         memset(pOutCn, 0, outputSize);

         /* Only run the test if the buffer allocations fit in the heap */
         if (pIn.get() && pOut.get() && pState.get() && pScratch.get() && pOutCn && rmsLevel && gainDb && gainPrev &&
             delayLine) {
            for (size_t n = 0; n < numBlocks; n++) {
               if (currPrm.dataType == AUDIOLIB_FLOAT32) {
                  // fill input buffer
                  TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * inBlockSize,
                                      prm[tpi].staticIn0 + n * heightIn * widthIn * dataSize, widthIn, heightIn,
                                      strideIn, dataSize, testPatternString);
               }
            }

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = TISP_dynamicRangeCompressor_createKernelObject(pIn.get(), pOut.get(), pState.get(),
                                                                                pScratch.get(), strideIn, strideOut, strideState,
                                                                                scratchSize, currPrm, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               free(rmsLevel);
               free(gainDb);
               free(gainPrev);
               free(delayLine);
               return -1;
            }

            TI_profile_stop();

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // set address for block to process
            kAddrMode    = TISP::kAddrModeInOut;
            kAddr.src[0] = (uint8_t *) pIn.get();
            kAddr.dst[0] = (uint8_t *) pOut.get();

            k0->setAddr(kAddr, kAddrMode);

            if (!TISP_dynamicRangeCompressor_applyFrameParams(k0.get(), currPrm, 0, errorCtx)) {
               free(rmsLevel);
               free(gainDb);
               free(gainPrev);
               free(delayLine);
               return -1;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */

            for (size_t n = 1; n + 1 < numBlocks; n++) {

               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + n * inBlockSize;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * outBlockSize;

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

               if (!TISP_dynamicRangeCompressor_applyFrameParams(k0.get(), currPrm, n, errorCtx)) {
                  free(rmsLevel);
                  free(gainDb);
                  free(gainPrev);
                  free(delayLine);
                  return -1;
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
               kAddr.src[0] = (uint8_t *) pIn.get() + (numBlocks - 1) * inBlockSize;
               kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * outBlockSize;
               k0->setAddr(kAddr, kAddrMode);

               if (!TISP_dynamicRangeCompressor_applyFrameParams(k0.get(), currPrm, numBlocks - 1, errorCtx)) {
                  free(rmsLevel);
                  free(gainDb);
                  free(gainPrev);
                  free(delayLine);
                  return -1;
               }

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            for (size_t n = 0; n < numBlocks; n++) {
               if ((currPrm.changeFrame != 0U) && (n == (size_t) (currPrm.changeFrame - 1U))) {
                  frameThresholdDb = currPrm.nextThresholdDb;
                  frameRatio       = currPrm.nextRatio;
                  frameLinkMode    = currPrm.nextLinkMode;
               }
               uint32_t frameBypassMode = bypassMode;
               if ((currPrm.bypassFrame != 0U) && (n == (size_t) (currPrm.bypassFrame - 1U))) {
                  frameBypassMode = 1U;
               }
               if ((currPrm.unbypassFrame != 0U) && (n == (size_t) (currPrm.unbypassFrame - 1U))) {
                  frameBypassMode = 0U;
               }
               // switching bypass on clears the state, as the node's setParams does
               if ((frameBypassMode != 0U) && (bypassMode == 0U)) {
                  memset(rmsLevel, 0, numChannels * sizeof(float));
                  memset(delayLine, 0, numChannels * lookaheadSamples * sizeof(float));
                  for (size_t ch = 0; ch < numChannels; ch++) {
                     gainDb[ch]   = currPrm.makeupDb;
                     gainPrev[ch] = (float) pow(10.0, (double) currPrm.makeupDb / 20.0);
                  }
               }
               AUDIOLIB_dynamicRangeCompressor_cn_set(samplingRate, currPrm.rmsTime, frameThresholdDb, frameRatio,
                                                      currPrm.kneeDb, currPrm.attackTime, currPrm.releaseTime,
                                                      currPrm.makeupDb, frameLinkMode, frameBypassMode, numSamples);
               AUDIOLIB_dynamicRangeCompressor_cn(pIn.get() + n * inBlockSize, (uint8_t *) pOutCn + n * outBlockSize,
                                                  currPrm.dataType, widthIn, heightIn, strideInElements,
                                                  strideOutElements, isInterleave, levelDetector, lookaheadSamples);
            }

            // the kernels sum the energy in their own order and compute dB10 / undB20 with their own polynomials, so
            // the node is within float rounding of the reference; any difference prints a warning
            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D_float((void *) (pOut.get() + n * outBlockSize),
                                                            (void *) ((uint8_t *) pOutCn + n * outBlockSize), 0,
                                                            (double) 1e-5, widthIn, heightIn, strideOut, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                      (void *) (pOut.get() + n * outBlockSize),
                      (void *) ((float *) currPrm.staticOut + n * heightIn * widthIn), 0, (double) 1e-5, widthIn,
                      heightIn, strideOut, widthIn * dataSize, dataSize);
               }
            }
            else {
               /* Set to pass since it wasn't supposed to run. */
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
            }
            // after the output checks, so that a rejected-param failure cannot change the frames compared above
            if (!TISP_dynamicRangeCompressor_checkParamApi(k0.get())) {
               currentTestFail = 1;
            }
            if ((currPrm.inPlace != 0U) &&
                !TISP_dynamicRangeCompressor_checkInPlace(myL2Heap, pIn.get(), pOut.get(), inBlockSize, strideIn,
                                                          strideState, stateSize, scratchSize, currPrm)) {
               currentTestFail = 1;
            }
            if ((isInterleave == 1) &&
                !TISP_dynamicRangeCompressor_checkPlanarMatch(myL2Heap, pIn.get(), pOut.get(), strideIn, strideOut,
                                                              strideState, stateSize, currPrm)) {
               currentTestFail = 1;
            }
            if (!TISP_dynamicRangeCompressor_checkCleanInternalBuffers(myL2Heap, k0.get(), pIn.get(), pOut.get(),
                                                                       inBlockSize, outBlockSize, currPrm)) {
               currentTestFail = 1;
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

            sprintf(desc, "%s generated input | Data size=%d ", testPatternString, AUDIOLIB_sizeof(currPrm.dataType));

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_dynamicRangeCompressor, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.widthIn, currPrm.heightIn, archCycles, pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.widthIn * currPrm.heightIn, 0, 0, currentTestFail, desc);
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
         free(rmsLevel);
         free(gainDb);
         free(gainPrev);
         free(delayLine);
         rmsLevel  = nullptr;
         gainDb    = nullptr;
         gainPrev  = nullptr;
         delayLine = nullptr;
      } // end repetitions
   }    // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   // the constructor's error paths and the recovery after NaN / Inf levels, once per run
   const bool constructorPass = TISP_dynamicRangeCompressor_checkConstructorErrors(myL2Heap);
   const bool badLevelPass    = TISP_dynamicRangeCompressor_checkBadLevelRecovery(myL2Heap);
   const bool scratchPass     = TISP_dynamicRangeCompressor_checkInterleaveScratch(myL2Heap);
   fail                       = (constructorPass && badLevelPass && scratchPass && (fail == 0)) ? 0 : 1;
   TISP::handleAllocator().reset();
   TISP::nodeAllocator().reset();
   printf("\nConstructor error checks: %s, bad-level checks: %s, interleave scratch checks: %s\n",
          constructorPass ? "PASS" : "FAIL", badLevelPass ? "PASS" : "FAIL", scratchPass ? "PASS" : "FAIL");

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_dynamicRangeCompressor_d(&pProfile[0], 0);
}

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
   return 0;
}

#ifdef __cplusplus
}
#endif
