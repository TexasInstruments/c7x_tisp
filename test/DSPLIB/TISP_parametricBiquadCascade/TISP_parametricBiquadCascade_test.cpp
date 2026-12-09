// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include DSPLIB
#include <dsplib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

// include test data for this kernel
#include "TISP_parametricBiquadCascade_cn.h"
#include "TISP_parametricBiquadCascade_idat.h"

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

DSPLIB_kernelHandle   cnHandle, cnSmoothHandle;
float                *cnCoeffs, *cnState, *cnRawCoeffs, *cnScratch, *cnSmoothState, *cnNatcCoeffs;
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
float                *getCnNatcCoeffs() { return cnNatcCoeffs; }

template <typename T>
std::unique_ptr<TISP::VirtualOp>
TISP_parametricBiquadCascade_createNode(void                                                        *pIn,
                                        void                                                        *pOut,
                                        void                                                        *pState,
                                        void                                                        *pRawCoeffs,
                                        void                                                        *pCoeffs,
                                        void                                                        *pRampState,
                                        size_t                                                       rawCoeffsSize,
                                        size_t                                                       coeffsSize,
                                        size_t                                                       rampStateSize,
                                        size_t                                                       numStates,
                                        size_t                                                       numChannels,
                                        size_t                                                       dataSize,
                                        size_t                                                       strideIn,
                                        size_t                                                       strideOut,
                                        size_t                                                       numStages,
                                        uint32_t                                                     biquadForm,
                                        size_t                                                       stateRows,
                                        bool                                                         enableNChCoeffs,
                                        float                                                        sampleRate,
                                        float                                                        smoothingTime,
                                        const TISP::DSPLIB::ParametricBiquadCascadeTunableParams<T> *pDefaultParams,
                                        TISP::ErrorCtxt                                             &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, numChannels, dataSize, strideIn, 1U};
   const TISP::TISP_BufDesc2D outDesc = {pOut, TISP::ElementDType<T>::value, numChannels, dataSize, strideOut, 1U};
   const TISP::TISP_BufDesc2D stateDescs[4] = {
       {pState, TISP::ElementDType<T>::value, numChannels, numStages * stateRows, numChannels * sizeof(T), 1U},
       {pCoeffs, TISP::ElementDType<T>::value, coeffsSize, 1U, coeffsSize * sizeof(T), 1U},
       {pRawCoeffs, TISP::ElementDType<T>::value, rawCoeffsSize, 1U, rawCoeffsSize * sizeof(T), 1U},
       {pRampState, TISP::ElementDType<T>::value, rampStateSize, 1U, rampStateSize * sizeof(T), 1U}};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDescs[0], numStates};

   TISP::DSPLIB::ParametricBiquadCascadeConfig config;
   config.numStages       = numStages;
   config.biquadForm      = biquadForm;
   config.enableNChCoeffs = enableNChCoeffs;
   config.sampleRate      = sampleRate;
   config.smoothingTime   = smoothingTime;

   return std::make_unique<TISP::DSPLIB::ParametricBiquadCascade<T>>(
       &inputs, &outputs, &states, &config, pDefaultParams, "ParametricBiquadCascade", 0, errorCtx);
}

/* getParams with a null value must fail but still report the size it needs, and a NaN freq, gain or Q of a stage that
 * reads it must be rejected without changing the node's params. Returns true on the expected behaviour. */
