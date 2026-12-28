// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include DSPLIB
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dsplib.h>
#include <vector>

// include test infrastructure provided by DSPLIB
#include "../common/TISP_test.h"
#include "../common/TISP_unit_test_l2_heap.hpp"

// include test data for this kernel
#include "TISP_cascadeBiquadHighPrecision.hpp"
#include "TISP_cascadeBiquadHighPrecision_cn.h"
#include "TISP_cascadeBiquadHighPrecision_idat.h"
#include "common/DSPLIB_types.h"
#include <TISP_ErrorCtxt.hpp>

#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#define CBHP_TOLERANCE ((double) powf(2, -10))

/* minimum SNR in dB of the node output against the double precision reference. float32 rounding of the state
   gives 120 dB or more, a wrong coefficient or a lost state update much less */
#define CBHP_MIN_SNR_DB (120.0)

#if defined(__C7504__) || defined(__C7524__)
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#else
__attribute__((section(".msmcData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#endif

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

using CbhpNode    = TISP::DSPLIB::CascadeBiquadHighPrecision<float>;
using CbhpId      = TISP::DSPLIB::CascadeBiquadHighPrecisionParamId;
using CbhpConfig  = TISP::DSPLIB::CascadeBiquadHighPrecisionConfig;
using CbhpTunable = TISP::DSPLIB::CascadeBiquadHighPrecisionTunableParams<float>;

/* state of the natural C reference, allocated and freed per test case */
static DSPLIB_kernelHandle cnHandle    = NULL;
static float              *cnCoeffs    = NULL;
static float              *cnState     = NULL;
static float              *cnRawCoeffs = NULL;

DSPLIB_kernelHandle getCnHandle() { return cnHandle; }
float              *getCnCoeffs() { return cnCoeffs; }
float              *getCnState() { return cnState; }
float              *getCnRawCoeffs() { return cnRawCoeffs; }

/* SNR in dB of pOut, with row pitch pitchBytes, against the dense double precision reference pRef */
static double snrDb(const uint8_t *pOut, const double *pRef, uint32_t width, uint32_t height, uint32_t pitchBytes)
{
   double signalPower = 0.0;
   double noisePower  = 0.0;

   for (uint32_t rowIdx = 0; rowIdx < height; rowIdx++) {
      const float *pRow = reinterpret_cast<const float *>(&pOut[rowIdx * pitchBytes]);
      for (uint32_t colIdx = 0; colIdx < width; colIdx++) {
         const double ref = pRef[(rowIdx * width) + colIdx];
         const double err = static_cast<double>(pRow[colIdx]) - ref;
         signalPower += ref * ref;
         noisePower += err * err;
      }
   }

   return (noisePower != 0.0) ? (10.0 * log10(signalPower / noisePower)) : INFINITY;
}

/* Checks that the error context reports a failure, as expected for invalid arguments */
static int32_t expectError(bool ok, const TISP::ErrorCtxt &errorCtx, const char *what, int32_t testNum)
{
   int32_t failed = 0;

   if (ok || errorCtx.isSuccess()) {
      printf("testNum %d: expected error not reported: %s\n", testNum, what);
      failed = 1;
   }

   return failed;
}

/* Node API checks that do not depend on the idat: parameter round trips and error paths */
static int32_t apiChecks(CbhpNode *pNode, const float *pRawCoeffs, size_t numRawCoeffs, int32_t testNum)
{
   int32_t  failed = 0;
   uint32_t u32Val = 0U;
   size_t   size   = sizeof(u32Val);

   /* filter coefficient round trip returns the target direct-form coefficients in the caller layout; b0 is halved so
      that the set differs from the one the node holds, the kAll round trip below puts the original set back */
   {
      TISP::ErrorCtxt    errorCtx;
      std::vector<float> newCoeffs(pRawCoeffs, pRawCoeffs + numRawCoeffs);
      newCoeffs[0] *= 0.5F;
      std::vector<float> readBack(numRawCoeffs, -1.0F);
      size_t             readSize = numRawCoeffs * sizeof(float);
      (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kFilterCoeffs), newCoeffs.data(),
                              numRawCoeffs * sizeof(float), errorCtx);
      (void) pNode->getParams(static_cast<uint16_t>(CbhpId::kFilterCoeffs), readBack.data(), &readSize, errorCtx);
      if (!errorCtx.isSuccess() || (readSize != numRawCoeffs * sizeof(float)) ||
          (memcmp(readBack.data(), newCoeffs.data(), numRawCoeffs * sizeof(float)) != 0)) {
         printf("testNum %d: kFilterCoeffs round trip failed\n", testNum);
         failed = 1;
      }
   }

   /* kAll applies mode and coefficients together, and a rejected payload leaves the mode untouched */
   {
      TISP::ErrorCtxt    errorCtx;
      std::vector<float> readBack(numRawCoeffs, -1.0F);
      CbhpTunable        setAll;
      CbhpTunable        getAll;
      size_t             allSize = sizeof(getAll);

      setAll.pRawCoeffs = const_cast<float *>(pRawCoeffs);
      setAll.bypassMode = 1U;
      getAll.pRawCoeffs = readBack.data();
      (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kAll), &setAll, sizeof(setAll), errorCtx);
      (void) pNode->getParams(static_cast<uint16_t>(CbhpId::kAll), &getAll, &allSize, errorCtx);
      if (!errorCtx.isSuccess() || (getAll.bypassMode != 1U) ||
          (memcmp(readBack.data(), pRawCoeffs, numRawCoeffs * sizeof(float)) != 0)) {
         printf("testNum %d: kAll round trip failed\n", testNum);
         failed = 1;
      }

      TISP::ErrorCtxt badCtx;
      setAll.bypassMode = 2U;
      failed |= expectError(pNode->setParams(static_cast<uint16_t>(CbhpId::kAll), &setAll, sizeof(setAll), badCtx),
                            badCtx, "kAll bypass mode 2", testNum);

      TISP::ErrorCtxt nullCtx;
      setAll.pRawCoeffs = nullptr;
      setAll.bypassMode = 0U;
      failed |= expectError(pNode->setParams(static_cast<uint16_t>(CbhpId::kAll), &setAll, sizeof(setAll), nullCtx),
                            nullCtx, "kAll without coefficients", testNum);
      setAll.pRawCoeffs = const_cast<float *>(pRawCoeffs);

      /* getParams(kAll) without a coefficient buffer only reports the mode */
      TISP::ErrorCtxt checkCtx;
      getAll.pRawCoeffs = nullptr;
      allSize           = sizeof(getAll);
      (void) pNode->getParams(static_cast<uint16_t>(CbhpId::kAll), &getAll, &allSize, checkCtx);
      if (!checkCtx.isSuccess() || (getAll.bypassMode != 1U)) {
         printf("testNum %d: rejected kAll changed the node mode\n", testNum);
         failed = 1;
      }

      /* back to the default: filter on */
      TISP::ErrorCtxt restoreCtx;
      setAll.bypassMode = 0U;
      (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kAll), &setAll, sizeof(setAll), restoreCtx);
      if (!restoreCtx.isSuccess()) {
         printf("testNum %d: kAll restore failed\n", testNum);
         failed = 1;
      }
   }

   /* error paths */
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = 2U;
      failed |= expectError(pNode->setParams(static_cast<uint16_t>(CbhpId::kBypass), &u32Val, sizeof(u32Val), errorCtx),
                            errorCtx, "bypass value 2", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = 0U;
      failed |=
          expectError(pNode->setParams(2U, &u32Val, sizeof(u32Val), errorCtx), errorCtx, "removed paramId 2", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |= expectError(pNode->setParams(static_cast<uint16_t>(CbhpId::kBypass), nullptr, sizeof(u32Val), errorCtx),
                            errorCtx, "null value", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      u32Val = 0U;
      failed |= expectError(pNode->setParams(static_cast<uint16_t>(CbhpId::kBypass), &u32Val, 1U, errorCtx), errorCtx,
                            "payload too small", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |= expectError(
          pNode->setParams(static_cast<uint16_t>(CbhpId::kFilterCoeffs), const_cast<float *>(pRawCoeffs), 4U, errorCtx),
          errorCtx, "coefficient payload too small", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |=
          expectError(pNode->setParams(99U, &u32Val, sizeof(u32Val), errorCtx), errorCtx, "invalid paramId", testNum);
   }
   {
      TISP::ErrorCtxt    errorCtx;
      std::vector<float> scratch(numRawCoeffs, 0.0F);
      size_t             tiny = 1U;
      failed |=
          expectError(pNode->getParams(static_cast<uint16_t>(CbhpId::kFilterCoeffs), scratch.data(), &tiny, errorCtx),
                      errorCtx, "get buffer too small", testNum);
      if (tiny != numRawCoeffs * sizeof(float)) {
         printf("testNum %d: required size not reported\n", testNum);
         failed = 1;
      }
   }
   /* size query: the required size is reported for a null value as well */
   {
      const uint16_t ids[3]   = {static_cast<uint16_t>(CbhpId::kBypass), static_cast<uint16_t>(CbhpId::kFilterCoeffs),
                                 static_cast<uint16_t>(CbhpId::kAll)};
      const size_t   sizes[3] = {sizeof(uint32_t), numRawCoeffs * sizeof(float), sizeof(CbhpTunable)};
      for (size_t idIdx = 0; idIdx < 3U; idIdx++) {
         TISP::ErrorCtxt errorCtx;
         size_t          required = 0U;
         failed |= expectError(pNode->getParams(ids[idIdx], nullptr, &required, errorCtx), errorCtx, "get null value",
                               testNum);
         if (required != sizes[idIdx]) {
            printf("testNum %d: size query of paramId %d returned %zu\n", testNum, static_cast<int>(ids[idIdx]),
                   required);
            failed = 1;
         }
      }
   }
   {
      TISP::ErrorCtxt errorCtx;
      failed |= expectError(pNode->getParams(static_cast<uint16_t>(CbhpId::kBypass), &u32Val, nullptr, errorCtx),
                            errorCtx, "null size", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      size = sizeof(u32Val);
      failed |= expectError(pNode->getParams(99U, &u32Val, &size, errorCtx), errorCtx, "get invalid paramId", testNum);
   }

   /* one input and one output buffer, bound by setAddr */
   if ((pNode->getNumInputs() != 1U) || (pNode->getNumOutputs() != 1U) || (pNode->getInputAddr(1U) != nullptr) ||
       (pNode->getOutputAddr(1U) != nullptr) || (pNode->getInputAddr(0U) == nullptr) ||
       (pNode->getOutputAddr(0U) == nullptr)) {
      printf("testNum %d: buffer address queries failed\n", testNum);
      failed = 1;
   }

   return failed;
}

/* Node bypass: the input is copied row by row, the kernel is not called, and leaving bypass clears the state */
static int32_t bypassChecks(CbhpNode                                           *pNode,
                            uint8_t                                            *pIn,
                            uint8_t                                            *pOut,
                            uint8_t                                            *pState,
                            const TISP_cascadeBiquadHighPrecision_testParams_t &prm,
                            size_t                                              stateRows,
                            int32_t                                             testNum)
{
   int32_t      failed     = 0;
   const size_t rowBytes   = static_cast<size_t>(prm.numChannels) * sizeof(float);
   const size_t pitchBytes = static_cast<size_t>(prm.dataPitch);
   const size_t blockBytes = static_cast<size_t>(prm.dataSize) * pitchBytes;
   const size_t stateBytes = stateRows * prm.filterVarPitch;
   uint32_t     mode       = 1U;
   size_t       size       = sizeof(mode);

   /* known contents, so a kernel call or a missing state clear would show */
   (void) memset(pState, 0x55, stateBytes);
   (void) memset(pOut, 0xAA, blockBytes);
   const std::vector<uint8_t> stateBefore(pState, pState + stateBytes);
   const std::vector<uint8_t> inBefore(pIn, pIn + blockBytes);

   TISP::ErrorCtxt errorCtx;
   (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kBypass), &mode, sizeof(mode), errorCtx);
   mode = 0U;
   (void) pNode->getParams(static_cast<uint16_t>(CbhpId::kBypass), &mode, &size, errorCtx);
   if (!errorCtx.isSuccess() || (mode != 1U)) {
      printf("testNum %d: kBypass round trip failed\n", testNum);
      failed = 1;
   }

   TISP::SetAddr_t addr;
   addr.src[0] = pIn;
   addr.dst[0] = pOut;
   pNode->setAddr(addr, TISP::kAddrModeInOut);
   pNode->exec();

   for (size_t rowIdx = 0; rowIdx < prm.dataSize; rowIdx++) {
      if (memcmp(&pOut[rowIdx * pitchBytes], &pIn[rowIdx * pitchBytes], rowBytes) != 0) {
         printf("testNum %d: bypass output differs from input in row %zu\n", testNum, rowIdx);
         failed = 1;
         break;
      }
   }
   if (memcmp(pState, stateBefore.data(), stateBytes) != 0) {
      printf("testNum %d: bypass changed the filter state\n", testNum);
      failed = 1;
   }

   /* in place: the input must stay as it was */
   addr.dst[0] = pIn;
   pNode->setAddr(addr, TISP::kAddrModeInOut);
   pNode->exec();
   if (memcmp(pIn, inBefore.data(), blockBytes) != 0) {
      printf("testNum %d: in place bypass changed the input\n", testNum);
      failed = 1;
   }
   addr.dst[0] = pOut;
   pNode->setAddr(addr, TISP::kAddrModeOut);

   /* leaving bypass resumes from a cold start */
   mode = 0U;
   TISP::ErrorCtxt leaveCtx;
   (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kBypass), &mode, sizeof(mode), leaveCtx);
   bool stateCleared = leaveCtx.isSuccess();
   for (size_t byteIdx = 0; (byteIdx < stateBytes) && stateCleared; byteIdx++) {
      stateCleared = (pState[byteIdx] == 0U);
   }
   if (!stateCleared) {
      printf("testNum %d: leaving bypass did not clear the filter state\n", testNum);
      failed = 1;
   }

   /* leaving bypass through kAll clears the state as well */
   (void) memset(pState, 0x55, stateBytes);
   CbhpTunable allParams;
   allParams.pRawCoeffs = static_cast<float *>(prm.staticRawCoeffA);
   allParams.bypassMode = 1U;
   TISP::ErrorCtxt allCtx;
   (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kAll), &allParams, sizeof(allParams), allCtx);
   allParams.bypassMode = 0U;
   (void) pNode->setParams(static_cast<uint16_t>(CbhpId::kAll), &allParams, sizeof(allParams), allCtx);
   stateCleared = allCtx.isSuccess();
   for (size_t byteIdx = 0; (byteIdx < stateBytes) && stateCleared; byteIdx++) {
      stateCleared = (pState[byteIdx] == 0U);
   }
   if (!stateCleared) {
      printf("testNum %d: leaving bypass through kAll did not clear the filter state\n", testNum);
      failed = 1;
   }

   return failed;
}

/* Constructor error paths: each invalid argument must be reported and must not leave a usable node */
static int32_t constructorChecks(const TISP::TISP_BufDescList &inputs,
                                 const TISP::TISP_BufDescList &outputs,
                                 const TISP::TISP_BufDescList &states,
                                 const CbhpConfig             &config,
                                 const float                  *pRawCoeffs,
                                 size_t                        numRawCoeffs,
                                 int32_t                       testNum)
{
   int32_t            failed = 0;
   std::vector<float> coeffs(pRawCoeffs, pRawCoeffs + numRawCoeffs);
   CbhpTunable        tunable;

   tunable.pRawCoeffs = coeffs.data();

   /* the default coefficients are required */
   {
      CbhpTunable     noCoeffs;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &config, &noCoeffs, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor without default coefficients", testNum);
   }

   /* zero stages */
   {
      CbhpConfig badConfig = config;
      badConfig.numStages  = 0U;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &badConfig, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with zero stages", testNum);
   }

   /* a smoothing time of more than 1e9 blocks is rejected by DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff */
   {
      CbhpConfig badConfig      = config;
      badConfig.smoothingTimeMs = 1.0e30F;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &badConfig, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with too long smoothing time", testNum);
   }

   /* the state buffer must have 2 * numStages rows */
   {
      CbhpConfig badConfig = config;
      badConfig.numStages  = config.numStages + 1U;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &badConfig, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with mismatched state buffer", testNum);
   }

   /* the coefficient buffer is required and must hold calcCoeffsSize elements */
   {
      const TISP::TISP_BufDescList noCoeffBuf = {states.pDesc, 1U};
      TISP::ErrorCtxt              errorCtx;
      CbhpNode node(&inputs, &outputs, &noCoeffBuf, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor without coefficient buffer", testNum);
   }
   {
      TISP::TISP_BufDesc2D         descs[2] = {states.pDesc[0], states.pDesc[1]};
      const TISP::TISP_BufDescList tooSmall = {descs, 2U};
      descs[1].width -= 1U;
      descs[1].pitchBytes -= sizeof(float);
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &tooSmall, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with too small coefficient buffer", testNum);
   }
   {
      CbhpConfig badConfig = config;
      badConfig.numStages  = 0U;
      if (CbhpNode::calcCoeffsSize(inputs.pDesc[0].width, badConfig) != 0U) {
         printf("testNum %d: calcCoeffsSize accepts zero stages\n", testNum);
         failed = 1;
      }
   }

   /* in place operation is not supported by the kernel */
   {
      TISP::TISP_BufDesc2D         outDesc = inputs.pDesc[0];
      const TISP::TISP_BufDescList inPlace = {&outDesc, 1U};
      TISP::ErrorCtxt              errorCtx;
      CbhpNode node(&inputs, &inPlace, &states, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with in place buffers", testNum);
   }

   /* only part of the output overlaps the input */
   if (inputs.pDesc[0].height > 1U) {
      TISP::TISP_BufDesc2D         outDesc = inputs.pDesc[0];
      const TISP::TISP_BufDescList shifted = {&outDesc, 1U};
      outDesc.pBuf                         = static_cast<uint8_t *>(outDesc.pBuf) + outDesc.pitchBytes;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &shifted, &states, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with partly overlapping buffers", testNum);
   }

   /* the kernel only supports interleaved data with the same input and output pitch */
   {
      TISP::TISP_BufDesc2D         outDesc = outputs.pDesc[0];
      const TISP::TISP_BufDescList planar  = {&outDesc, 1U};
      outDesc.isInterleave                 = 0U;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &planar, &states, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with non-interleaved output", testNum);
   }
   {
      TISP::TISP_BufDesc2D         outDesc = outputs.pDesc[0];
      const TISP::TISP_BufDescList wider   = {&outDesc, 1U};
      outDesc.pitchBytes += sizeof(float);
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &wider, &states, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with different input and output pitch", testNum);
   }

   /* invalid sample rate and smoothing time */
   {
      CbhpConfig badConfig = config;
      badConfig.sampleRate = 0.0F;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &badConfig, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with sample rate 0", testNum);
   }
   {
      CbhpConfig badConfig      = config;
      badConfig.smoothingTimeMs = NAN;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &badConfig, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with NaN smoothing time", testNum);
   }

   /* bad tunable defaults and missing parameter blocks */
   {
      CbhpTunable badTunable = tunable;
      badTunable.bypassMode  = 2U;
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &config, &badTunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor with bypass mode 2", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, nullptr, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor without config", testNum);
   }
   {
      TISP::ErrorCtxt errorCtx;
      CbhpNode        node(&inputs, &outputs, &states, &config, nullptr, "CascadeBiquadHighPrecision", 0, errorCtx);
      failed |= expectError(false, errorCtx, "constructor without tunable params", testNum);
   }

   TISP::handleAllocator().reset();

   return failed;
}

/* cleanInternalBuffers clears the filter state and nothing else: the first block run again gives the same output */
static int32_t cleanChecks(const TISP::TISP_BufDescList &inputs,
                           const TISP::TISP_BufDescList &outputs,
                           const TISP::TISP_BufDescList &states,
                           const CbhpConfig             &config,
                           const CbhpTunable            &tunable,
                           int32_t                       testNum)
{
   int32_t         failed     = 0;
   const size_t    blockBytes = outputs.pDesc[0].height * outputs.pDesc[0].pitchBytes;
   const size_t    stateBytes = states.pDesc[0].height * states.pDesc[0].pitchBytes;
   const uint8_t  *pOut       = static_cast<const uint8_t *>(outputs.pDesc[0].pBuf);
   const uint8_t  *pState     = static_cast<const uint8_t *>(states.pDesc[0].pBuf);
   TISP::ErrorCtxt errorCtx;
   CbhpNode        node(&inputs, &outputs, &states, &config, &tunable, "CascadeBiquadHighPrecision", 0, errorCtx);

   if (!errorCtx.isSuccess()) {
      printf("testNum %d: %s\n", testNum, errorCtx.getMessage());
      failed = 1;
   }
   else {
      node.exec();
      const std::vector<uint8_t> firstRun(pOut, pOut + blockBytes);

      node.cleanInternalBuffers();
      for (size_t byteIdx = 0; (byteIdx < stateBytes) && (failed == 0); byteIdx++) {
         failed = (pState[byteIdx] == 0U) ? 0 : 1;
      }
      node.exec();
      if ((failed != 0) || (memcmp(pOut, firstRun.data(), blockBytes) != 0)) {
         printf("testNum %d: cleanInternalBuffers did not restore the start\n", testNum);
         failed = 1;
      }
   }

   return failed;
}

/* Node output of all blocks against the natural C kernel run on the reference state of this test */
static int32_t compareWithNaturalC(const TISP_cascadeBiquadHighPrecision_testParams_t &prm,
                                   uint8_t                                            *pIn,
                                   uint8_t                                            *pOut,
                                   size_t                                              numRawCoeffs)
{
   const size_t blockBytes = static_cast<size_t>(prm.dataSize) * prm.dataPitch;
   int32_t      status     = TI_TEST_KERNEL_FAIL;

   DSPLIB_cascadeBiquadHighPrecision_InitArgs cnInitArgs;
   DSPLIB_bufParams2D_t                       cnCoeffBufParams;
   DSPLIB_STATUS cnStatus = TISP_cascadeBiquadHighPrecision_cn_initArgs(prm, &cnInitArgs, &cnCoeffBufParams);

   if (cnStatus == DSPLIB_SUCCESS) {
      const size_t coeffBytes = static_cast<size_t>(cnCoeffBufParams.dim_y) * cnCoeffBufParams.stride_y;
      const size_t stateBytes =
          static_cast<size_t>(prm.numStages) * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS * prm.filterVarPitch;

      cnHandle        = malloc(DSPLIB_cascadeBiquadHighPrecision_getHandleSize(&cnInitArgs));
      cnCoeffs        = static_cast<float *>(malloc(coeffBytes));
      cnState         = static_cast<float *>(malloc(stateBytes));
      cnRawCoeffs     = static_cast<float *>(malloc(numRawCoeffs * sizeof(float)));
      uint8_t *pOutCn = static_cast<uint8_t *>(malloc(blockBytes * prm.numExecReps));

      if ((cnHandle != NULL) && (cnCoeffs != NULL) && (cnState != NULL) && (cnRawCoeffs != NULL) && (pOutCn != NULL)) {
         memset(cnCoeffs, 0, coeffBytes);
         memset(pOutCn, 0, blockBytes * prm.numExecReps);
         cnStatus = TISP_cascadeBiquadHighPrecision_cn_init(prm);
         if (cnStatus == DSPLIB_SUCCESS) {
            cnStatus = TISP_cascadeBiquadHighPrecision_cn_set(prm, prm.staticRawCoeffA);
         }
         for (size_t execRep = 0; (execRep < prm.numExecReps) && (cnStatus == DSPLIB_SUCCESS); execRep++) {
            if ((prm.staticRawCoeffB != NULL) && (execRep == prm.retuneBlock)) {
               cnStatus = TISP_cascadeBiquadHighPrecision_cn_set(prm, prm.staticRawCoeffB);
            }
            if (cnStatus == DSPLIB_SUCCESS) {
               cnStatus =
                   TISP_cascadeBiquadHighPrecision_cn(pIn + (execRep * blockBytes), pOutCn + (execRep * blockBytes));
            }
         }
         if (cnStatus == DSPLIB_SUCCESS) {
            status = TI_compare_mem_2D_float((void *) pOut, (void *) pOutCn, 0, CBHP_TOLERANCE, prm.numChannels,
                                             prm.numExecReps * prm.dataSize, prm.dataPitch, sizeof(DSPLIB_F32));
         }
      }
      else {
         printf("not enough heap for the natural C reference, %zu bytes per output\n", blockBytes * prm.numExecReps);
      }

      free(pOutCn);
      free(cnRawCoeffs);
      free(cnState);
      free(cnCoeffs);
      free(cnHandle);
      cnRawCoeffs = NULL;
      cnState     = NULL;
      cnCoeffs    = NULL;
      cnHandle    = NULL;
   }

   return status;
}

int TISP_cascadeBiquadHighPrecision_d(uint32_t *pProfile)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_cascadeBiquadHighPrecision_testParams_t *prm;
   TISP_cascadeBiquadHighPrecision_testParams_t  currPrm;
   TISP_cascadeBiquadHighPrecision_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_cascadeBiquadHighPrecision");

   FILE *fpOutputCSV = fopen("TISP_cascadeBiquadHighPrecision.csv", "w+");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, Bit Width, Parameters, dataSize, numChannels, numStages, "
                        "enableNchCoeffs, Pass/Fail, SNR, Cold Cycles, Warm Cycles, Warm Cycles WRB\n");

   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   for (tpi = 0; tpi < test_cases; tpi++) {

      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {
         int32_t statusRefVsOpt = TI_TEST_KERNEL_FAIL;
         int32_t comparisonDone = 0;
         int32_t apiFail        = 0;
         double  resultSnr      = 0.0;

         currentTestFail = 0;

         const size_t numSets      = (currPrm.enableNChCoeffs != 0U) ? currPrm.numChannels : 1U;
         const size_t numRawCoeffs = numSets * currPrm.numStages * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS;
         const size_t blockBytes   = static_cast<size_t>(currPrm.dataSize) * currPrm.dataPitch;
         const size_t stateRows    = static_cast<size_t>(currPrm.numStages) * 2U;

         CbhpConfig config;
         config.numStages       = currPrm.numStages;
         config.enableNChCoeffs = (currPrm.enableNChCoeffs != 0U);
         config.sampleRate      = currPrm.sampleRate;
         config.smoothingTimeMs = currPrm.smoothingTimeMs;

         const size_t numCoeffs = CbhpNode::calcCoeffsSize(currPrm.numChannels, config);

         auto pIn        = myL2Heap.allocate64ByteAligned<uint8_t>(blockBytes * currPrm.numExecReps);
         auto pOut       = myL2Heap.allocate64ByteAligned<uint8_t>(blockBytes * currPrm.numExecReps);
         auto pFilterVar = myL2Heap.allocate64ByteAligned<uint8_t>(stateRows * currPrm.filterVarPitch);
         auto pCoeffs    = myL2Heap.allocate64ByteAligned<float>(numCoeffs);

         if (pIn.get() && pOut.get() && pFilterVar.get() && pCoeffs.get()) {

            TI_fillBuffer_float(currPrm.testPattern, 0, pIn.get(), currPrm.staticIn, currPrm.numChannels,
                                currPrm.numExecReps * currPrm.dataSize, currPrm.dataPitch, sizeof(DSPLIB_F32),
                                testPatternString);
            memset(pOut.get(), 0, blockBytes * currPrm.numExecReps);

            /* the node clears the state buffer at construction: start from a non-zero state so that a missing clear
               shows in the output */

            memset(pFilterVar.get(), 0x3F, stateRows * currPrm.filterVarPitch);
            memset(pCoeffs.get(), 0x3F, numCoeffs * sizeof(float));

            const TISP::TISP_BufDesc2D inDesc        = {pIn.get(),
                                                        TISP::Types::kFloat32,
                                                        currPrm.numChannels,
                                                        currPrm.dataSize,
                                                        static_cast<size_t>(currPrm.dataPitch),
                                                        1U};
            const TISP::TISP_BufDesc2D outDesc       = {pOut.get(),
                                                        TISP::Types::kFloat32,
                                                        currPrm.numChannels,
                                                        currPrm.dataSize,
                                                        static_cast<size_t>(currPrm.dataPitch),
                                                        1U};
            const TISP::TISP_BufDesc2D stateDescs[2] = {
                {pFilterVar.get(), TISP::Types::kFloat32, currPrm.numChannels, stateRows,
                 static_cast<size_t>(currPrm.filterVarPitch), 1U},
                {pCoeffs.get(), TISP::Types::kFloat32, numCoeffs, 1U, numCoeffs * sizeof(float), 1U}};

            const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
            const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
            const TISP::TISP_BufDescList states  = {stateDescs, 2U};

            /* Constructor error paths run once per idat case, before the node under test is created */
            if (repCount == 0U) {
               apiFail |= constructorChecks(inputs, outputs, states, config,
                                            static_cast<const float *>(currPrm.staticRawCoeffA), numRawCoeffs, testNum);
            }

            CbhpTunable defaultParams;
            defaultParams.pRawCoeffs = static_cast<float *>(currPrm.staticRawCoeffA);

            /* odd cases retune with kFilterCoeffs, even cases with kAll, so that both paths that apply coefficients
               are checked against the reference output */

            const bool retuneViaAll = ((testNum % 2U) == 0U);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = std::make_unique<CbhpNode>(&inputs, &outputs, &states, &config, &defaultParams,
                                                 "CascadeBiquadHighPrecision", 0, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               fclose(fpOutputCSV);
               TISP::handleAllocator().reset();
               return -1;
            }

            for (size_t execRep = 0; execRep < currPrm.numExecReps; execRep++) {
               if ((currPrm.staticRawCoeffB != NULL) && (execRep == currPrm.retuneBlock)) {
                  TISP::ErrorCtxt setCtx;
                  if (retuneViaAll) {
                     CbhpTunable all;
                     all.pRawCoeffs = static_cast<float *>(currPrm.staticRawCoeffB);
                     all.bypassMode = 0U;
                     (void) k0->setParams(static_cast<uint16_t>(CbhpId::kAll), &all, sizeof(all), setCtx);
                  }
                  else {
                     (void) k0->setParams(static_cast<uint16_t>(CbhpId::kFilterCoeffs), currPrm.staticRawCoeffB,
                                          numRawCoeffs * sizeof(float), setCtx);
                  }
                  if (!setCtx.isSuccess()) {
                     printf("\nError setting coefficients: %s\n", setCtx.getMessage());
                     fclose(fpOutputCSV);
                     k0.reset();
                     TISP::handleAllocator().reset();
                     return -1;
                  }
               }

               TISP::SetAddr_t addr;
               addr.src[0] = pIn.get() + (execRep * blockBytes);
               addr.dst[0] = pOut.get() + (execRep * blockBytes);
               k0->setAddr(addr, TISP::kAddrModeInOut);

               const uint32_t profileId = (execRep == 0U) ? TI_PROFILE_KERNEL_OPT : TI_PROFILE_KERNEL_OPT_WARM;
               TI_profile_start(profileId);
               DSPLIB_asm(" MARK 2");
               k0->exec();
               DSPLIB_asm(" MARK 3");
               TI_profile_stop();
            }

            /* get output to L1D */
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut.get();
            for (uint32_t byteIdx = 0; byteIdx < currPrm.numChannels; byteIdx++) {
               outSum += *pOutTemp;
               pOutTemp++;
            }
            volatileSum = outSum;

            /* Compare the node output and final state with the bit-exact model, and the output with the double
               precision reference */
            if (currPrm.staticOut != NULL) {
               statusRefVsOpt = TI_compare_mem_roi2DStatic_float(
                   (void *) pOut.get(), currPrm.staticOut, 0, CBHP_TOLERANCE, currPrm.numChannels,
                   currPrm.numExecReps * currPrm.dataSize, currPrm.dataPitch, sizeof(DSPLIB_F32));
               if ((statusRefVsOpt == TI_TEST_KERNEL_PASS) && (currPrm.staticFilterVarOut != NULL)) {
                  statusRefVsOpt = TI_compare_mem_roi2DStatic_float(
                      (void *) pFilterVar.get(), currPrm.staticFilterVarOut, 0, CBHP_TOLERANCE, currPrm.numChannels,
                      stateRows, currPrm.filterVarPitch, sizeof(DSPLIB_F32));
               }
               if (currPrm.staticOutFp64 != NULL) {
                  resultSnr = snrDb(pOut.get(), static_cast<const double *>(currPrm.staticOutFp64), currPrm.numChannels,
                                    currPrm.numExecReps * currPrm.dataSize, currPrm.dataPitch);
                  if (resultSnr < CBHP_MIN_SNR_DB) {
                     printf("testNum %d: SNR %.1f dB below %.1f dB\n", testNum, resultSnr, CBHP_MIN_SNR_DB);
                     statusRefVsOpt = TI_TEST_KERNEL_FAIL;
                  }
               }
               if ((repCount == 0U) && (statusRefVsOpt == TI_TEST_KERNEL_PASS)) {
                  statusRefVsOpt = compareWithNaturalC(currPrm, pIn.get(), pOut.get(), numRawCoeffs);
                  if (statusRefVsOpt != TI_TEST_KERNEL_PASS) {
                     printf("testNum %d: natural C comparison failed\n", testNum);
                  }
               }
               comparisonDone = 1;
            }

            /* Node API checks run once per idat case, on the shared or per channel coefficient layout */
            if ((repCount == 0U) && (currPrm.staticRawCoeffA != NULL)) {
               apiFail |=
                   apiChecks(k0.get(), static_cast<const float *>(currPrm.staticRawCoeffA), numRawCoeffs, testNum);
               apiFail |= bypassChecks(k0.get(), pIn.get(), pOut.get(), pFilterVar.get(), currPrm, stateRows, testNum);
               k0.reset();
               TISP::handleAllocator().reset();
               apiFail |= cleanChecks(inputs, outputs, states, config, defaultParams, testNum);
            }

            currentTestFail =
                ((statusRefVsOpt == TI_TEST_KERNEL_FAIL) || (comparisonDone == 0) || (apiFail != 0)) ? 1 : 0;
            fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc,
                    "%s generated input | Data size = %d, numChannels = %d, numStages = %d, enableNChCoeffs = %d, "
                    "numExecReps = %d, SNR = %.1f dB",
                    testPatternString, currPrm.dataSize, currPrm.numChannels, currPrm.numStages,
                    currPrm.enableNChCoeffs, currPrm.numExecReps, resultSnr);

            fprintf(fpOutputCSV,
                    "cascadeBiquadHighPrecision, %d, %d, %d, Data size:%d numChannels:%d numStages:%d "
                    "enableNChCoeffs:%d, %d, %d, %d, %d, %d, %.1f, %d, %d, %d\n",
                    testNum, currPrm.testPattern, 32, currPrm.dataSize, currPrm.numChannels, currPrm.numStages,
                    currPrm.enableNChCoeffs, currPrm.dataSize, currPrm.numChannels, currPrm.numStages,
                    currPrm.enableNChCoeffs, !currentTestFail, resultSnr, pProfile[3 * tpi], pProfile[3 * tpi + 1],
                    pProfile[3 * tpi + 2]);

            TI_profile_add_test(testNum++, currPrm.dataSize * currPrm.numChannels * currPrm.numStages, archCycles,
                                estCycles, currentTestFail, desc);
            k0.reset();
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "dataSize=%d, numChannels=%d, numStages=%d, enableNChCoeffs=%d", currPrm.dataSize,
                    currPrm.numChannels, currPrm.numStages, currPrm.enableNChCoeffs);
            TI_profile_skip_test(desc);
         }
      } // end repetitions
   }    // end idat test cases

   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_cascadeBiquadHighPrecision_d(&pProfile[0]);
}

#ifdef __cplusplus
extern "C" {
#endif
/* Main call for individual test projects */
#if !defined(__ONESHOTTEST) && !defined(RTL_TEST)
int tisp_main()
{
   int fail = 1;

   uint32_t profile[1024 * 3] = {0}; // up to 1024 test supported

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   for (int32_t caseIdx = 0; caseIdx < test_cases; caseIdx++) {
      printf("Test %4d: Cold Cycles = %8d, Warm Cycles = %8d, Warm Cycles WRB = %8d\n", caseIdx, profile[3 * caseIdx],
             profile[3 * caseIdx + 1], profile[3 * caseIdx + 2]);
   }
#endif

   if (fail == 0) {
      printf("Test Pass!\n");
   }
   else {
      printf("Test Fail!\n");
   }

   return fail;
}
#endif
#ifdef __cplusplus
}
#endif
