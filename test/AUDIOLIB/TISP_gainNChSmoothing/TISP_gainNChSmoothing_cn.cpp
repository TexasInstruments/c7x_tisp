// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_gainNChSmoothing_cn.h"
#include <audiolib.h>

#if defined(HOST_EMULATION)
#define RESTRICT
#else
#define RESTRICT restrict
#endif

#define GAINNCHSMOOTHING_CN_GAIN_FLOOR (1.0e-10f)
#define GAINNCHSMOOTHING_CN_GAIN_RTOL (1.0e-6f)
#define GAINNCHSMOOTHING_CN_GAIN_ATOL (1.0e-8f)

float    *getCurrentGain();
float    *getTargetGain();
float    *getGainStep();
int32_t  *getRemainingFadeSamples();
uint32_t *getMaxRemainingFadeSamples();
float    *getSmoothingCoefficient();
uint32_t *getFadeType();

static int32_t AUDIOLIB_gainNChSmoothing_cn_isClose(float gain, float reference)
{
   return (fabsf(gain - reference) <=
           (GAINNCHSMOOTHING_CN_GAIN_ATOL + GAINNCHSMOOTHING_CN_GAIN_RTOL * fabsf(reference)))
              ? 1
              : 0;
}

/* Smooth: samples until the slowest channel is within tolerance of its target; the gap shrinks by
 * smoothingCoefficient per sample, so n = ceil(log(tol / gap) / log(coeff)). */
