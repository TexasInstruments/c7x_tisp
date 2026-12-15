// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_smoothedDelayMixer_cn.h"
#include <audiolib.h>

namespace {
// Tolerances under which a ramping gain counts as arrived; the kernel's private header has the same values
constexpr double kGainRtol = 1.0e-6;
constexpr double kGainAtol = 1.0e-8;

double onePoleCoeff(int32_t samplingRate, float timeMs)
{
   // k = 1 - exp(-1 / (fs * tau)), computed in double as the kernel does; tau = 0 switches in one sample
   double coeff = 1.0;
   if (timeMs > 0.0f) {
      coeff = 1.0 - exp(-1.0 / (((double) samplingRate * (double) timeMs) / 1000.0));
   }
   return coeff;
}

double gainSettle(double gain, double target)
{
   const double diff = (gain > target) ? (gain - target) : (target - gain);
   const double mag  = (target < 0.0) ? -target : target;
   return (diff <= (kGainAtol + (kGainRtol * mag))) ? target : gain;
}
} // namespace

void AUDIOLIB_smoothedDelayMixer_cn_init(TISP_smoothedDelayMixer_cnState *pState,
                                         uint32_t                         mode,
                                         uint32_t                         interleave,
                                         uint32_t                         inChannels,
                                         uint32_t                         outChannels,
                                         uint32_t                         numSamples,
                                         uint32_t                         maxDelay,
                                         int32_t                          samplingRate,
                                         size_t                           delayBuffSize)
{
   pState->mode         = mode;
   pState->interleave   = interleave;
   pState->inChannels   = inChannels;
   pState->outChannels  = outChannels;
   pState->numSamples   = numSamples;
   pState->maxDelay     = maxDelay;
   pState->samplingRate = samplingRate;
   // Linear rows hold maxDelay history samples before the frame; circular rows are rings indexed modulo their length
   pState->writeIdx      = (mode == 0U) ? maxDelay : 0U;
   pState->delayMask     = (mode == 0U) ? 0xFFFFFFFFU : (uint32_t) (delayBuffSize - 1U);
   pState->coeffDelay    = 1.0;
   pState->coeffGain     = 1.0;
   pState->oldWeight     = 0.0;
   pState->fading        = false;
   pState->targetPending = false;
   // The kernel starts every path at delay 0 and gain 0
   for (uint32_t p = 0; p < inChannels * outChannels; p++) {
      pState->prevDelay[p]    = 0;
      pState->currentDelay[p] = 0;
      pState->targetDelay[p]  = 0;
      pState->currentGain[p]  = 0.0;
      pState->targetGain[p]   = 0.0;
   }
}

void AUDIOLIB_smoothedDelayMixer_cn_set(TISP_smoothedDelayMixer_cnState *pState,
                                        const uint32_t                  *pDelay,
                                        const float                     *pGain,
                                        float                            smoothingTimeDelay,
                                        float                            smoothingTimeGain)
{
   const uint32_t numPaths = pState->inChannels * pState->outChannels;

   pState->coeffDelay = onePoleCoeff(pState->samplingRate, smoothingTimeDelay);
   pState->coeffGain  = onePoleCoeff(pState->samplingRate, smoothingTimeGain);

   // The gains move from the running gains; smoothingTimeGain 0 applies the target gains at once
   for (uint32_t p = 0; p < numPaths; p++) {
      pState->targetGain[p] = (double) pGain[p];
      if (smoothingTimeGain <= 0.0f) {
         pState->currentGain[p] = (double) pGain[p];
      }
   }

   bool changed = false;
   for (uint32_t p = 0; p < numPaths; p++) {
      pState->targetDelay[p] = (int32_t) pDelay[p];
      if (smoothingTimeDelay <= 0.0f) {
         pState->prevDelay[p]    = (int32_t) pDelay[p];
         pState->currentDelay[p] = (int32_t) pDelay[p];
      }
      changed = changed || (pState->targetDelay[p] != pState->currentDelay[p]);
   }
   pState->targetPending = false;

   if (smoothingTimeDelay <= 0.0f) {
      pState->oldWeight = 0.0;
      pState->fading    = false;
   }
   else if (!pState->fading) {
      if (changed) {
         for (uint32_t p = 0; p < numPaths; p++) {
            pState->prevDelay[p]    = pState->currentDelay[p];
            pState->currentDelay[p] = pState->targetDelay[p];
         }
         pState->oldWeight = 1.0;
         pState->fading    = true;
      }
   }
   else {
      pState->targetPending = changed;
   }
}

