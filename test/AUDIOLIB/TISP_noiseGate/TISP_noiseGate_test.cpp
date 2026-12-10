// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

#include "TISP_node_factory.hpp"

// include test data for this kernel
#include "TISP_noiseGate_cn.h"
#include "TISP_noiseGate_idat.h"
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

float     attackCoefficient, releaseCoefficient, lowerThreshold, upperThreshold, openCoefficient, closeCoefficient;
float     floorGain, rmsCoefficient, energy, targetGain, fadeCoefficient, currentGain;
int32_t   holdBlocks, isOpen, holdCount;
uint32_t  bypassMode;
float    *rmsLevel  = nullptr;
float    *delayLine = nullptr;
float    *getAttackCoefficient() { return &attackCoefficient; }
float    *getReleaseCoefficient() { return &releaseCoefficient; }
float    *getLowerThreshold() { return &lowerThreshold; }
float    *getUpperThreshold() { return &upperThreshold; }
int32_t  *getHoldBlocks() { return &holdBlocks; }
float    *getOpenCoefficient() { return &openCoefficient; }
float    *getCloseCoefficient() { return &closeCoefficient; }
float    *getFloorGain() { return &floorGain; }
float    *getRmsCoefficient() { return &rmsCoefficient; }
float    *getEnergy() { return &energy; }
int32_t  *getIsOpen() { return &isOpen; }
int32_t  *getHoldCount() { return &holdCount; }
float    *getTargetGain() { return &targetGain; }
float    *getFadeCoefficient() { return &fadeCoefficient; }
float    *getCurrentGain() { return &currentGain; }
float    *getRmsLevel() { return rmsLevel; }
float    *getDelayLine() { return delayLine; }
uint32_t *getBypassMode() { return &bypassMode; }

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_noiseGate_createNode(void                              *pIn,
                                                           void                              *pOut,
                                                           void                              *pState,
                                                           void                              *pScratch,
                                                           size_t                             strideIn,
                                                           size_t                             strideOut,
                                                           size_t                             strideState,
                                                           size_t                             scratchBytes,
                                                           const TISP_noiseGate_testParams_t &prm,
                                                           TISP::ErrorCtxt                   &errorCtx)
{
   // state 0: the delay line, one row of lookaheadSamples + widthIn samples per channel; state 1 (kRms only): the kRms
   // levels, one row of heightIn, after the delay line; kBlockEnergy and kPeak get state 0 alone
   const size_t               widthState = prm.lookaheadSamples + prm.widthIn;
   const TISP::TISP_BufDesc2D inDesc     = {pIn, TISP::ElementDType<T>::value, prm.widthIn, prm.heightIn, strideIn, 0U};
   const TISP::TISP_BufDesc2D outDesc = {pOut, TISP::ElementDType<T>::value, prm.widthIn, prm.heightIn, strideOut, 0U};
   const TISP::TISP_BufDesc2D stateDesc = {pState, TISP::ElementDType<T>::value, widthState, prm.heightIn, strideState,
                                           0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDesc2D levelDesc = {static_cast<uint8_t *>(pState) + (prm.heightIn * strideState),
                                           TISP::ElementDType<T>::value,
                                           prm.heightIn,
                                           1U,
                                           prm.heightIn * sizeof(T),
                                           0U};
   const TISP::TISP_BufDesc2D stateDescs[2] = {stateDesc, levelDesc};

   const bool   isRms     = (prm.levelDetector == static_cast<uint32_t>(TISP::AUDIOLIB::NoiseGateLevelDetector::kRms));
   const size_t numStates = isRms ? 2U : 1U;

   const TISP::TISP_BufDescList states = {stateDescs, numStates};

   TISP::AUDIOLIB::NoiseGateConfig config;
   config.samplingRate     = prm.samplingRate;
   config.levelDetector    = prm.levelDetector;
   config.rmsTime          = prm.rmsTime;
   config.lookaheadSamples = prm.lookaheadSamples;

   TISP::AUDIOLIB::NoiseGateTunableParams<T> defaultParams;
   defaultParams.thresholdDb = prm.thresholdDb;
   defaultParams.deltaDb     = prm.deltaDb;
   defaultParams.holdTime    = prm.holdTime;
   defaultParams.attackTime  = prm.attackTime;
   defaultParams.releaseTime = prm.releaseTime;
   defaultParams.openTime    = prm.openTime;
   defaultParams.closeTime   = prm.closeTime;
   defaultParams.floorGain   = prm.floorGain;
   defaultParams.bypassMode  = 0U;

   return std::make_unique<TISP::AUDIOLIB::NoiseGate<T>>(&inputs, &outputs, &states, pScratch, scratchBytes, &config,
                                                         &defaultParams, "NoiseGate", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_noiseGate_createKernelObject(void                              *pIn,
                                                                   void                              *pOut,
                                                                   void                              *pState,
                                                                   void                              *pScratch,
                                                                   size_t                             strideIn,
                                                                   size_t                             strideOut,
                                                                   size_t                             strideState,
                                                                   size_t                             scratchBytes,
                                                                   const TISP_noiseGate_testParams_t &prm,
                                                                   TISP::ErrorCtxt                   &errorCtx)
{
   if (prm.dataType == AUDIOLIB_FLOAT32) {
      return TISP_noiseGate_createNode<float>(pIn, pOut, pState, pScratch, strideIn, strideOut, strideState,
                                              scratchBytes, prm, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_noiseGate_createKernelObject",
                                        "unsupported data type for NoiseGate kernel");
      return nullptr;
   }
}

/* Applies the parameter changes scheduled before block n (0-based): nextThresholdDb, nextFloorGain, nextCloseTime and
 * nextHoldTime at changeFrame (one setParams per parameter), bypass on at bypassFrame and off at unbypassFrame (the
 * frames are 1-based, 0 means never). The levels, the gate state, the gain and the delay line are kept; switching
 * bypass on clears them. Returns false if setParams failed. */
static bool TISP_noiseGate_applyFrameParams(TISP::VirtualOp                   *k0,
                                            const TISP_noiseGate_testParams_t &prm,
                                            size_t                             n,
                                            TISP::ErrorCtxt                   &errorCtx)
{
   if ((prm.changeFrame != 0U) && (n == (size_t) (prm.changeFrame - 1U))) {
      float thresholdDb = prm.nextThresholdDb;
      float nextFloor   = prm.nextFloorGain;
      float closeTime   = prm.nextCloseTime;
      float holdTime    = prm.nextHoldTime;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kThresholdDb), &thresholdDb,
                    sizeof(thresholdDb), errorCtx);
      if (errorCtx.isSuccess()) {
         k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kFloorGain), &nextFloor,
                       sizeof(nextFloor), errorCtx);
      }
      if (errorCtx.isSuccess()) {
         k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kCloseTime), &closeTime,
                       sizeof(closeTime), errorCtx);
      }
      if (errorCtx.isSuccess()) {
         k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kHoldTime), &holdTime, sizeof(holdTime),
                       errorCtx);
      }
   }
   if (errorCtx.isSuccess() && (prm.bypassFrame != 0U) && (n == (size_t) (prm.bypassFrame - 1U))) {
      uint32_t bypass = 1U;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kBypass), &bypass, sizeof(bypass),
                    errorCtx);
   }
   if (errorCtx.isSuccess() && (prm.unbypassFrame != 0U) && (n == (size_t) (prm.unbypassFrame - 1U))) {
      uint32_t bypass = 0U;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kBypass), &bypass, sizeof(bypass),
                    errorCtx);
   }
   if (!errorCtx.isSuccess()) {
      printf("\nError setting parameters before block %zu: %s\n", n, errorCtx.getMessage());
   }
   return errorCtx.isSuccess();
}