static bool TISP_parametricBiquadCascade_checkParamApi(TISP::VirtualOp *k0, size_t numDesigns)
{
   using TunableParams = TISP::DSPLIB::ParametricBiquadCascadeTunableParams<float>;
   TISP::ErrorCtxt errorCtx;

   const uint16_t kBypass = static_cast<uint16_t>(TISP::DSPLIB::ParametricBiquadCascadeParamId::kBypass);
   const uint16_t kFreq   = static_cast<uint16_t>(TISP::DSPLIB::ParametricBiquadCascadeParamId::kFreq);
   const uint16_t kAll    = static_cast<uint16_t>(TISP::DSPLIB::ParametricBiquadCascadeParamId::kAll);

   // Three sets of arrays [type][freq][gain][Q]: the params before, the NaN payload, the params read back
   int32_t      *pTypes = (int32_t *) malloc(3U * numDesigns * sizeof(int32_t));
   float        *pKnobs = (float *) malloc(9U * numDesigns * sizeof(float));
   TunableParams sets[3];
   for (size_t i = 0; i < 3U; i++) {
      sets[i].pFilterType = &pTypes[i * numDesigns];
      sets[i].pFreq       = &pKnobs[(3U * i) * numDesigns];
      sets[i].pGain       = &pKnobs[((3U * i) + 1U) * numDesigns];
      sets[i].pQ          = &pKnobs[((3U * i) + 2U) * numDesigns];
   }
   size_t size = sizeof(TunableParams);
   k0->getParams(kAll, &sets[0], &size, errorCtx);
   errorCtx.reset();

   size          = 0U;
   bool sizePass = !k0->getParams(kBypass, nullptr, &size, errorCtx) && (size == sizeof(uint32_t));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kFreq, nullptr, &size, errorCtx) && (size == (numDesigns * sizeof(float)));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kAll, nullptr, &size, errorCtx) && (size == sizeof(TunableParams));
   errorCtx.reset();
   if (!sizePass) {
      printf("\ngetParams with a null value did not report the required size\n");
   }

   // A peaking EQ reads freq, gain and Q: each set to NaN in turn inside a kAll payload
   bool nanPass = true;
   for (size_t knob = 0; knob < 3U; knob++) {
      sets[1].bypassMode = sets[0].bypassMode;
      for (size_t i = 0; i < numDesigns; i++) {
         sets[1].pFilterType[i] = static_cast<int32_t>(TISP::DSPLIB::ParametricBiquadFilterType::kPeakEq);
         sets[1].pFreq[i]       = 1000.0f;
         sets[1].pGain[i]       = 6.0f;
         sets[1].pQ[i]          = 2.0f;
      }
      float *pNanKnob = (knob == 0U) ? sets[1].pFreq : ((knob == 1U) ? sets[1].pGain : sets[1].pQ);
      pNanKnob[0]     = NAN;
      nanPass         = nanPass && !k0->setParams(kAll, &sets[1], sizeof(TunableParams), errorCtx);
      errorCtx.reset();
   }

   size = sizeof(TunableParams);
   k0->getParams(kAll, &sets[2], &size, errorCtx);
   nanPass = nanPass && errorCtx.isSuccess() && (sets[2].bypassMode == sets[0].bypassMode) &&
             (memcmp(sets[2].pFilterType, sets[0].pFilterType, numDesigns * sizeof(int32_t)) == 0) &&
             (memcmp(sets[2].pFreq, sets[0].pFreq, 3U * numDesigns * sizeof(float)) == 0);
   if (!nanPass) {
      printf("\nNaN params were accepted, or the params changed\n");
   }

   free(pTypes);
   free(pKnobs);
   return sizePass && nanPass;
}