template <typename T>
void AUDIOLIB_smoothedDelayMixer_cn(void                            *pIn,
                                    void                            *pDelay,
                                    void                            *pOut,
                                    TISP_smoothedDelayMixer_cnState *pState,
                                    size_t                           strideInElements,
                                    size_t                           strideOutElements,
                                    size_t                           strideDelayElements)
{
   T *pInLocal    = (T *) pIn;
   T *pOutLocal   = (T *) pOut;
   T *pDelayLocal = (T *) pDelay;

   const uint32_t inChannels  = pState->inChannels;
   const uint32_t outChannels = pState->outChannels;
   const uint32_t numSamples  = pState->numSamples;
   const uint32_t writeIdx    = pState->writeIdx;
   const uint32_t mask        = pState->delayMask;
   const bool     interleave  = (pState->interleave == 1U);

   // Append the frame to every input's delay row
   for (uint32_t i = 0; i < inChannels; i++) {
      for (uint32_t n = 0; n < numSamples; n++) {
         const size_t inIdx = interleave ? ((size_t) n * strideInElements + i) : ((size_t) i * strideInElements + n);
         pDelayLocal[i * strideDelayElements + ((writeIdx + n) & mask)] = pInLocal[inIdx];
      }
   }

   // One fade weight shared by every path, updated before each sample; 1 - k is rounded to T as the kernel does
   const T oneMinusCoeff     = (T) 1.0 - (T) pState->coeffDelay;
   const T oneMinusCoeffGain = (T) 1.0 - (T) pState->coeffGain;
   const T startWeight       = (T) pState->oldWeight;
   T       oldWeight         = startWeight;
   for (uint32_t m = 0; m < outChannels; m++) {
      for (uint32_t i = 0; i < inChannels; i++) {
         const uint32_t p         = m * inChannels + i;
         const uint32_t tapNewIdx = writeIdx - (uint32_t) pState->currentDelay[p];
         const uint32_t tapOldIdx = writeIdx - (uint32_t) pState->prevDelay[p];
         const T        gainStep  = (T) pState->targetGain[p] * (T) pState->coeffGain;
         T              gain      = (T) pState->currentGain[p];

         oldWeight = startWeight;
         for (uint32_t n = 0; n < numSamples; n++) {
            gain           = gain * oneMinusCoeffGain + gainStep;
            const T tapNew = pDelayLocal[i * strideDelayElements + ((tapNewIdx + n) & mask)];
            T       sample = tapNew;
            if (pState->fading) {
               oldWeight      = oldWeight * oneMinusCoeff;
               const T tapOld = pDelayLocal[i * strideDelayElements + ((tapOldIdx + n) & mask)];
               sample         = tapNew + oldWeight * (tapOld - tapNew);
            }
            const size_t outIdx =
                interleave ? ((size_t) n * strideOutElements + m) : ((size_t) m * strideOutElements + n);
            // The first path of an output stores, the others add
            pOutLocal[outIdx] = (i == 0U) ? (gain * sample) : (pOutLocal[outIdx] + gain * sample);
         }
         pState->currentGain[p] = gainSettle((double) gain, pState->targetGain[p]);
      }
   }

   // A fade ends at the end of the frame its weight died out in; a pending target then starts its own fade
   if (pState->fading && (oldWeight <= (T) AUDIOLIB_SMOOTHEDDELAYMIXER_FADE_DONE_THRESHOLD)) {
      if (pState->targetPending) {
         for (uint32_t p = 0; p < inChannels * outChannels; p++) {
            pState->prevDelay[p]    = pState->currentDelay[p];
            pState->currentDelay[p] = pState->targetDelay[p];
         }
         pState->targetPending = false;
         oldWeight             = (T) 1.0;
      }
      else {
         oldWeight      = (T) 0.0;
         pState->fading = false;
      }
   }
   pState->oldWeight = (double) oldWeight;

   if (pState->mode == 0U) {
      // Linear: shift the last maxDelay samples to the front of the row for the next frame
      for (uint32_t i = 0; i < inChannels; i++) {
         for (uint32_t k = 0; k < pState->maxDelay; k++) {
            pDelayLocal[i * strideDelayElements + k] = pDelayLocal[i * strideDelayElements + numSamples + k];
         }
      }
   }
   else {
      pState->writeIdx = (writeIdx + numSamples) & mask;
   }
}

template void AUDIOLIB_smoothedDelayMixer_cn<float>(void *,
                                                    void *,
                                                    void *,
                                                    TISP_smoothedDelayMixer_cnState *,
                                                    size_t,
                                                    size_t,
                                                    size_t);
template void AUDIOLIB_smoothedDelayMixer_cn<double>(void *,
                                                     void *,
                                                     void *,
                                                     TISP_smoothedDelayMixer_cnState *,
                                                     size_t,
                                                     size_t,
                                                     size_t);
