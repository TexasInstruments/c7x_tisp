// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_linkwitzRileyFilter_cn.h"
#include <cmath>

// Reference state, owned by the test: the natural C handle of DSPLIB_cascadeBiquadHighPrecision or DSPLIB_cascadeBiquad
// (biquadForm), its coefficient buffer, its filter state and the designed coefficients passed to set; for a direct form
// with smoothingTime > 0 the natural C handle of DSPLIB_cascadeBiquadCoeffSmoothing and its state
DSPLIB_kernelHandle   getCnHandle();
float                *getCnCoeffs();
float                *getCnState();
float                *getCnRawCoeffs();
float                *getCnScratch();
DSPLIB_bufParams2D_t *getCnCoeffBufParams();
DSPLIB_kernelHandle   getCnSmoothHandle();
float                *getCnSmoothState();
DSPLIB_bufParams2D_t *getCnSmoothStateBufParams();
DSPLIB_bufParams2D_t *getCnSmoothOutBufParams();

DSPLIB_STATUS TISP_linkwitzRileyFilter_cn_init(uint32_t numStages,
                                               uint32_t numChannels,
                                               uint32_t dataSize,
                                               uint32_t dataPitch,
                                               float    sampleRate,
                                               float    smoothingTime,
                                               uint32_t biquadForm)
{
   const uint32_t       stateRows      = (biquadForm == DSPLIB_BIQUAD_DF1) ? DSPLIB_NUM_STATE_VARS_DF1
                                                                           : DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS;
   DSPLIB_bufParams2D_t bufParamsIn    = {DSPLIB_FLOAT32, numChannels, dataSize, (int32_t) dataPitch};
   DSPLIB_bufParams2D_t bufParamsVar   = {DSPLIB_FLOAT32, numChannels, stateRows * numStages,
                                          (int32_t) (numChannels * sizeof(float))};
   float                smoothingCoeff = 1.0f;

   DSPLIB_STATUS status =
       DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(smoothingTime, sampleRate, dataSize, &smoothingCoeff);
   if ((status == DSPLIB_SUCCESS) && (biquadForm == TISP::DSPLIB::kLinkwitzRileyFormHighPrecision)) {
      DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs;
      kerInitArgs.funcStyle       = DSPLIB_FUNCTION_NATC;
      kerInitArgs.dataSize        = dataSize;
      kerInitArgs.numStages       = numStages;
      kerInitArgs.numChannels     = numChannels;
      kerInitArgs.enableNChCoeffs = 0U;
      kerInitArgs.enableSmoothing = (smoothingTime > 0.0f) ? 1U : 0U;
      kerInitArgs.smoothingCoeff  = smoothingCoeff;
      status = DSPLIB_cascadeBiquadHighPrecision_init(getCnHandle(), &bufParamsIn, getCnCoeffBufParams(), &bufParamsVar,
                                                      &bufParamsIn, &kerInitArgs);
   }
   else if (status == DSPLIB_SUCCESS) {
      DSPLIB_cascadeBiquad_InitArgs kerInitArgs;
      kerInitArgs.funcStyle       = DSPLIB_FUNCTION_NATC;
      kerInitArgs.dataSize        = dataSize;
      kerInitArgs.numStages       = numStages;
      kerInitArgs.numChannels     = numChannels;
      kerInitArgs.enableNChCoeffs = 0U;
      kerInitArgs.biquadForm      = biquadForm;
      status = DSPLIB_cascadeBiquad_init(getCnHandle(), &bufParamsIn, getCnCoeffBufParams(), &bufParamsVar,
                                         &bufParamsIn, &kerInitArgs);
      if ((status == DSPLIB_SUCCESS) && (smoothingTime > 0.0f)) {
         DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs smoothInitArgs;
         smoothInitArgs.funcStyle       = DSPLIB_FUNCTION_NATC;
         smoothInitArgs.numStages       = numStages;
         smoothInitArgs.numChannels     = numChannels;
         smoothInitArgs.enableNChCoeffs = 0U;
         smoothInitArgs.outFormat       = DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_OUT_DF;
         smoothInitArgs.smoothingCoeff  = smoothingCoeff;
         status = DSPLIB_cascadeBiquadCoeffSmoothing_init(getCnSmoothHandle(), getCnSmoothStateBufParams(),
                                                          getCnSmoothOutBufParams(), &smoothInitArgs);
      }
   }
   else {
      /* calcSmoothingCoeff failed */
   }
   memset(getCnState(), 0, bufParamsVar.dim_y * bufParamsVar.stride_y);
   return status;
}