/* getParams with a null value must fail but still report the size it needs, and NaN tunables must be rejected without
 * changing the node's params. Returns true on the expected behaviour. */
static bool TISP_noiseGate_checkParamApi(TISP::VirtualOp *k0)
{
   TISP::ErrorCtxt                               errorCtx;
   TISP::AUDIOLIB::NoiseGateTunableParams<float> before;
   size_t                                        size = sizeof(before);

   const uint16_t kThresholdDb = static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kThresholdDb);
   const uint16_t kAll         = static_cast<uint16_t>(TISP::AUDIOLIB::NoiseGateParamId::kAll);
   k0->getParams(kAll, &before, &size, errorCtx);
   errorCtx.reset();

   size          = 0U;
   bool sizePass = !k0->getParams(kThresholdDb, nullptr, &size, errorCtx) && (size == sizeof(float));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kAll, nullptr, &size, errorCtx) &&
              (size == sizeof(TISP::AUDIOLIB::NoiseGateTunableParams<float>));
   errorCtx.reset();
   if (!sizePass) {
      printf("\ngetParams with a null value did not report the required size\n");
   }

   // every float tunable (kThresholdDb .. kFloorGain) on its own, then inside kAll
   bool  nanPass = true;
   float notANum = NAN;
   for (uint16_t paramId = kThresholdDb; paramId < kAll; paramId++) {
      nanPass = nanPass && !k0->setParams(paramId, &notANum, sizeof(notANum), errorCtx);
      errorCtx.reset();
   }
   TISP::AUDIOLIB::NoiseGateTunableParams<float> params;
   size = sizeof(params);
   k0->getParams(kAll, &params, &size, errorCtx);
   params.floorGain = NAN;
   nanPass          = nanPass && errorCtx.isSuccess() && !k0->setParams(kAll, &params, sizeof(params), errorCtx);
   errorCtx.reset();

   TISP::AUDIOLIB::NoiseGateTunableParams<float> readBack;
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
static bool TISP_noiseGate_checkInPlace(UnitTestHeap                      &heap,
                                        const uint8_t                     *pIn,
                                        const uint8_t                     *pOut,
                                        size_t                             blockBytes,
                                        size_t                             strideIn,
                                        size_t                             strideState,
                                        size_t                             stateSize,
                                        size_t                             scratchSize,
                                        const TISP_noiseGate_testParams_t &prm)
{
   bool   pass     = false;
   size_t numBytes = prm.numBlocks * blockBytes;
   auto   pInOut   = heap.allocate64ByteAligned<uint8_t>(numBytes);
   auto   pState   = heap.allocate64ByteAligned<uint8_t>(stateSize);
   auto   pScratch = heap.allocate64ByteAligned<uint8_t>(scratchSize);

   if (pInOut.get() && pState.get() && pScratch.get()) {
      memcpy(pInOut.get(), pIn, numBytes);
      TISP::ErrorCtxt errorCtx;
      auto k1 = TISP_noiseGate_createKernelObject(pInOut.get(), pInOut.get(), pState.get(), pScratch.get(), strideIn,
                                                  strideIn, strideState, scratchSize, prm, errorCtx);
      pass    = errorCtx.isSuccess();
      for (size_t n = 0; pass && (n < prm.numBlocks); n++) {
         TISP::SetAddr_t kAddr;
         kAddr.src[0] = pInOut.get() + n * blockBytes;
         kAddr.dst[0] = pInOut.get() + n * blockBytes;
         k1->setAddr(kAddr, TISP::kAddrModeInOut);
         pass = TISP_noiseGate_applyFrameParams(k1.get(), prm, n, errorCtx);
         k1->exec();
      }
      for (size_t row = 0; pass && (row < prm.numBlocks * prm.heightIn); row++) {
         pass = (memcmp(pInOut.get() + row * strideIn, pOut + row * strideIn, prm.widthIn * sizeof(float)) == 0);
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

int TISP_noiseGate_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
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

   TISP_noiseGate_testParams_t *prm;
   TISP_noiseGate_testParams_t  currPrm;
   TISP_noiseGate_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_noiseGate");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_noiseGate.csv", "w");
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
         size_t   widthIn          = currPrm.widthIn;
         size_t   heightIn         = currPrm.heightIn;
         int32_t  samplingRate     = currPrm.samplingRate;
         uint32_t levelDetector    = currPrm.levelDetector;
         uint32_t lookaheadSamples = currPrm.lookaheadSamples;
         float    thresholdDb      = currPrm.thresholdDb;
         float    frameFloorGain   = currPrm.floorGain;
         float    closeTime        = currPrm.closeTime;
         float    frameHoldTime    = currPrm.holdTime;
         // one frame: heightIn rows in and out; the state the delay line, one row of lookaheadSamples + widthIn per
         // channel, then the kRms levels, one per channel; the scratch as NoiseGate::calcScratchSize
         size_t inBlockSize       = heightIn * strideIn;
         size_t outBlockSize      = heightIn * strideOut;
         size_t inputSize         = numBlocks * inBlockSize;
         size_t outputSize        = numBlocks * outBlockSize;
         size_t strideState       = (lookaheadSamples + widthIn) * dataSize;
         bool   isRms             = (currPrm.levelDetector ==
                                     static_cast<uint32_t>(TISP::AUDIOLIB::NoiseGateLevelDetector::kRms));
         size_t stateSize         = (heightIn * strideState) + (isRms ? (heightIn * dataSize) : 0U);
         size_t scratchSize       = TISP::AUDIOLIB::NoiseGate<float>::calcScratchSize(heightIn, widthIn);
         size_t strideInElements  = strideIn / dataSize;
         size_t strideOutElements = strideOut / dataSize;
         // reference state of this test case: the gate closed at the floor gain, the levels and the delay line at 0
         energy      = 0.0f;
         isOpen      = 0;
         holdCount   = 0;
         currentGain = currPrm.floorGain;
         bypassMode  = 0U;
         rmsLevel    = (float *) calloc(heightIn, sizeof(float));
         delayLine   = (float *) calloc(heightIn * lookaheadSamples, sizeof(float));

         auto pIn      = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pOut     = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
         auto pState   = myL2Heap.allocate64ByteAligned<uint8_t>(stateSize);
         auto pScratch = myL2Heap.allocate64ByteAligned<uint8_t>(scratchSize);

         void *pOutCn = (void *) ddrBuffer;
         memset(pOutCn, 0, outputSize);

         /* Only run the test if the buffer allocations fit in the heap */
         if (pIn.get() && pOut.get() && pState.get() && pScratch.get() && pOutCn && rmsLevel && delayLine) {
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
            auto k0 = TISP_noiseGate_createKernelObject(pIn.get(), pOut.get(), pState.get(), pScratch.get(), strideIn,
                                                        strideOut, strideState, scratchSize, currPrm, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               free(rmsLevel);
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

            if (!TISP_noiseGate_applyFrameParams(k0.get(), currPrm, 0, errorCtx)) {
               free(rmsLevel);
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

               if (!TISP_noiseGate_applyFrameParams(k0.get(), currPrm, n, errorCtx)) {
                  free(rmsLevel);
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

               if (!TISP_noiseGate_applyFrameParams(k0.get(), currPrm, numBlocks - 1, errorCtx)) {
                  free(rmsLevel);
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
                  thresholdDb    = currPrm.nextThresholdDb;
                  frameFloorGain = currPrm.nextFloorGain;
                  closeTime      = currPrm.nextCloseTime;
                  frameHoldTime  = currPrm.nextHoldTime;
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
                  energy      = 0.0f;
                  isOpen      = 0;
                  holdCount   = 0;
                  currentGain = frameFloorGain;
                  memset(rmsLevel, 0, heightIn * sizeof(float));
                  memset(delayLine, 0, heightIn * lookaheadSamples * sizeof(float));
               }
               AUDIOLIB_noiseGate_cn_set(samplingRate, levelDetector, currPrm.rmsTime, thresholdDb, currPrm.deltaDb,
                                         frameHoldTime, currPrm.attackTime, currPrm.releaseTime, currPrm.openTime,
                                         closeTime, frameFloorGain, frameBypassMode, widthIn);
               AUDIOLIB_noiseGate_cn(pIn.get() + n * inBlockSize, (uint8_t *) pOutCn + n * outBlockSize,
                                     currPrm.dataType, widthIn, heightIn, strideInElements, strideOutElements,
                                     levelDetector, lookaheadSamples);
            }

            // the kernels sum the energy in their own order and compute the fade in float closed form, so the node is
            // within float rounding of the reference (the fade within 2e-6 of the exact one-pole); any difference
            // prints a warning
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
            if (!TISP_noiseGate_checkParamApi(k0.get())) {
               currentTestFail = 1;
            }
            if ((currPrm.inPlace != 0U) &&
                !TISP_noiseGate_checkInPlace(myL2Heap, pIn.get(), pOut.get(), inBlockSize, strideIn, strideState,
                                             stateSize, scratchSize, currPrm)) {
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
                    "TISP_noiseGate, %d, %d,  "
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
         free(delayLine);
         rmsLevel  = nullptr;
         delayLine = nullptr;
      } // end repetitions
   }    // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_noiseGate_d(&pProfile[0], 0);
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