int TISP_parametricBiquadCascade_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_parametricBiquadCascade_testParams_t *prm;
   TISP_parametricBiquadCascade_testParams_t  currPrm;
   TISP_parametricBiquadCascade_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_parametricBiquadCascade");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_parametricBiquadCascade.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "numChannels, dataSize, numStages, Arch cycles, EVM "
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

         currentTestFail          = 0;
         size_t   elemSize        = DSPLIB_sizeof(currPrm.dataType);
         size_t   numChannels     = currPrm.numChannels;
         size_t   dataSize        = currPrm.dataSize;
         size_t   strideIn        = currPrm.strideIn;
         size_t   strideOut       = currPrm.strideOut;
         size_t   numStages       = currPrm.numStages;
         size_t   numBlocks       = currPrm.numBlocks;
         uint32_t enableNChCoeffs = currPrm.enableNChCoeffs;
         size_t   numSets         = (enableNChCoeffs != 0U) ? numChannels : 1U;
         size_t   numDesigns      = numSets * numStages;
         uint32_t bypassMode      = currPrm.bypassMode;
         size_t   inBlockBytes    = dataSize * strideIn;
         size_t   outBlockBytes   = dataSize * strideOut;
         uint32_t biquadForm      = currPrm.biquadForm;
         size_t   formStateRows   = (biquadForm == DSPLIB_BIQUAD_DF1) ? DSPLIB_NUM_STATE_VARS_DF1
                                                                      : DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS;
         size_t   stateRows       = (currPrm.stateRowsPerStage != 0U) ? currPrm.stateRowsPerStage : formStateRows;
         size_t   stateBytes      = numStages * stateRows * numChannels * elemSize;
         size_t   cnStateBytes    = numStages * formStateRows * numChannels * elemSize;
         // The direct forms are compared with the thresholds of the TISP_cascadeBiquad test (absolute 2^-10)
         double log10Tolerance = (biquadForm == TISP::DSPLIB::kParametricBiquadFormHighPrecision) ? 0.001 : 0.0;

         // The initial design, then the update design, each [numSets][numStages]
         int32_t *pStaticType  = (int32_t *) currPrm.staticType;
         float   *pStaticKnobs = (float *) currPrm.staticKnobs;
         int32_t *pInitType    = pStaticType;
         int32_t *pUpdateType  = &pStaticType[numDesigns];
         float   *pInitFreq    = pStaticKnobs;
         float   *pInitGain    = &pStaticKnobs[numDesigns];
         float   *pInitQ       = &pStaticKnobs[2U * numDesigns];
         float   *pUpdateFreq  = &pStaticKnobs[3U * numDesigns];
         float   *pUpdateGain  = &pStaticKnobs[4U * numDesigns];
         float   *pUpdateQ     = &pStaticKnobs[5U * numDesigns];

         // The node's caller-owned arrays start with the initial design
         int32_t *pType = (int32_t *) malloc(numDesigns * sizeof(int32_t));
         float   *pFreq = (float *) malloc(numDesigns * sizeof(float));
         float   *pGain = (float *) malloc(numDesigns * sizeof(float));
         float   *pQ    = (float *) malloc(numDesigns * sizeof(float));
         memcpy(pType, pInitType, numDesigns * sizeof(int32_t));
         memcpy(pFreq, pInitFreq, numDesigns * sizeof(float));
         memcpy(pGain, pInitGain, numDesigns * sizeof(float));
         memcpy(pQ, pInitQ, numDesigns * sizeof(float));

         TISP::DSPLIB::ParametricBiquadCascadeTunableParams<float> defaultParams;
         defaultParams.pFilterType = pType;
         defaultParams.pFreq       = pFreq;
         defaultParams.pGain       = pGain;
         defaultParams.pQ          = pQ;

         // The update at updateBlock: kAll with the update design, or one of its fields, or kBypass
         uint32_t                                                  updateBypassMode = currPrm.updateBypassMode;
         TISP::DSPLIB::ParametricBiquadCascadeTunableParams<float> updateParams;
         updateParams.bypassMode  = updateBypassMode;
         updateParams.pFilterType = pUpdateType;
         updateParams.pFreq       = pUpdateFreq;
         updateParams.pGain       = pUpdateGain;
         updateParams.pQ          = pUpdateQ;
         void  *pUpdateValue      = &updateParams;
         size_t updateSize        = sizeof(updateParams);
         if (currPrm.updateParamId == (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kBypass) {
            pUpdateValue = &updateBypassMode;
            updateSize   = sizeof(updateBypassMode);
         }
         else if (currPrm.updateParamId == (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kFilterType) {
            pUpdateValue = pUpdateType;
            updateSize   = numDesigns * sizeof(int32_t);
         }
         else if ((currPrm.updateParamId >= (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kFreq) &&
                  (currPrm.updateParamId <= (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kQ)) {
            pUpdateValue = &pStaticKnobs[(currPrm.updateParamId - 2U + 3U) * numDesigns];
            updateSize   = numDesigns * sizeof(float);
         }
         else {
            /* kAll */
         }

         // The second update at update2Block goes back to the initial design and bypass mode
         TISP::DSPLIB::ParametricBiquadCascadeTunableParams<float> update2Params = updateParams;
         update2Params.bypassMode                                                = bypassMode;
         update2Params.pFilterType                                               = pInitType;
         update2Params.pFreq                                                     = pInitFreq;
         update2Params.pGain                                                     = pInitGain;
         update2Params.pQ                                                        = pInitQ;

         // The reference: the natural C of the form's kernels, with its own designer
         int32_t cnStatus = 0;
         cnSmoothHandle   = nullptr;
         cnSmoothState    = nullptr;
         if (biquadForm == TISP::DSPLIB::kParametricBiquadFormHighPrecision) {
            DSPLIB_cascadeBiquadHighPrecision_InitArgs cnInitArgs;
            cnInitArgs.numStages       = numStages;
            cnInitArgs.numChannels     = numChannels;
            cnInitArgs.enableNChCoeffs = enableNChCoeffs;
            cnInitArgs.dataSize        = dataSize;
            cnInitArgs.enableSmoothing = (currPrm.smoothingTime > 0.0f) ? 1U : 0U;
            DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(currPrm.dataType, numStages, numChannels,
                                                                 enableNChCoeffs, cnInitArgs.enableSmoothing,
                                                                 &cnCoeffBufParams);
            cnHandle = malloc(DSPLIB_cascadeBiquadHighPrecision_getHandleSize(&cnInitArgs));
         }
         else {
            DSPLIB_cascadeBiquad_InitArgs cnInitArgs;
            cnInitArgs.numStages       = numStages;
            cnInitArgs.numChannels     = numChannels;
            cnInitArgs.enableNChCoeffs = enableNChCoeffs;
            cnInitArgs.dataSize        = dataSize;
            cnInitArgs.biquadForm      = biquadForm;
            DSPLIB_cascadeBiquad_get_coefficientsBufferDesc(currPrm.dataType, numStages, numChannels, biquadForm,
                                                            enableNChCoeffs, &cnCoeffBufParams);
            cnHandle = malloc(DSPLIB_cascadeBiquad_getHandleSize(&cnInitArgs));
            if (currPrm.smoothingTime > 0.0f) {
               DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs cnSmoothInitArgs;
               cnSmoothInitArgs.numStages       = numStages;
               cnSmoothInitArgs.numChannels     = numChannels;
               cnSmoothInitArgs.enableNChCoeffs = enableNChCoeffs;
               cnSmoothInitArgs.outFormat       = DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_OUT_DF;
               DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(currPrm.dataType, numStages, numChannels,
                                                                     enableNChCoeffs, &cnSmoothStateBufParams);
               // A shared design is one row of numStages * 5 floats, written by the ramp as rows of one float
               cnSmoothOutBufParams = cnCoeffBufParams;
               if (enableNChCoeffs == 0U) {
                  cnSmoothOutBufParams.dim_x    = 1U;
                  cnSmoothOutBufParams.dim_y    = numStages * DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_NUM_COEFS;
                  cnSmoothOutBufParams.stride_y = (int32_t) sizeof(float);
               }
               cnSmoothHandle = malloc(DSPLIB_cascadeBiquadCoeffSmoothing_getHandleSize(&cnSmoothInitArgs));
               cnSmoothState  = (float *) calloc(cnSmoothStateBufParams.dim_y * cnSmoothStateBufParams.stride_y, 1);
            }
         }
         cnCoeffs = (float *) calloc(cnCoeffBufParams.dim_y * cnCoeffBufParams.stride_y, 1);
         cnNatcCoeffs =
             (float *) malloc(numDesigns * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS * sizeof(float));
         cnState   = (float *) malloc(cnStateBytes);
         cnScratch = (float *) malloc(dataSize * strideIn);
         cnRawCoeffs =
             (float *) malloc(numDesigns * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS * sizeof(float));

         auto pIn    = myL2Heap.allocate64ByteAligned<uint8_t>(numBlocks * inBlockBytes);
         auto pOut   = myL2Heap.allocate64ByteAligned<uint8_t>(numBlocks * outBlockBytes);
         auto pState = myL2Heap.allocate64ByteAligned<uint8_t>(stateBytes);

         // Kernel coefficients, the designed coefficients (high precision, or a direct form with smoothing) and the
         // ramp state (a direct form with smoothing); the node takes only the ones its config uses (at least 1 float
         // each, so that a case with an invalid config reaches the check it tests)
         TISP::DSPLIB::ParametricBiquadCascadeConfig nodeConfig;
         nodeConfig.numStages       = numStages;
         nodeConfig.biquadForm      = biquadForm;
         nodeConfig.enableNChCoeffs = enableNChCoeffs != 0U;
         nodeConfig.sampleRate      = currPrm.sampleRate;
         nodeConfig.smoothingTime   = currPrm.smoothingTime;
         const size_t rawCoeffsSize =
             TISP::DSPLIB::ParametricBiquadCascade<float>::calcRawCoeffsSize(numChannels, nodeConfig);
         const size_t coeffsSize =
             TISP::DSPLIB::ParametricBiquadCascade<float>::calcCoeffsSize(numChannels, nodeConfig);
         const size_t rampStateSize =
             TISP::DSPLIB::ParametricBiquadCascade<float>::calcRampStateSize(numChannels, nodeConfig);
         const bool   isHighPrecision = (biquadForm == TISP::DSPLIB::kParametricBiquadFormHighPrecision);
         const bool   hasRamp         = !isHighPrecision && (currPrm.smoothingTime > 0.0f);
         const size_t numStates       = 2U + ((isHighPrecision || hasRamp) ? 1U : 0U) + (hasRamp ? 1U : 0U);
         const size_t rawCoeffsAlloc  = (rawCoeffsSize > 0U) ? rawCoeffsSize : 1U;
         const size_t coeffsAlloc     = (coeffsSize > 0U) ? coeffsSize : 1U;
         const size_t rampStateAlloc  = (rampStateSize > 0U) ? rampStateSize : 1U;
         auto         pRawCoeffs      = myL2Heap.allocate64ByteAligned<uint8_t>(rawCoeffsAlloc * sizeof(float));
         auto         pCoeffs         = myL2Heap.allocate64ByteAligned<uint8_t>(coeffsAlloc * sizeof(float));
         auto         pRampState      = myL2Heap.allocate64ByteAligned<uint8_t>(rampStateAlloc * sizeof(float));

         void *pOutCn = (void *) ddrBuffer;
         memset(pOutCn, 0, numBlocks * outBlockBytes);

         /* Only run the test if the buffer allocations fit in the heap */
         if (pIn.get() && pOut.get() && pState.get() && pRawCoeffs.get() && pCoeffs.get() && pRampState.get() &&
             pOutCn) {
            memset(pOut.get(), 0, numBlocks * outBlockBytes);
            for (size_t n = 0; n < numBlocks; n++) {
               // fill input buffer
               TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * inBlockBytes,
                                   (uint8_t *) prm[tpi].staticIn + n * dataSize * numChannels * elemSize, numChannels,
                                   dataSize, strideIn, elemSize, testPatternString);
            }

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = TISP_parametricBiquadCascade_createNode<float>(
                pIn.get(), pOut.get(), pState.get(), pRawCoeffs.get(), pCoeffs.get(), pRampState.get(), rawCoeffsAlloc,
                coeffsAlloc, rampStateAlloc, numStates, numChannels, dataSize, strideIn, strideOut, numStages,
                biquadForm, stateRows, enableNChCoeffs != 0U, currPrm.sampleRate, currPrm.smoothingTime, &defaultParams,
                errorCtx);

            TI_profile_stop();

            if (currPrm.expectError == 1U) {
               // The constructor must reject the design; nothing runs
               if (errorCtx.isSuccess()) {
                  printf("\nTest %d: the constructor accepted a design it must reject\n", testNum);
                  currentTestFail = 1;
               }
               status_nat_vs_opt = TI_TEST_KERNEL_PASS;
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               comparisonDone    = 1;
            }
            else {
               if (!errorCtx.isSuccess()) {
                  printf("\nError creating kernel: %s\n", errorCtx.getMessage());
                  return -1;
               }

               k0->setParams(static_cast<uint16_t>(TISP::DSPLIB::ParametricBiquadCascadeParamId::kBypass), &bypassMode,
                             sizeof(bypassMode), errorCtx);

               if (!errorCtx.isSuccess()) {
                  printf("\nError setting bypass mode: %s\n", errorCtx.getMessage());
                  return -1;
               }

               // initialize set function parameters
               TISP::SetAddr_t     kAddr;
               TISP::SetAddrMode_t kAddrMode = TISP::kAddrModeInOut;

               for (size_t n = 0; n < numBlocks; n++) {
                  if ((currPrm.updateBlock != 0U) && (n == currPrm.updateBlock)) {
                     bool accepted = k0->setParams(static_cast<uint16_t>(currPrm.updateParamId), pUpdateValue,
                                                   updateSize, errorCtx);
                     if (accepted == (currPrm.expectError == 2U)) {
                        printf("\nTest %d: update %s, expected %s: %s\n", testNum, accepted ? "accepted" : "rejected",
                               (currPrm.expectError == 2U) ? "rejected" : "accepted", errorCtx.getMessage());
                        currentTestFail = 1;
                     }
                     errorCtx.reset();
                  }
                  if ((currPrm.update2Block != 0U) && (n == currPrm.update2Block)) {
                     if (!k0->setParams(static_cast<uint16_t>(TISP::DSPLIB::ParametricBiquadCascadeParamId::kAll),
                                        &update2Params, sizeof(update2Params), errorCtx)) {
                        printf("\nError updating params: %s\n", errorCtx.getMessage());
                        return -1;
                     }
                  }

                  // set address for block to process
                  kAddr.src[0] = (uint8_t *) pIn.get() + n * inBlockBytes;
                  kAddr.dst[0] = (uint8_t *) pOut.get() + n * outBlockBytes;
                  k0->setAddr(kAddr, kAddrMode);

                  // first block cold, last block warm with write-back, the others warm
                  const uint32_t profileId = (n == 0U)                 ? TI_PROFILE_KERNEL_OPT
                                             : ((n + 1U) == numBlocks) ? TI_PROFILE_KERNEL_OPT_WARMWRB
                                                                       : TI_PROFILE_KERNEL_OPT_WARM;
                  if (profileId == TI_PROFILE_KERNEL_OPT_WARM) {
                     TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);
                  }
                  TI_profile_start(profileId);

                  // Execute the kernel
                  k0->exec();

                  TI_profile_stop();
               }

               // get output to L1D
               int16_t outSum   = 0;
               int8_t *pOutTemp = (int8_t *) pOut.get(); // treat output as bytes to be data type agnostic
               for (k = 0; k < numBlocks * outBlockBytes; k++) {
                  outSum += *pOutTemp;
                  pOutTemp++;
               }

               // dummy store of outSum to insure that the compiler does not remove it.
               volatileSum = outSum;

               // Reference: same design, same updates, the kernel's natural C
               cnStatus = (int32_t) TISP_parametricBiquadCascade_cn_init(numStages, numChannels, enableNChCoeffs,
                                                                         dataSize, strideIn, currPrm.sampleRate,
                                                                         currPrm.smoothingTime, biquadForm);
               cnStatus |=
                   TISP_parametricBiquadCascade_cn_set(pInitType, pInitFreq, pInitGain, pInitQ, numSets, numStages,
                                                       currPrm.sampleRate, biquadForm, currPrm.smoothingTime);
               if (cnStatus != 0) {
                  printf("\nTest %d: the reference rejected the initial design\n", testNum);
                  currentTestFail = 1;
               }
               // Bypass of the reference; switching it on clears the filter state, as the node does
               uint32_t cnBypassMode = bypassMode;
               for (size_t n = 0; n < numBlocks; n++) {
                  uint32_t nextBypassMode = cnBypassMode;
                  if ((currPrm.updateBlock != 0U) && (n == currPrm.updateBlock)) {
                     // The fields the update does not set keep the initial design
                     const uint32_t id       = currPrm.updateParamId;
                     const bool     all      = (id == (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kAll);
                     int32_t        rejected = 0;
                     if (id != (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kBypass) {
                        rejected = TISP_parametricBiquadCascade_cn_set(
                            (all || (id == 1U)) ? pUpdateType : pInitType,
                            (all || (id == 2U)) ? pUpdateFreq : pInitFreq,
                            (all || (id == 3U)) ? pUpdateGain : pInitGain, (all || (id == 4U)) ? pUpdateQ : pInitQ,
                            numSets, numStages, currPrm.sampleRate, biquadForm, currPrm.smoothingTime);
                     }
                     if ((rejected != 0) != (currPrm.expectError == 2U)) {
                        printf("\nTest %d: the reference %s the update\n", testNum, rejected ? "rejected" : "accepted");
                        currentTestFail = 1;
                     }
                     if ((rejected == 0) &&
                         (all || (id == (uint32_t) TISP::DSPLIB::ParametricBiquadCascadeParamId::kBypass))) {
                        nextBypassMode = updateBypassMode;
                     }
                  }
                  if ((currPrm.update2Block != 0U) && (n == currPrm.update2Block)) {
                     cnStatus |= TISP_parametricBiquadCascade_cn_set(pInitType, pInitFreq, pInitGain, pInitQ, numSets,
                                                                     numStages, currPrm.sampleRate, biquadForm,
                                                                     currPrm.smoothingTime);
                     nextBypassMode = bypassMode;
                  }
                  if ((cnBypassMode == 0U) && (nextBypassMode != 0U)) {
                     memset(getCnState(), 0, cnStateBytes);
                  }
                  cnBypassMode = nextBypassMode;
                  if (cnBypassMode != 0U) {
                     // bypass copies the input to the output and leaves the filter alone
                     for (size_t i = 0; i < dataSize; i++) {
                        memcpy((uint8_t *) pOutCn + n * outBlockBytes + i * strideOut,
                               pIn.get() + n * inBlockBytes + i * strideIn, numChannels * elemSize);
                     }
                  }
                  else {
                     TISP_parametricBiquadCascade_cn(
                         pIn.get() + n * inBlockBytes, (uint8_t *) pOutCn + n * outBlockBytes, strideIn, strideOut,
                         numChannels, dataSize, numStages, enableNChCoeffs, biquadForm, currPrm.smoothingTime);
                  }
               }

               status_nat_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  status_nat_vs_opt &= TI_compare_mem_2D_float(
                      (void *) (pOut.get() + n * outBlockBytes), (void *) ((uint8_t *) pOutCn + n * outBlockBytes),
                      log10Tolerance, (double) powf(2, -10), numChannels, dataSize, strideOut, elemSize);
               }

               comparisonDone = 1;
               if (currPrm.staticOut != nullptr) {
                  status_ref_vs_opt = TI_TEST_KERNEL_PASS;
                  for (size_t n = 0; n < numBlocks; n++) {
                     status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                         (void *) (pOut.get() + n * outBlockBytes),
                         (void *) ((uint8_t *) currPrm.staticOut + n * dataSize * numChannels * elemSize),
                         log10Tolerance, (double) powf(2, -10), numChannels, dataSize, strideOut,
                         numChannels * elemSize, elemSize);
                  }
               }
               else {
                  /* Set to pass since it wasn't supposed to run. */
                  status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               }
               // after the output checks, so that a rejected-param failure cannot change the frames compared above
               if (!TISP_parametricBiquadCascade_checkParamApi(k0.get(), numDesigns)) {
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

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc, "%s generated input | Data size=%d ", testPatternString, DSPLIB_sizeof(currPrm.dataType));

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_parametricBiquadCascade, %d, %d,  "
                    "%d, %d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.numChannels, currPrm.dataSize, currPrm.numStages, archCycles,
                    pProfile[3 * tpi + 1], ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles),
                    !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.numChannels * currPrm.dataSize, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, numChannels=%d, dataSize=%d", DSPLIB_sizeof(currPrm.dataType),
                    currPrm.numChannels, currPrm.dataSize);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?

         // release the node's arrays and the reference state of this test case
         free(pType);
         free(pFreq);
         free(pGain);
         free(pQ);
         free(cnHandle);
         free(cnCoeffs);
         free(cnState);
         free(cnRawCoeffs);
         free(cnScratch);
         free(cnSmoothHandle);
         free(cnSmoothState);
         free(cnNatcCoeffs);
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
   return TISP_parametricBiquadCascade_d(&pProfile[0], 0);
}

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
   return 0;
}

#ifdef __cplusplus
}
#endif
