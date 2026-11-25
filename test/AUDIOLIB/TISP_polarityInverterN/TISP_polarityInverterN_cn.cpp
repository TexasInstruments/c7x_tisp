// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_polarityInverterN_cn.h"
#include <audiolib.h>

#define POLARITYINVERTERN_CN_GAIN_RTOL (1.0e-6f)
#define POLARITYINVERTERN_CN_GAIN_ATOL (1.0e-8f)

float    *getCurrentGain();
float    *getTargetGain();
uint32_t *getMaxRemainingFadeSamples();
float    *getSmoothingCoefficient();

/* Samples until the slowest channel is within tolerance of its target; the gap shrinks by smoothingCoefficient per
 * sample, so n = ceil(log(tol / gap) / log(coeff)). */
static uint32_t AUDIOLIB_polarityInverterN_cn_smoothFadeSamples(size_t numChannels)
{
   float       *currentGain = getCurrentGain();
   float       *targetGain  = getTargetGain();
   const double coeff       = (double) *getSmoothingCoefficient();
   uint32_t     maxSamples  = 0U;

   for (size_t ch = 0; ch < numChannels; ch++) {
      float    tol     = POLARITYINVERTERN_CN_GAIN_ATOL + POLARITYINVERTERN_CN_GAIN_RTOL * fabsf(targetGain[ch]);
      float    gap     = fabsf(targetGain[ch] - currentGain[ch]);
      uint32_t samples = 0U;
      if ((gap <= tol) || (coeff <= 0.0)) {
         samples = 0U;
      }
      else if (coeff >= 1.0) {
         samples = (uint32_t) INT32_MAX;
      }
      else {
         double samplesD = ceil(log((double) tol / (double) gap) / log(coeff));
         samples         = (samplesD >= (double) INT32_MAX) ? (uint32_t) INT32_MAX : (uint32_t) samplesD;
      }
      maxSamples = (samples > maxSamples) ? samples : maxSamples;
   }
   return maxSamples;
}

/* Loads new invert flags, as one setParams() call does: each target gain is -1 when inverted, else +1. Every channel
 * fades from its running gain: a one-pole smoother with time constant smoothingTime ms runs until the slowest channel
 * is within tolerance of its target, then every gain is set to its target. smoothingTime 0 applies the target at once.
 */
void AUDIOLIB_polarityInverterN_cn_set(const uint32_t *pIsInverted,
                                       float           smoothingTime,
                                       float           samplingRate,
                                       size_t          numChannels)
{
   float    *currentGain             = getCurrentGain();
   float    *targetGain              = getTargetGain();
   uint32_t *maxRemainingFadeSamples = getMaxRemainingFadeSamples();
   float    *smoothingCoefficient    = getSmoothingCoefficient();

   *smoothingCoefficient =
       (smoothingTime > 0.0f) ? (float) exp(-1.0 / ((double) samplingRate * (double) smoothingTime / 1000.0)) : 0.0f;

   for (size_t ch = 0; ch < numChannels; ch++) {
      float target = (pIsInverted[ch] == 1U) ? -1.0f : 1.0f;
      if (*smoothingCoefficient == 0.0f) {
         currentGain[ch] = target;
      }
      targetGain[ch] = target;
   }

   *maxRemainingFadeSamples = AUDIOLIB_polarityInverterN_cn_smoothFadeSamples(numChannels);
   if (*maxRemainingFadeSamples == 0U) {
      for (size_t ch = 0; ch < numChannels; ch++) {
         currentGain[ch] = targetGain[ch];
      }
   }
   return;
}

/* One frame of the switch done; at the end every channel is set exactly to its target */
static void AUDIOLIB_polarityInverterN_cn_endFrame(size_t numChannels, size_t numSamples)
{
   float    *currentGain             = getCurrentGain();
   float    *targetGain              = getTargetGain();
   uint32_t *maxRemainingFadeSamples = getMaxRemainingFadeSamples();

   if (*maxRemainingFadeSamples > 0U) {
      if (*maxRemainingFadeSamples > numSamples) {
         *maxRemainingFadeSamples -= (uint32_t) numSamples;
      }
      else {
         *maxRemainingFadeSamples = 0U;
         for (size_t ch = 0; ch < numChannels; ch++) {
            currentGain[ch] = targetGain[ch];
         }
      }
   }
   return;
}

template <typename dataType>
void AUDIOLIB_polarityInverterN_exec_cn(void  *pIn,
                                        void  *pOut,
                                        size_t widthIn,
                                        size_t heightIn,
                                        size_t strideIn,
                                        size_t strideOut,
                                        size_t isInterleave)
{
   /* Typecast void pointers to respective data type */
   dataType *pInLocal  = (dataType *) pIn;
   dataType *pOutLocal = (dataType *) pOut;

   float    *currentGain             = getCurrentGain();
   float    *targetGain              = getTargetGain();
   float     smoothingCoefficient    = *getSmoothingCoefficient();
   uint32_t *maxRemainingFadeSamples = getMaxRemainingFadeSamples();

   // Interleaved: rows are samples, columns are channels. Non-interleaved: rows are channels, columns are samples.
   const size_t numChannels     = (isInterleave == 1) ? widthIn : heightIn;
   const size_t numSamples      = (isInterleave == 1) ? heightIn : widthIn;
   const size_t inSampleStride  = (isInterleave == 1) ? strideIn : 1U;
   const size_t inChanStride    = (isInterleave == 1) ? 1U : strideIn;
   const size_t outSampleStride = (isInterleave == 1) ? strideOut : 1U;
   const size_t outChanStride   = (isInterleave == 1) ? 1U : strideOut;
   const bool   isConverged     = (*maxRemainingFadeSamples == 0U);

   for (size_t ch = 0; ch < numChannels; ch++) {
      dataType target = targetGain[ch];
      // gain = target + decay, the decay shrinking by smoothingCoefficient every sample
      dataType decay = (currentGain[ch] - target) * smoothingCoefficient;
      dataType gain  = target;
      for (size_t s = 0; s < numSamples; s++) {
         if (!isConverged) {
            gain  = decay + target;
            decay = decay * smoothingCoefficient;
         }
         pOutLocal[ch * outChanStride + s * outSampleStride] = pInLocal[ch * inChanStride + s * inSampleStride] * gain;
      }
      currentGain[ch] = gain;
   }

   AUDIOLIB_polarityInverterN_cn_endFrame(numChannels, numSamples);
   return;
}

template void AUDIOLIB_polarityInverterN_exec_cn<float>(void  *pIn,
                                                        void  *pOut,
                                                        size_t widthIn,
                                                        size_t heightIn,
                                                        size_t strideIn,
                                                        size_t strideOut,
                                                        size_t isInterleave);

void AUDIOLIB_polarityInverterN_cn(void    *pIn,
                                   void    *pOut,
                                   uint32_t data_type,
                                   size_t   widthIn,
                                   size_t   heightIn,
                                   size_t   strideIn,
                                   size_t   strideOut,
                                   size_t   isInterleave)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_polarityInverterN_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut, isInterleave);
   }
}
