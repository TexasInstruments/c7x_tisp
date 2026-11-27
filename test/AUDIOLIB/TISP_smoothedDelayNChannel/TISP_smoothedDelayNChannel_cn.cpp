// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_smoothedDelayNChannel_cn.h"
#include <audiolib.h>

void AUDIOLIB_smoothedDelayNChannel_cn_init(TISP_smoothedDelayNChannel_cnState *pState,
                                            uint32_t                            mode,
                                            uint32_t                            interleave,
                                            uint32_t                            numChannels,
                                            uint32_t                            numSamples,
                                            uint32_t                            maxDelay,
                                            int32_t                             samplingRate,
                                            size_t                              delayBuffSize)
{
   pState->mode         = mode;
   pState->interleave   = interleave;
   pState->numChannels  = numChannels;
   pState->numSamples   = numSamples;
   pState->maxDelay     = maxDelay;
   pState->samplingRate = samplingRate;
   // Linear rows hold maxDelay history samples before the frame; circular rows are rings indexed modulo their length
   pState->writeIdx      = (mode == 0U) ? maxDelay : 0U;
   pState->delayMask     = (mode == 0U) ? 0xFFFFFFFFU : (uint32_t) (delayBuffSize - 1U);
   pState->coeff         = 1.0;
   pState->oldWeight     = 0.0;
   pState->fading        = false;
   pState->targetPending = false;
   for (uint32_t ch = 0; ch < numChannels; ch++) {
      pState->prevDelay[ch]    = 0;
      pState->currentDelay[ch] = 0;
      pState->targetDelay[ch]  = 0;
   }
}

void AUDIOLIB_smoothedDelayNChannel_cn_set(TISP_smoothedDelayNChannel_cnState *pState,
                                           const uint32_t                     *pDelay,
                                           float                               smoothingTime)
{
   // k = 1 - exp(-1 / (fs * tau)), computed in double as the kernel does; tau = 0 switches in one sample
   pState->coeff = 1.0;
   if (smoothingTime > 0.0f) {
      pState->coeff = 1.0 - exp(-1.0 / (((double) pState->samplingRate * (double) smoothingTime) / 1000.0));
   }

   bool changed = false;
   for (uint32_t ch = 0; ch < pState->numChannels; ch++) {
      pState->targetDelay[ch] = (int32_t) pDelay[ch];
      if (smoothingTime <= 0.0f) {
         pState->prevDelay[ch]    = (int32_t) pDelay[ch];
         pState->currentDelay[ch] = (int32_t) pDelay[ch];
      }
      changed = changed || (pState->targetDelay[ch] != pState->currentDelay[ch]);
   }
   pState->targetPending = false;

   if (smoothingTime <= 0.0f) {
      pState->oldWeight = 0.0;
      pState->fading    = false;
   }
   else if (!pState->fading) {
      if (changed) {
         for (uint32_t ch = 0; ch < pState->numChannels; ch++) {
            pState->prevDelay[ch]    = pState->currentDelay[ch];
            pState->currentDelay[ch] = pState->targetDelay[ch];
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
void AUDIOLIB_smoothedDelayNChannel_cn(void                               *pIn,
                                       void                               *pDelay,
                                       void                               *pOut,
                                       TISP_smoothedDelayNChannel_cnState *pState,
                                       size_t                              strideInElements,
                                       size_t                              strideOutElements,
                                       size_t                              strideDelayElements)
{
   T *pInLocal    = (T *) pIn;
   T *pOutLocal   = (T *) pOut;
   T *pDelayLocal = (T *) pDelay;

   const uint32_t numChannels = pState->numChannels;
   const uint32_t numSamples  = pState->numSamples;
   const uint32_t writeIdx    = pState->writeIdx;
   const uint32_t mask        = pState->delayMask;
   const bool     interleave  = (pState->interleave == 1U);

   // Append the frame to every channel's delay row
   for (uint32_t ch = 0; ch < numChannels; ch++) {
      for (uint32_t n = 0; n < numSamples; n++) {
         const size_t inIdx = interleave ? ((size_t) n * strideInElements + ch) : ((size_t) ch * strideInElements + n);
         pDelayLocal[ch * strideDelayElements + ((writeIdx + n) & mask)] = pInLocal[inIdx];
      }
   }

   // One fade weight shared by every channel, updated before each sample; 1 - k is rounded to T as the kernel does
   const T oneMinusCoeff = (T) 1.0 - (T) pState->coeff;
   T       oldWeight     = (T) pState->oldWeight;
   for (uint32_t ch = 0; ch < numChannels; ch++) {
      const uint32_t tapNewIdx = writeIdx - (uint32_t) pState->currentDelay[ch];
      const uint32_t tapOldIdx = writeIdx - (uint32_t) pState->prevDelay[ch];

      oldWeight = (T) pState->oldWeight;
      for (uint32_t n = 0; n < numSamples; n++) {
         const T tapNew = pDelayLocal[ch * strideDelayElements + ((tapNewIdx + n) & mask)];
         T       sample = tapNew;
         if (pState->fading) {
            oldWeight      = oldWeight * oneMinusCoeff;
            const T tapOld = pDelayLocal[ch * strideDelayElements + ((tapOldIdx + n) & mask)];
            sample         = tapNew + oldWeight * (tapOld - tapNew);
         }
         const size_t outIdx =
             interleave ? ((size_t) n * strideOutElements + ch) : ((size_t) ch * strideOutElements + n);
         pOutLocal[outIdx] = sample;
      }
   }

   // A fade ends at the end of the frame its weight died out in; a pending target then starts its own fade
   if (pState->fading && (oldWeight <= (T) AUDIOLIB_SMOOTHEDDELAYNCHANNEL_FADE_DONE_THRESHOLD)) {
      if (pState->targetPending) {
         for (uint32_t ch = 0; ch < numChannels; ch++) {
            pState->prevDelay[ch]    = pState->currentDelay[ch];
            pState->currentDelay[ch] = pState->targetDelay[ch];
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
      for (uint32_t ch = 0; ch < numChannels; ch++) {
         for (uint32_t k = 0; k < pState->maxDelay; k++) {
            pDelayLocal[ch * strideDelayElements + k] = pDelayLocal[ch * strideDelayElements + numSamples + k];
         }
      }
   }
   else {
      pState->writeIdx = (writeIdx + numSamples) & mask;
   }
}

template void AUDIOLIB_smoothedDelayNChannel_cn<float>(void *,
                                                       void *,
                                                       void *,
                                                       TISP_smoothedDelayNChannel_cnState *,
                                                       size_t,
                                                       size_t,
                                                       size_t);
template void AUDIOLIB_smoothedDelayNChannel_cn<double>(void *,
                                                        void *,
                                                        void *,
                                                        TISP_smoothedDelayNChannel_cnState *,
                                                        size_t,
                                                        size_t,
                                                        size_t);