int32_t TISP_linkwitzRileyFilter_cn_set(float    cutoff,
                                        uint32_t filterType,
                                        uint32_t order,
                                        float    sampleRate,
                                        uint32_t biquadForm,
                                        float    smoothingTime)
{
   const double   pi        = 3.14159265358979323846;
   const uint32_t bwOrder   = order / 2U;
   const uint32_t numPairs  = bwOrder / 2U;
   const uint32_t numStages = 2U * ((order + 2U) / 4U);
   const uint32_t half      = numStages / 2U;
   const double   fc        = (double) cutoff;
   const double   fs        = (double) sampleRate;
   float         *pRaw      = getCnRawCoeffs();
   int32_t        rejected  = 0;

   if ((filterType > 2U) || (!((fc >= 1.0) && (fc <= (0.49 * fs))))) {
      return 1;
   }

   // Butterworth of order / 2 by the bilinear transform with pre-warped cutoff. The numerator is built from the float
   // denominator, so that the DC (low-pass) or Nyquist (high-pass) gain of the float filter is exactly 1.
   const double K = tan(pi * fc / fs);
   for (uint32_t i = 0; i < half; i++) {
      float     *pStage     = &pRaw[i * 5U];
      const bool firstOrder = (i >= numPairs);
      double     a1, a2;
      if (!firstOrder) {
         const double c  = 2.0 * sin(pi * (double) ((2U * i) + 1U) / (2.0 * (double) bwOrder));
         const double a0 = 1.0 + (c * K) + (K * K);
         a1              = (double) (float) (2.0 * ((K * K) - 1.0) / a0);
         a2              = (double) (float) ((1.0 - (c * K) + (K * K)) / a0);
      }
      else {
         // first-order section of an odd Butterworth order
         a1 = (double) (float) ((K - 1.0) / (K + 1.0));
         a2 = 0.0;
      }
      const double scale = firstOrder ? 0.5 : 0.25;
      if (filterType == 0U) {
         const double b0 = scale * (1.0 + a1 + a2);
         pStage[0]       = (float) b0;
         pStage[1]       = (float) (firstOrder ? b0 : (2.0 * b0));
         pStage[2]       = (float) (firstOrder ? 0.0 : b0);
      }
      else if (filterType == 1U) {
         const double b0 = scale * (1.0 - a1 + a2);
         pStage[0]       = (float) b0;
         pStage[1]       = (float) (firstOrder ? -b0 : (-2.0 * b0));
         pStage[2]       = (float) (firstOrder ? 0.0 : b0);
      }
      else {
         pStage[0] = (float) (firstOrder ? a1 : a2);
         pStage[1] = (float) (firstOrder ? 1.0 : a1);
         pStage[2] = (float) (firstOrder ? 0.0 : 1.0);
      }
      pStage[3] = (float) a1;
      pStage[4] = (float) a2;
   }
   // LR = Butterworth squared for LP and HP; the all-pass is the Butterworth all-pass followed by identity stages
   for (uint32_t i = half; i < numStages; i++) {
      for (uint32_t c = 0; c < 5U; c++) {
         pRaw[(i * 5U) + c] = (filterType == 2U) ? ((c == 0U) ? 1.0f : 0.0f) : pRaw[((i - half) * 5U) + c];
      }
   }

   // The kernels do not check the coefficients: reject a stage that is not finite or not stable and, for high
   // precision, not stable after its Gaa and Gab are rounded to float
   for (uint32_t i = 0; (i < numStages) && (rejected == 0); i++) {
      const float *pStage   = &pRaw[i * 5U];
      const double a1       = (double) pStage[3];
      const double a2       = (double) pStage[4];
      const double gaa      = (double) (float) (-0.5 * a1);
      const double gab      = (double) (float) (((0.25 * a1) * a1) - a2);
      const double hpA1     = -2.0 * gaa;
      const double hpA2     = (gaa * gaa) - gab;
      const bool   isFinite = std::isfinite(pStage[0]) && std::isfinite(pStage[1]) && std::isfinite(pStage[2]) &&
                            std::isfinite(pStage[3]) && std::isfinite(pStage[4]);
      const bool hpStable = (fabs(hpA2) < 1.0) && (fabs(hpA1) < (1.0 + hpA2));
      rejected            = (isFinite && (fabs(a2) < 1.0) && (fabs(a1) < (1.0 + a2)) &&
                  ((biquadForm != TISP::DSPLIB::kLinkwitzRileyFormHighPrecision) || hpStable))
                                ? 0
                                : 1;
   }

   if ((rejected == 0) && (biquadForm == TISP::DSPLIB::kLinkwitzRileyFormHighPrecision)) {
      (void) DSPLIB_cascadeBiquadHighPrecision_set(getCnHandle(), pRaw, getCnCoeffs());
   }
   else if ((rejected == 0) && (smoothingTime > 0.0f)) {
      (void) DSPLIB_cascadeBiquadCoeffSmoothing_set(getCnSmoothHandle(), pRaw, getCnSmoothState(), getCnCoeffs());
   }
   else if (rejected == 0) {
      memcpy(getCnCoeffs(), pRaw, numStages * 5U * sizeof(float));
   }
   else {
      /* rejected: the reference keeps its coefficients */
   }
   return rejected;
}

void TISP_linkwitzRileyFilter_cn(void    *pIn,
                                 void    *pOut,
                                 size_t   strideIn,
                                 size_t   strideOut,
                                 uint32_t numChannels,
                                 uint32_t dataSize,
                                 uint32_t biquadForm,
                                 float    smoothingTime)
{
   // The kernels take one pitch for input and output: filter at the input pitch, then copy to the output pitch
   if (biquadForm == TISP::DSPLIB::kLinkwitzRileyFormHighPrecision) {
      (void) DSPLIB_cascadeBiquadHighPrecision_exec(getCnHandle(), pIn, getCnCoeffs(), getCnState(), getCnScratch());
   }
   else {
      if (smoothingTime > 0.0f) {
         (void) DSPLIB_cascadeBiquadCoeffSmoothing_exec(getCnSmoothHandle(), getCnSmoothState(), getCnCoeffs());
      }
      (void) DSPLIB_cascadeBiquad_exec(getCnHandle(), pIn, getCnCoeffs(), getCnState(), getCnScratch());
   }
   for (uint32_t i = 0; i < dataSize; i++) {
      memcpy((uint8_t *) pOut + (i * strideOut), (uint8_t *) getCnScratch() + (i * strideIn),
             numChannels * sizeof(float));
   }
}