static uint32_t AUDIOLIB_gainNChSmoothing_cn_smoothFadeSamples(size_t numChannels)
{
   float       *currentGain = getCurrentGain();
   float       *targetGain  = getTargetGain();
   const double coeff       = (double) *getSmoothingCoefficient();
   uint32_t     maxSamples  = 0U;

   for (size_t ch = 0; ch < numChannels; ch++) {
      float    tol     = GAINNCHSMOOTHING_CN_GAIN_ATOL + GAINNCHSMOOTHING_CN_GAIN_RTOL * fabsf(targetGain[ch]);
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

/* Loads new gains, as one set() call does; every channel fades from its running gain.
 * Symmetric (fadeType 0): a constant ratio per sample that reaches the target after fadeTime ms; a channel whose
 * target did not change keeps its running fade. Smooth (fadeType 1): a one-pole smoother with time constant
 * fadeTime ms, run until the slowest channel is within tolerance of its target, then every gain is set to its target.
 */
void AUDIOLIB_gainNChSmoothing_cn_set(float   *pGain,
                                      float    fadeTime,
                                      uint32_t fadeType,
                                      float    samplingRate,
                                      size_t   numChannels)
{
   float    *currentGain             = getCurrentGain();
   float    *targetGain              = getTargetGain();
   float    *gainStep                = getGainStep();
   int32_t  *remainingFadeSamples    = getRemainingFadeSamples();
   uint32_t *maxRemainingFadeSamples = getMaxRemainingFadeSamples();
   float    *smoothingCoefficient    = getSmoothingCoefficient();
   uint32_t *currentFadeType         = getFadeType();

   uint32_t totalFadeSamples = (uint32_t) ((fadeTime / 1000.0f) * samplingRate);
   *currentFadeType          = fadeType;
   *smoothingCoefficient =
       (fadeTime > 0.0f) ? (float) exp(-1.0 / ((double) samplingRate * (double) fadeTime / 1000.0)) : 0.0f;

   for (size_t ch = 0; ch < numChannels; ch++) {
      float target = pGain[ch];
      if (fadeType == 1U) {
         targetGain[ch]           = target;
         gainStep[ch]             = 1.0f;
         remainingFadeSamples[ch] = 0;
         if (*smoothingCoefficient == 0.0f) {
            currentGain[ch] = target;
         }
      }
      else {
         int32_t changed   = 1 - AUDIOLIB_gainNChSmoothing_cn_isClose(target, targetGain[ch]);
         int32_t offTarget = 1 - AUDIOLIB_gainNChSmoothing_cn_isClose(currentGain[ch], target);
         if ((changed == 0) && (remainingFadeSamples[ch] > 0)) {
            /* Same target while fading: keep the fade */
         }
         else if (((changed == 1) || (offTarget == 1)) && (totalFadeSamples > 0U)) {
            float start =
                (currentGain[ch] > GAINNCHSMOOTHING_CN_GAIN_FLOOR) ? currentGain[ch] : GAINNCHSMOOTHING_CN_GAIN_FLOOR;
            float end       = (target > GAINNCHSMOOTHING_CN_GAIN_FLOOR) ? target : GAINNCHSMOOTHING_CN_GAIN_FLOOR;
            currentGain[ch] = start;
            gainStep[ch]    = (float) pow((double) (end / start), 1.0 / (double) totalFadeSamples);
            remainingFadeSamples[ch] = (int32_t) totalFadeSamples;
            targetGain[ch]           = target;
         }
         else {
            currentGain[ch]          = target;
            gainStep[ch]             = 1.0f;
            remainingFadeSamples[ch] = 0;
            targetGain[ch]           = target;
         }
      }
   }

   uint32_t maxRemaining = 0U;
   if (fadeType == 1U) {
      maxRemaining = AUDIOLIB_gainNChSmoothing_cn_smoothFadeSamples(numChannels);
   }
   else {
      for (size_t ch = 0; ch < numChannels; ch++) {
         uint32_t remaining = (uint32_t) remainingFadeSamples[ch];
         maxRemaining       = (remaining > maxRemaining) ? remaining : maxRemaining;
      }
   }
   *maxRemainingFadeSamples = maxRemaining;
   if (maxRemaining == 0U) {
      for (size_t ch = 0; ch < numChannels; ch++) {
         currentGain[ch] = targetGain[ch];
      }
   }
   return;
}

/* One frame of the fade done; at the end every channel is set exactly to its target */
static void AUDIOLIB_gainNChSmoothing_cn_endFrame(size_t numChannels, size_t numSamples)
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
void AUDIOLIB_gainNChSmoothingSymmetricFade_exec_cn(void  *pIn,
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

   float   *currentGain          = getCurrentGain();
   float   *targetGain           = getTargetGain();
   float   *gainStep             = getGainStep();
   int32_t *remainingFadeSamples = getRemainingFadeSamples();

   // Interleaved: rows are samples, columns are channels. Non-interleaved: rows are channels, columns are samples.
   const size_t numChannels     = (isInterleave == 1) ? widthIn : heightIn;
   const size_t numSamples      = (isInterleave == 1) ? heightIn : widthIn;
   const size_t inSampleStride  = (isInterleave == 1) ? strideIn : 1U;
   const size_t inChanStride    = (isInterleave == 1) ? 1U : strideIn;
   const size_t outSampleStride = (isInterleave == 1) ? strideOut : 1U;
   const size_t outChanStride   = (isInterleave == 1) ? 1U : strideOut;

   for (size_t ch = 0; ch < numChannels; ch++) {
      for (size_t s = 0; s < numSamples; s++) {
         dataType gain;
         if (remainingFadeSamples[ch] > 0) {
            gain = currentGain[ch];
            currentGain[ch] *= gainStep[ch];
            remainingFadeSamples[ch]--;
            if (remainingFadeSamples[ch] == 0) {
               currentGain[ch] = targetGain[ch];
            }
         }
         else {
            gain            = targetGain[ch];
            currentGain[ch] = targetGain[ch];
         }
         pOutLocal[ch * outChanStride + s * outSampleStride] = pInLocal[ch * inChanStride + s * inSampleStride] * gain;
      }
   }

   AUDIOLIB_gainNChSmoothing_cn_endFrame(numChannels, numSamples);
   return;
}

template <typename dataType>
void AUDIOLIB_gainNChSmoothingSmoothFade_exec_cn(void  *pIn,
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

   float   *currentGain             = getCurrentGain();
   float   *targetGain              = getTargetGain();
   float    smoothingCoefficient    = *getSmoothingCoefficient();
   uint32_t maxRemainingFadeSamples = *getMaxRemainingFadeSamples();

   // Interleaved: rows are samples, columns are channels. Non-interleaved: rows are channels, columns are samples.
   const size_t numChannels     = (isInterleave == 1) ? widthIn : heightIn;
   const size_t numSamples      = (isInterleave == 1) ? heightIn : widthIn;
   const size_t inSampleStride  = (isInterleave == 1) ? strideIn : 1U;
   const size_t inChanStride    = (isInterleave == 1) ? 1U : strideIn;
   const size_t outSampleStride = (isInterleave == 1) ? strideOut : 1U;
   const size_t outChanStride   = (isInterleave == 1) ? 1U : strideOut;

   for (size_t ch = 0; ch < numChannels; ch++) {
      // gain = target + decay, the decay shrinking by smoothingCoefficient every sample
      dataType decay = (currentGain[ch] - targetGain[ch]) * smoothingCoefficient;
      for (size_t s = 0; s < numSamples; s++) {
         dataType gain;
         if (maxRemainingFadeSamples == 0U) {
            gain = targetGain[ch];
         }
         else {
            gain            = decay + targetGain[ch];
            decay           = decay * smoothingCoefficient;
            currentGain[ch] = gain;
         }
         pOutLocal[ch * outChanStride + s * outSampleStride] = pInLocal[ch * inChanStride + s * inSampleStride] * gain;
      }
   }

   AUDIOLIB_gainNChSmoothing_cn_endFrame(numChannels, numSamples);
   return;
}

template void AUDIOLIB_gainNChSmoothingSymmetricFade_exec_cn<float>(void  *pIn,
                                                                    void  *pOut,
                                                                    size_t widthIn,
                                                                    size_t heightIn,
                                                                    size_t strideIn,
                                                                    size_t strideOut,
                                                                    size_t isInterleave);
template void AUDIOLIB_gainNChSmoothingSmoothFade_exec_cn<float>(void  *pIn,
                                                                 void  *pOut,
                                                                 size_t widthIn,
                                                                 size_t heightIn,
                                                                 size_t strideIn,
                                                                 size_t strideOut,
                                                                 size_t isInterleave);

void AUDIOLIB_gainNChSmoothing_cn(void    *pIn,
                                  void    *pOut,
                                  uint32_t data_type,
                                  size_t   widthIn,
                                  size_t   heightIn,
                                  size_t   strideIn,
                                  size_t   strideOut,
                                  size_t   isInterleave)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      switch (*getFadeType()) {
      case 0:
         AUDIOLIB_gainNChSmoothingSymmetricFade_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut,
                                                               isInterleave);
         break;

      case 1:
         AUDIOLIB_gainNChSmoothingSmoothFade_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut,
                                                            isInterleave);
         break;
      }
   }
}
