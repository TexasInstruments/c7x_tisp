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
#include "TISP_linkwitzRileyFilter_cn.h"
#include "TISP_linkwitzRileyFilter_idat.h"
#include "common/DSPLIB_bufParams.h"

#include <algorithm>
#include <cmath>

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2 MB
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

DSPLIB_kernelHandle   cnHandle, cnSmoothHandle;
float                *cnCoeffs, *cnState, *cnRawCoeffs, *cnScratch, *cnSmoothState;
DSPLIB_bufParams2D_t  cnCoeffBufParams, cnSmoothStateBufParams, cnSmoothOutBufParams;
DSPLIB_kernelHandle   getCnHandle() { return cnHandle; }
float                *getCnCoeffs() { return cnCoeffs; }
float                *getCnState() { return cnState; }
float                *getCnRawCoeffs() { return cnRawCoeffs; }
float                *getCnScratch() { return cnScratch; }
DSPLIB_bufParams2D_t *getCnCoeffBufParams() { return &cnCoeffBufParams; }
DSPLIB_kernelHandle   getCnSmoothHandle() { return cnSmoothHandle; }
float                *getCnSmoothState() { return cnSmoothState; }
DSPLIB_bufParams2D_t *getCnSmoothStateBufParams() { return &cnSmoothStateBufParams; }
DSPLIB_bufParams2D_t *getCnSmoothOutBufParams() { return &cnSmoothOutBufParams; }

