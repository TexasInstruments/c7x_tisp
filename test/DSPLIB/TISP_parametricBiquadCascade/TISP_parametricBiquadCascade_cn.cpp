// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_parametricBiquadCascade_cn.h"
#include <cmath>

// Reference state, owned by the test: the natural C handle of DSPLIB_cascadeBiquadHighPrecision or DSPLIB_cascadeBiquad
// (biquadForm), its coefficient buffer, its filter state and the designed coefficients passed to set; for a direct form
// with smoothingTime > 0 the natural C handle of DSPLIB_cascadeBiquadCoeffSmoothing and its state; for a direct form
// with per-channel designs the coefficients in the natural C layout of DSPLIB_cascadeBiquad, [channel][stage * 5]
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
float                *getCnNatcCoeffs();

DSPLIB_STATUS TISP_parametricBiquadCascade_cn_init(uint32_t numStages,
                                                   uint32_t numChannels,
                                                   uint32_t enableNChCoeffs,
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
   if ((status == DSPLIB_SUCCESS) && (biquadForm == TISP::DSPLIB::kParametricBiquadFormHighPrecision)) {
      DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs;
      kerInitArgs.funcStyle       = DSPLIB_FUNCTION_NATC;
      kerInitArgs.dataSize        = dataSize;
      kerInitArgs.numStages       = numStages;
      kerInitArgs.numChannels     = numChannels;
      kerInitArgs.enableNChCoeffs = enableNChCoeffs;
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
      kerInitArgs.enableNChCoeffs = enableNChCoeffs;
      kerInitArgs.biquadForm      = biquadForm;
      status = DSPLIB_cascadeBiquad_init(getCnHandle(), &bufParamsIn, getCnCoeffBufParams(), &bufParamsVar,
                                         &bufParamsIn, &kerInitArgs);
      if ((status == DSPLIB_SUCCESS) && (smoothingTime > 0.0f)) {
         DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs smoothInitArgs;
         smoothInitArgs.funcStyle       = DSPLIB_FUNCTION_NATC;
         smoothInitArgs.numStages       = numStages;
         smoothInitArgs.numChannels     = numChannels;
         smoothInitArgs.enableNChCoeffs = enableNChCoeffs;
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

int32_t TISP_parametricBiquadCascade_cn_set(const int32_t *pFilterType,
                                            const float   *pFreq,
                                            const float   *pGain,
                                            const float   *pQ,
                                            uint32_t       numSets,
                                            uint32_t       numStages,
                                            float          sampleRate,
                                            uint32_t       biquadForm,
                                            float          smoothingTime)
{
   const double pi       = 3.14159265358979323846;
   const double butterQ  = 0.70710678118654752440;
   const double fs       = (double) sampleRate;
   float       *pRaw     = getCnRawCoeffs();
   int32_t      rejected = 0;

   // Design [set][stage] as [b0 b1 b2 a1 a2] in double (RBJ cookbook, prewarped bilinear for 1st order), rounded to
   // float in rows (stage * 5) + c, column set
   for (uint32_t s = 0; (s < numSets) && (rejected == 0); s++) {
      for (uint32_t i = 0; (i < numStages) && (rejected == 0); i++) {
         const uint32_t idx  = (s * numStages) + i;
         const int32_t  type = pFilterType[idx];
         const double   f = (double) pFreq[idx], g = (double) pGain[idx], q = (double) pQ[idx];
         const bool     usesGain = (type == 1) || ((type >= 8) && (type <= 12)) || ((type >= 17) && (type <= 20));
         const bool     usesQ =
             (type == 7) || (type == 9) || (type == 11) || ((type >= 12) && (type <= 14)) || (type >= 21);

         if ((type < 0) || (type > 22) || ((type >= 2) && (!((f > 0.0) && (f < fs / 2.0)))) ||
             (usesGain && (!isfinite(g))) || (usesQ && (!(q > 0.0)))) {
            rejected = 1;
            break;
         }

         const double w0 = 2.0 * pi * f / fs, cw = cos(w0), sw = sin(w0), k = tan(w0 / 2.0);
         const double A = pow(10.0, g / 40.0), linG = A * A;
         double       b[3] = {1.0, 0.0, 0.0}, a[3] = {1.0, 0.0, 0.0};
         double       al, sq;
         // 1st order: H(s) = (b1s s + b0s) / (a1s s + a0s)
         double fo[4] = {0.0, 0.0, 0.0, 0.0};
         bool   first = true;

         switch (type) {
         case 1:
            b[0]  = pow(10.0, g / 20.0);
            first = false;
            break;
         case 2:
         case 15:
            fo[0] = 0.0;
            fo[1] = 1.0;
            fo[2] = 1.0;
            fo[3] = 1.0;
            break;
         case 4:
         case 16:
            fo[0] = 1.0;
            fo[1] = 0.0;
            fo[2] = 1.0;
            fo[3] = 1.0;
            break;
         case 6:
            fo[0] = -1.0;
            fo[1] = 1.0;
            fo[2] = 1.0;
            fo[3] = 1.0;
            break;
         case 17:
            fo[0] = 1.0;
            fo[1] = linG;
            fo[2] = 1.0;
            fo[3] = 1.0;
            break;
         case 18:
            fo[0] = linG;
            fo[1] = 1.0;
            fo[2] = 1.0;
            fo[3] = 1.0;
            break;
         case 19:
            fo[0] = 1.0;
            fo[1] = A;
            fo[2] = 1.0;
            fo[3] = 1.0 / A;
            break;
         case 20:
            fo[0] = A;
            fo[1] = 1.0;
            fo[2] = 1.0 / A;
            fo[3] = 1.0;
            break;
         default:
            first = false;
            break;
         }
         if (first) {
            b[0] = fo[0] + (fo[1] * k);
            b[1] = (fo[1] * k) - fo[0];
            a[0] = fo[2] + (fo[3] * k);
            a[1] = (fo[3] * k) - fo[2];
         }
         else if ((type == 3) || (type == 21)) {
            al   = sw / (2.0 * ((type == 3) ? butterQ : q));
            b[0] = (1.0 - cw) / 2.0;
            b[1] = 1.0 - cw;
            b[2] = (1.0 - cw) / 2.0;
            a[0] = 1.0 + al;
            a[1] = -2.0 * cw;
            a[2] = 1.0 - al;
         }
         else if ((type == 5) || (type == 22)) {
            al   = sw / (2.0 * ((type == 5) ? butterQ : q));
            b[0] = (1.0 + cw) / 2.0;
            b[1] = -(1.0 + cw);
            b[2] = (1.0 + cw) / 2.0;
            a[0] = 1.0 + al;
            a[1] = -2.0 * cw;
            a[2] = 1.0 - al;
         }
         else if (type == 7) {
            al   = sw / (2.0 * q);
            b[0] = 1.0 - al;
            b[1] = -2.0 * cw;
            b[2] = 1.0 + al;
            a[0] = 1.0 + al;
            a[1] = -2.0 * cw;
            a[2] = 1.0 - al;
         }
         else if ((type == 8) || (type == 9)) {
            al   = sw / (2.0 * ((type == 8) ? butterQ : q));
            sq   = 2.0 * sqrt(A) * al;
            b[0] = A * ((A + 1.0) - ((A - 1.0) * cw) + sq);
            b[1] = 2.0 * A * ((A - 1.0) - ((A + 1.0) * cw));
            b[2] = A * ((A + 1.0) - ((A - 1.0) * cw) - sq);
            a[0] = (A + 1.0) + ((A - 1.0) * cw) + sq;
            a[1] = -2.0 * ((A - 1.0) + ((A + 1.0) * cw));
            a[2] = (A + 1.0) + ((A - 1.0) * cw) - sq;
         }
         else if ((type == 10) || (type == 11)) {
            al   = sw / (2.0 * ((type == 10) ? butterQ : q));
            sq   = 2.0 * sqrt(A) * al;
            b[0] = A * ((A + 1.0) + ((A - 1.0) * cw) + sq);
            b[1] = -2.0 * A * ((A - 1.0) + ((A + 1.0) * cw));
            b[2] = A * ((A + 1.0) + ((A - 1.0) * cw) - sq);
            a[0] = (A + 1.0) - ((A - 1.0) * cw) + sq;
            a[1] = 2.0 * ((A - 1.0) - ((A + 1.0) * cw));
            a[2] = (A + 1.0) - ((A - 1.0) * cw) - sq;
         }
         else if (type == 12) {
            al   = sw / (2.0 * q);
            b[0] = 1.0 + (al * A);
            b[1] = -2.0 * cw;
            b[2] = 1.0 - (al * A);
            a[0] = 1.0 + (al / A);
            a[1] = -2.0 * cw;
            a[2] = 1.0 - (al / A);
         }
         else if (type == 13) {
            al   = sw / (2.0 * q);
            b[0] = 1.0;
            b[1] = -2.0 * cw;
            b[2] = 1.0;
            a[0] = 1.0 + al;
            a[1] = -2.0 * cw;
            a[2] = 1.0 - al;
         }
         else if (type == 14) {
            al   = sw / (2.0 * q);
            b[0] = al;
            b[1] = 0.0;
            b[2] = -al;
            a[0] = 1.0 + al;
            a[1] = -2.0 * cw;
            a[2] = 1.0 - al;
         }
         else {
            /* type 0 (bypass) and 1 (gain) keep a = [1 0 0] */
         }

         const double ba[5] = {b[0] / a[0], b[1] / a[0], b[2] / a[0], a[1] / a[0], a[2] / a[0]};
         float        raw[5];
         for (uint32_t c = 0; c < 5U; c++) {
            raw[c]                               = (float) ba[c];
            pRaw[(((i * 5U) + c) * numSets) + s] = raw[c];
         }

         // The kernels do not check the coefficients: reject a stage that is not finite or not stable and, for high
         // precision, not stable after its Gaa and Gab are rounded to float (the node's isStageStable)
         const double a1       = (double) raw[3];
         const double a2       = (double) raw[4];
         const double gaa      = (double) (float) (-0.5 * a1);
         const double gab      = (double) (float) (((0.25 * a1) * a1) - a2);
         const double hpA1     = -2.0 * gaa;
         const double hpA2     = (gaa * gaa) - gab;
         const bool   isFinite = std::isfinite(raw[0]) && std::isfinite(raw[1]) && std::isfinite(raw[2]) &&
                               std::isfinite(raw[3]) && std::isfinite(raw[4]);
         const bool hpStable = (fabs(hpA2) < 1.0) && (fabs(hpA1) < (1.0 + hpA2));
         rejected            = (isFinite && (fabs(a2) < 1.0) && (fabs(a1) < (1.0 + a2)) &&
                     ((biquadForm != TISP::DSPLIB::kParametricBiquadFormHighPrecision) || hpStable))
                                   ? 0
                                   : 1;
      }
   }

   if ((rejected == 0) && (biquadForm == TISP::DSPLIB::kParametricBiquadFormHighPrecision)) {
      (void) DSPLIB_cascadeBiquadHighPrecision_set(getCnHandle(), pRaw, getCnCoeffs());
   }
   else if ((rejected == 0) && (smoothingTime > 0.0f)) {
      (void) DSPLIB_cascadeBiquadCoeffSmoothing_set(getCnSmoothHandle(), pRaw, getCnSmoothState(), getCnCoeffs());
   }
   else if (rejected == 0) {
      // Direct form without a ramp: rows (stage * 5) + c at the pitch of the coefficient buffer
      const uint32_t pitch = (numSets == 1U) ? 1U : ((uint32_t) getCnCoeffBufParams()->stride_y / sizeof(float));
      for (uint32_t row = 0; row < (numStages * 5U); row++) {
         memcpy(&getCnCoeffs()[row * pitch], &pRaw[row * numSets], numSets * sizeof(float));
      }
   }
   else {
      /* rejected: the reference keeps its coefficients */
   }
   return rejected;
}

void TISP_parametricBiquadCascade_cn(void    *pIn,
                                     void    *pOut,
                                     size_t   strideIn,
                                     size_t   strideOut,
                                     uint32_t numChannels,
                                     uint32_t dataSize,
                                     uint32_t numStages,
                                     uint32_t enableNChCoeffs,
                                     uint32_t biquadForm,
                                     float    smoothingTime)
{
   // The kernels take one pitch for input and output: filter at the input pitch, then copy to the output pitch
   if (biquadForm == TISP::DSPLIB::kParametricBiquadFormHighPrecision) {
      (void) DSPLIB_cascadeBiquadHighPrecision_exec(getCnHandle(), pIn, getCnCoeffs(), getCnState(), getCnScratch());
   }
   else {
      if (smoothingTime > 0.0f) {
         (void) DSPLIB_cascadeBiquadCoeffSmoothing_exec(getCnSmoothHandle(), getCnSmoothState(), getCnCoeffs());
      }
      // The natural C of DSPLIB_cascadeBiquad reads per-channel designs as [channel][stage * 5]; the ramp and the node
      // write rows (stage * 5) + c, [stage * 5][pitch]
      float *pNatcCoeffs = getCnCoeffs();
      if (enableNChCoeffs != 0U) {
         const uint32_t pitch = (uint32_t) getCnCoeffBufParams()->stride_y / sizeof(float);
         pNatcCoeffs          = getCnNatcCoeffs();
         for (uint32_t ch = 0; ch < numChannels; ch++) {
            for (uint32_t row = 0; row < (numStages * 5U); row++) {
               pNatcCoeffs[(ch * numStages * 5U) + row] = getCnCoeffs()[(row * pitch) + ch];
            }
         }
      }
      (void) DSPLIB_cascadeBiquad_exec(getCnHandle(), pIn, pNatcCoeffs, getCnState(), getCnScratch());
   }
   for (uint32_t i = 0; i < dataSize; i++) {
      memcpy((uint8_t *) pOut + (i * strideOut), (uint8_t *) getCnScratch() + (i * strideIn),
             numChannels * sizeof(float));
   }
}