/* Number of node runs of the idat test cases: a case with biquadForm 0 runs once per form */
static int32_t numRuns = 0;

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_linkwitzRileyFilter_createNode(void            *pIn,
                                                                     void            *pOut,
                                                                     void            *pState,
                                                                     void            *pCoeffs,
                                                                     void            *pRampState,
                                                                     size_t           stateRows,
                                                                     size_t           widthIn,
                                                                     size_t           heightIn,
                                                                     size_t           strideIn,
                                                                     size_t           strideOut,
                                                                     uint8_t          isInterleave,
                                                                     float            sampleRate,
                                                                     uint32_t         order,
                                                                     uint32_t         biquadForm,
                                                                     float            smoothingTime,
                                                                     float            cutoff,
                                                                     uint32_t         filterType,
                                                                     TISP::ErrorCtxt &errorCtx)
{
   TISP::DSPLIB::LinkwitzRileyFilterConfig config;
   config.sampleRate    = sampleRate;
   config.order         = order;
   config.biquadForm    = biquadForm;
   config.smoothingTime = smoothingTime;

   TISP::DSPLIB::LinkwitzRileyFilterTunableParams<T> defaultParams;
   defaultParams.cutoff     = cutoff;
   defaultParams.filterType = filterType;

   // [2] ramp state only for a direct form with smoothingTime > 0
   const size_t coeffsSize    = TISP::DSPLIB::LinkwitzRileyFilter<T>::calcCoeffsSize(widthIn, config);
   const size_t rampStateSize = TISP::DSPLIB::LinkwitzRileyFilter<T>::calcRampStateSize(widthIn, config);

   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, isInterleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut,        TISP::ElementDType<T>::value, widthIn, heightIn, strideOut,
                                         isInterleave};
   const TISP::TISP_BufDesc2D stateDescs[3] = {
       {pState, TISP::ElementDType<T>::value, widthIn, stateRows, widthIn * sizeof(T), 1U},
       {pCoeffs, TISP::ElementDType<T>::value, coeffsSize, 1U, coeffsSize * sizeof(T), 1U},
       {pRampState, TISP::ElementDType<T>::value, rampStateSize, 1U, rampStateSize * sizeof(T), 1U}};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDescs[0], (rampStateSize > 0U) ? 3U : 2U};

   return std::make_unique<TISP::DSPLIB::LinkwitzRileyFilter<T>>(&inputs, &outputs, &states, &config, &defaultParams,
                                                                 "LinkwitzRileyFilter", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_linkwitzRileyFilter_createKernelObject(void            *pIn,
                                                                             void            *pOut,
                                                                             void            *pState,
                                                                             void            *pCoeffs,
                                                                             void            *pRampState,
                                                                             size_t           stateRows,
                                                                             size_t           widthIn,
                                                                             size_t           heightIn,
                                                                             size_t           strideIn,
                                                                             size_t           strideOut,
                                                                             uint8_t          isInterleave,
                                                                             float            sampleRate,
                                                                             uint32_t         order,
                                                                             uint32_t         biquadForm,
                                                                             float            smoothingTime,
                                                                             float            cutoff,
                                                                             uint32_t         filterType,
                                                                             uint32_t         dataType,
                                                                             TISP::ErrorCtxt &errorCtx)
{
   if (dataType == DSPLIB_FLOAT32) {
      return TISP_linkwitzRileyFilter_createNode<float>(pIn, pOut, pState, pCoeffs, pRampState, stateRows, widthIn,
                                                        heightIn, strideIn, strideOut, isInterleave, sampleRate, order,
                                                        biquadForm, smoothingTime, cutoff, filterType, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_linkwitzRileyFilter_createKernelObject",
                                        "unsupported data type for LinkwitzRileyFilter kernel");
      return nullptr;
   }
}

/* getParams with a null value must fail but still report the size it needs, and a NaN cutoff, alone or inside a kAll
 * payload, must be rejected without changing the node's params. Returns true on the expected behaviour. */
static bool TISP_linkwitzRileyFilter_checkParamApi(TISP::VirtualOp *k0)
{
   using TunableParams = TISP::DSPLIB::LinkwitzRileyFilterTunableParams<float>;
   TISP::ErrorCtxt errorCtx;
   TunableParams   before;
   size_t          size = sizeof(before);

   const uint16_t kBypass = static_cast<uint16_t>(TISP::DSPLIB::LinkwitzRileyFilterParamId::kBypass);
   const uint16_t kCutoff = static_cast<uint16_t>(TISP::DSPLIB::LinkwitzRileyFilterParamId::kCutoff);
   const uint16_t kAll    = static_cast<uint16_t>(TISP::DSPLIB::LinkwitzRileyFilterParamId::kAll);
   k0->getParams(kAll, &before, &size, errorCtx);
   errorCtx.reset();

   size          = 0U;
   bool sizePass = !k0->getParams(kBypass, nullptr, &size, errorCtx) && (size == sizeof(uint32_t));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kCutoff, nullptr, &size, errorCtx) && (size == sizeof(float));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kAll, nullptr, &size, errorCtx) && (size == sizeof(TunableParams));
   errorCtx.reset();
   if (!sizePass) {
      printf("\ngetParams with a null value did not report the required size\n");
   }

   // NaN cutoff, alone and inside kAll
   float notANum = NAN;
   bool  nanPass = !k0->setParams(kCutoff, &notANum, sizeof(notANum), errorCtx);
   errorCtx.reset();
   TunableParams params;
   size = sizeof(params);
   k0->getParams(kAll, &params, &size, errorCtx);
   params.cutoff = NAN;
   nanPass       = nanPass && errorCtx.isSuccess() && !k0->setParams(kAll, &params, sizeof(params), errorCtx);
   errorCtx.reset();

   TunableParams readBack;
   size = sizeof(readBack);
   k0->getParams(kAll, &readBack, &size, errorCtx);
   nanPass = nanPass && errorCtx.isSuccess() && (memcmp(&readBack, &before, sizeof(before)) == 0);
   if (!nanPass) {
      printf("\nNaN params were accepted, or the params changed\n");
   }
   return sizePass && nanPass;
}

/* Sets the update of the test case with kAll when it is due before block n. Returns true when the node accepts or
 * rejects it as the test case expects. */
static bool
TISP_linkwitzRileyFilter_applyUpdate(TISP::VirtualOp *k0, const TISP_linkwitzRileyFilter_testParams_t &prm, size_t n)
{
   bool pass = true;
   if ((prm.updateBlock != 0U) && (prm.updateBlock == n)) {
      TISP::DSPLIB::LinkwitzRileyFilterTunableParams<float> params;
      params.cutoff     = prm.updateCutoff;
      params.filterType = prm.updateFilterType;
      params.bypassMode = prm.updateBypassMode;

      TISP::ErrorCtxt errorCtx;
      const bool      accepted = k0->setParams(static_cast<uint16_t>(TISP::DSPLIB::LinkwitzRileyFilterParamId::kAll),
                                               &params, sizeof(params), errorCtx);
      if (accepted == (prm.expectError == 2U)) {
         printf("\nupdate was %s: %s\n", accepted ? "accepted" : "rejected", errorCtx.getMessage());
         pass = false;
      }
   }
   return pass;
}

int TISP_linkwitzRileyFilter_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   int32_t  run = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_linkwitzRileyFilter_testParams_t *prm;
   TISP_linkwitzRileyFilter_testParams_t  currPrm;
   TISP_linkwitzRileyFilter_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_linkwitzRileyFilter");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_linkwitzRileyFilter.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "WidthIn, HeightIn, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   /* A test case with biquadForm 0 runs on every form against the same float64 reference: DF2 with the test ID, high
    * precision with ID + 2000, DF1 with ID + 3000 and TDF2 with ID + 4000. A test case with a cutoff or type update
    * runs on its own form, against the model of that form's kernel. */
   const uint32_t kForms[4] = {static_cast<uint32_t>(DSPLIB_BIQUAD_DF2), TISP::DSPLIB::kLinkwitzRileyFormHighPrecision,
                               static_cast<uint32_t>(DSPLIB_BIQUAD_DF1), static_cast<uint32_t>(DSPLIB_BIQUAD_TDF2)};
   const uint32_t kIdOffsets[4] = {0U, 2000U, 3000U, 4000U};

   for (tpi = 0; tpi < test_cases; tpi++) {
      currPrm                 = prm[tpi];
      const uint32_t numForms = (currPrm.biquadForm == 0U) ? 4U : 1U;

      for (uint32_t form = 0U; form < numForms; form++) {
         const uint32_t biquadForm = (currPrm.biquadForm == 0U) ? kForms[form] : currPrm.biquadForm;
         numReps                   = currPrm.numReps;
         testNum                   = currPrm.testID + ((currPrm.biquadForm == 0U) ? kIdOffsets[form] : 0U);

         for (repCount = 0; repCount < numReps; repCount++) {
            int32_t status_nat_vs_opt = TI_TEST_KERNEL_FAIL;
            int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
            int32_t cnStatus          = 0;

            /* Sometimes, depending on certain compile flags, the test will be
             * marked PASS even if no comparison is done. This flag is to detect
             * if a comparison was done or not                                   */
            int32_t comparisonDone = 0;

            currentTestFail       = 0;
            size_t   dataSize     = DSPLIB_sizeof(currPrm.dataType);
            size_t   strideIn     = currPrm.strideInElements;
            size_t   strideOut    = currPrm.strideOutElements;
            size_t   isInterleave = currPrm.isInterleave;
            size_t   numBlocks    = currPrm.numBlocks;
            size_t   widthIn      = currPrm.widthIn;
            size_t   heightIn     = currPrm.heightIn;
            uint32_t bypassMode   = currPrm.bypassMode;
            // Interleaved: one column per channel
            if (isInterleave == 1) {
               widthIn  = currPrm.heightIn;
               heightIn = currPrm.widthIn;
            }
            else {
               widthIn  = currPrm.widthIn;
               heightIn = currPrm.heightIn;
            }
            const size_t numStages = 2U * (((currPrm.order / 2U) + 1U) / 2U);
            const size_t stateRows = numStages * ((biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                                      ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                                      : static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF2));
            TISP::DSPLIB::LinkwitzRileyFilterConfig sizeConfig;
            sizeConfig.order         = currPrm.order;
            sizeConfig.biquadForm    = biquadForm;
            sizeConfig.smoothingTime = currPrm.smoothingTime;

            size_t inputSize  = numBlocks * heightIn * strideIn;
            size_t outputSize = numBlocks * heightIn * strideOut;
            // At least one element: a zero-size allocation fails and would skip the test
            size_t       stateSize = std::max<size_t>(stateRows * widthIn, 1U) * dataSize;
            const size_t coeffsSize =
                std::max<size_t>(TISP::DSPLIB::LinkwitzRileyFilter<float>::calcCoeffsSize(widthIn, sizeConfig), 1U) *
                dataSize;
            const size_t rampStateSize =
                std::max<size_t>(TISP::DSPLIB::LinkwitzRileyFilter<float>::calcRampStateSize(widthIn, sizeConfig), 1U) *
                dataSize;

            // The reference: the natural C of the form's kernels, with its own designer
            const size_t cnStateVars  = (biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                            ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                            : static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS);
            const size_t cnStateBytes = numStages * cnStateVars * widthIn * dataSize;
            cnSmoothHandle            = nullptr;
            cnSmoothState             = nullptr;
            if (biquadForm == TISP::DSPLIB::kLinkwitzRileyFormHighPrecision) {
               DSPLIB_cascadeBiquadHighPrecision_InitArgs cnInitArgs;
               cnInitArgs.numStages       = numStages;
               cnInitArgs.numChannels     = widthIn;
               cnInitArgs.enableNChCoeffs = 0U;
               cnInitArgs.dataSize        = heightIn;
               cnInitArgs.enableSmoothing = (currPrm.smoothingTime > 0.0f) ? 1U : 0U;
               DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(currPrm.dataType, numStages, widthIn, 0U,
                                                                    cnInitArgs.enableSmoothing, &cnCoeffBufParams);
               cnHandle = malloc(DSPLIB_cascadeBiquadHighPrecision_getHandleSize(&cnInitArgs));
            }
            else {
               DSPLIB_cascadeBiquad_InitArgs cnInitArgs;
               cnInitArgs.numStages       = numStages;
               cnInitArgs.numChannels     = widthIn;
               cnInitArgs.enableNChCoeffs = 0U;
               cnInitArgs.dataSize        = heightIn;
               cnInitArgs.biquadForm      = biquadForm;
               DSPLIB_cascadeBiquad_get_coefficientsBufferDesc(currPrm.dataType, numStages, widthIn, biquadForm, 0U,
                                                               &cnCoeffBufParams);
               cnHandle = malloc(DSPLIB_cascadeBiquad_getHandleSize(&cnInitArgs));
               if (currPrm.smoothingTime > 0.0f) {
                  DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs cnSmoothInitArgs;
                  cnSmoothInitArgs.numStages       = numStages;
                  cnSmoothInitArgs.numChannels     = widthIn;
                  cnSmoothInitArgs.enableNChCoeffs = 0U;
                  cnSmoothInitArgs.outFormat       = DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_OUT_DF;
                  DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(currPrm.dataType, numStages, widthIn, 0U,
                                                                        &cnSmoothStateBufParams);
                  // A shared design is one row of numStages * 5 floats, written by the ramp as rows of one float
                  cnSmoothOutBufParams          = cnCoeffBufParams;
                  cnSmoothOutBufParams.dim_x    = 1U;
                  cnSmoothOutBufParams.dim_y    = numStages * DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_NUM_COEFS;
                  cnSmoothOutBufParams.stride_y = (int32_t) sizeof(float);
                  cnSmoothHandle = malloc(DSPLIB_cascadeBiquadCoeffSmoothing_getHandleSize(&cnSmoothInitArgs));
                  cnSmoothState  = (float *) calloc(cnSmoothStateBufParams.dim_y * cnSmoothStateBufParams.stride_y, 1);
               }
            }
            cnCoeffs                      = (float *) calloc(cnCoeffBufParams.dim_y * cnCoeffBufParams.stride_y, 1);
            cnState                       = (float *) malloc(cnStateBytes);
            cnScratch                     = (float *) malloc(heightIn * strideIn);
            const size_t cnRawCoeffsElems = numStages * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS;
            cnRawCoeffs                   = (float *) malloc(cnRawCoeffsElems * sizeof(float));

            auto pIn        = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
            auto pOut       = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);
            auto pState     = myL2Heap.allocate64ByteAligned<uint8_t>(stateSize);
            auto pCoeffs    = myL2Heap.allocate64ByteAligned<uint8_t>(coeffsSize);
            auto pRampState = myL2Heap.allocate64ByteAligned<uint8_t>(rampStateSize);

            /* Only run the test if the buffer allocations fit in the heap */
            if (pIn.get() && pOut.get() && pState.get() && pCoeffs.get() && pRampState.get()) {
               for (size_t n = 0; n < numBlocks; n++) {
                  // fill input buffer
                  TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * heightIn * strideIn,
                                      prm[tpi].staticIn0 + n * heightIn * widthIn * dataSize, widthIn, heightIn,
                                      strideIn, dataSize, testPatternString);
               }
               memset(pOut.get(), 0, outputSize);
               memset(pState.get(), 0, stateSize);

               TI_profile_start(TI_PROFILE_KERNEL_INIT);

               TISP::ErrorCtxt errorCtx;
               auto            k0 = TISP_linkwitzRileyFilter_createKernelObject(
                              pIn.get(), pOut.get(), pState.get(), pCoeffs.get(), pRampState.get(), stateRows, widthIn, heightIn,
                              strideIn, strideOut, static_cast<uint8_t>(isInterleave), currPrm.samplingRate, currPrm.order,
                              biquadForm, currPrm.smoothingTime, currPrm.cutoff, currPrm.filterType, currPrm.dataType, errorCtx);

               if (!errorCtx.isSuccess()) {
                  TI_profile_stop();
                  // comparisonDone stays 0, so the test fails and the buffers are still freed below
                  printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               }
               else {
                  k0->setParams(static_cast<uint16_t>(TISP::DSPLIB::LinkwitzRileyFilterParamId::kBypass), &bypassMode,
                                sizeof(bypassMode), errorCtx);

                  if (!errorCtx.isSuccess()) {
                     printf("\nError setting bypass mode: %s\n", errorCtx.getMessage());
                     currentTestFail = 1;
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

                  TI_profile_start(TI_PROFILE_KERNEL_OPT);

                  // Execute the kernel
                  k0->exec();

                  TI_profile_stop();

                  /* The following for loop is to call kernel repeatedly so as to
                   * train the branch predictor                                   */

                  for (size_t n = 1; (n + 1) < numBlocks; n++) {

                     if (!TISP_linkwitzRileyFilter_applyUpdate(k0.get(), currPrm, n)) {
                        currentTestFail = 1;
                     }

                     // set address for block to process
                     kAddrMode    = TISP::kAddrModeInOut;
                     kAddr.src[0] = (uint8_t *) pIn.get() + n * heightIn * strideIn;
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

                  // dummy store of outSum to ensure that the compiler does not remove it.
                  volatileSum = outSum;

                  if (numBlocks != 1) {
                     if (!TISP_linkwitzRileyFilter_applyUpdate(k0.get(), currPrm, numBlocks - 1)) {
                        currentTestFail = 1;
                     }

                     // set address for block to process
                     kAddrMode    = TISP::kAddrModeInOut;
                     kAddr.src[0] = (uint8_t *) pIn.get() + (numBlocks - 1) * heightIn * strideIn;
                     kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * heightIn * strideOut;
                     k0->setAddr(kAddr, kAddrMode);

                     // run warm instruction cache test
                     TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

                     // Execute the kernel
                     k0->exec();

                     TI_profile_stop();
                  }

                  // Reference: same design, same update, the kernel's natural C
                  void *pOutCn = malloc(outputSize);
                  cnStatus     = (int32_t) TISP_linkwitzRileyFilter_cn_init(
                          numStages, widthIn, heightIn, strideIn, currPrm.samplingRate, currPrm.smoothingTime, biquadForm);
                  cnStatus |= TISP_linkwitzRileyFilter_cn_set(currPrm.cutoff, currPrm.filterType, currPrm.order,
                                                              currPrm.samplingRate, biquadForm, currPrm.smoothingTime);
                  if (cnStatus != 0) {
                     printf("\nTest %d: the reference rejected the initial design\n", testNum);
                  }
                  // Bypass of the reference; leaving it clears the filter state, as the node does
                  uint32_t cnBypassMode = bypassMode;
                  for (size_t n = 0; (n < numBlocks) && (pOutCn != nullptr); n++) {
                     if ((currPrm.updateBlock != 0U) && (n == currPrm.updateBlock)) {
                        int32_t rejected = 1;
                        if (currPrm.updateBypassMode <= 1U) {
                           rejected = TISP_linkwitzRileyFilter_cn_set(currPrm.updateCutoff, currPrm.updateFilterType,
                                                                      currPrm.order, currPrm.samplingRate, biquadForm,
                                                                      currPrm.smoothingTime);
                        }
                        if ((rejected != 0) != (currPrm.expectError == 2U)) {
                           printf("\nTest %d: the reference %s the update\n", testNum,
                                  (rejected != 0) ? "rejected" : "accepted");
                           currentTestFail = 1;
                        }
                        if (rejected == 0) {
                           if ((cnBypassMode != 0U) && (currPrm.updateBypassMode == 0U)) {
                              memset(getCnState(), 0, cnStateBytes);
                           }
                           cnBypassMode = currPrm.updateBypassMode;
                        }
                     }
                     if (cnBypassMode != 0U) {
                        // bypass copies the input to the output and leaves the filter alone
                        for (size_t i = 0; i < heightIn; i++) {
                           memcpy((uint8_t *) pOutCn + n * heightIn * strideOut + i * strideOut,
                                  pIn.get() + n * heightIn * strideIn + i * strideIn, widthIn * dataSize);
                        }
                     }
                     else {
                        TISP_linkwitzRileyFilter_cn(pIn.get() + n * heightIn * strideIn,
                                                    (uint8_t *) pOutCn + n * heightIn * strideOut, strideIn, strideOut,
                                                    widthIn, heightIn, biquadForm, currPrm.smoothingTime);
                     }
                  }

                  // The direct forms are compared with the thresholds of the TISP_cascadeBiquad test (absolute 2^-10)
                  const bool   isHighPrecision = (biquadForm == TISP::DSPLIB::kLinkwitzRileyFormHighPrecision);
                  const double log10Tolerance  = isHighPrecision ? 0.001 : 0.0;
                  status_nat_vs_opt            = (pOutCn != nullptr) ? TI_TEST_KERNEL_PASS : TI_TEST_KERNEL_FAIL;
                  for (size_t n = 0; (n < numBlocks) && (pOutCn != nullptr); n++) {
                     status_nat_vs_opt &= TI_compare_mem_2D_float(
                         (void *) (pOut.get() + n * heightIn * strideOut),
                         (void *) ((uint8_t *) pOutCn + n * heightIn * strideOut), log10Tolerance,
                         (double) powf(2, -10), widthIn, heightIn, strideOut, dataSize);
                  }
                  free(pOutCn);

                  comparisonDone = 1;
                  if (currPrm.staticOut != nullptr) {
                     status_ref_vs_opt = TI_TEST_KERNEL_PASS;
                     for (size_t n = 0; n < numBlocks; n++) {
                        status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                            (void *) pOut.get() + n * heightIn * strideOut,
                            (void *) currPrm.staticOut + n * widthIn * heightIn * dataSize, 0.001,
                            (double) powf(2, -10), widthIn, heightIn, strideOut, widthIn * dataSize, dataSize);
                     }
                  }
                  else {
                     /* Set to pass since it wasn't supposed to run. */
                     status_ref_vs_opt = TI_TEST_KERNEL_PASS;
                  }

                  // After the output checks, so it cannot change the compared blocks
                  if (!TISP_linkwitzRileyFilter_checkParamApi(k0.get())) {
                     currentTestFail = 1;
                  }
               }
               /* Set the 'fail' flag based on test vector comparison results */

               currentTestFail =
                   ((status_nat_vs_opt == TI_TEST_KERNEL_FAIL) || (status_ref_vs_opt == TI_TEST_KERNEL_FAIL) ||
                    (cnStatus != 0) || (comparisonDone == 0) || (currentTestFail == 1))
                       ? 1
                       : 0;

               fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

               pProfile[3 * run]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
               pProfile[3 * run + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
               pProfile[3 * run + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

               sprintf(desc, "%s generated input | Data size=%d, biquadForm=%d, order=%d, filterType=%d",
                       testPatternString, DSPLIB_sizeof(currPrm.dataType), biquadForm, currPrm.order,
                       currPrm.filterType);

               // write to CSV, must happen prior to write to screen because
               // TI_profile_formula_add clears values in counters
               fprintf(fpOutputCSV,
                       "TISP_linkwitzRileyFilter, %d, %d,  "
                       "%d, %d, %lu, %d, %.2f, %d\n",
                       testNum, currPrm.testPattern, currPrm.widthIn, currPrm.heightIn, archCycles,
                       pProfile[3 * run + 1], 0.0, !currentTestFail);

               run++;
               TI_profile_add_test(testNum, currPrm.widthIn * currPrm.heightIn, archCycles, estCycles, currentTestFail,
                                   desc);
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
            free(cnHandle);
            free(cnCoeffs);
            free(cnState);
            free(cnRawCoeffs);
            free(cnScratch);
            free(cnSmoothHandle);
            free(cnSmoothState);
         } // end repetitions
      }    // end forms
   }       // end idat test cases

   numRuns = run;

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_linkwitzRileyFilter_d(&pProfile[0], 0);
}

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[1024 * 3]; // a test case with biquadForm 0 takes one entry per form

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   if (fail == 0)
      printf("Test Pass!\n");
   else
      printf("Test Fail!\n");

   int i;
   for (i = 0; i < numRuns; i++) {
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
