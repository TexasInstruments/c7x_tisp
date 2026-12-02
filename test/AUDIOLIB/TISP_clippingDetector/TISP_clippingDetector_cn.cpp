// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_clippingDetector_cn.h"
#include <audiolib.h>
#include <float.h>
#include <string.h>

#if defined(HOST_EMULATION)
#define RESTRICT
#else
#define RESTRICT restrict
#endif

float   *getAttackCoefficient();
float   *getReleaseCoefficient();
float   *getThresholdCoefficient();
int32_t *getHoldFrames();
float   *getEnvelopeValues();
int32_t *getHoldCounts();

/* New coefficients from the tunables (times in seconds); the envelope values and hold counts are kept, as the node's
 * setParams keeps them. Each smoother time is converted to ms once in float, exp is taken in double and rounded once. */
void AUDIOLIB_clippingDetector_cn_set(int32_t samplingRate,
                                      float   thresholdDb,
                                      float   attackTime,
                                      float   releaseTime,
                                      float   holdTime,
                                      size_t  blockSize)
{
   float   *attackCoefficient    = getAttackCoefficient();
   float   *releaseCoefficient   = getReleaseCoefficient();
   float   *thresholdCoefficient = getThresholdCoefficient();
   int32_t *holdFrames           = getHoldFrames();

   float blockSizeF   = (float) blockSize;
   float blocksPerMs  = (float) samplingRate / blockSizeF;
   float attackTimeMs = attackTime * 1000.0f;
   *attackCoefficient = 1.0f;
   if (!((attackTimeMs * (float) samplingRate) < (100.0f * blockSizeF))) {
      *attackCoefficient = 1.0f - (float) exp((double) (-1000.0f / (attackTimeMs * blocksPerMs)));
   }
   float releaseTimeMs = releaseTime * 1000.0f;
   *releaseCoefficient = 1.0f;
   if (!((releaseTimeMs * (float) samplingRate) < (100.0f * blockSizeF))) {
      *releaseCoefficient = 1.0f - (float) exp((double) (-1000.0f / (releaseTimeMs * blocksPerMs)));
   }
   *thresholdCoefficient = (float) exp((double) (thresholdDb * 0.115129255f));
   float holdTimeMs      = holdTime * 1000.0f;
   *holdFrames = (int32_t) ceil(((double) holdTimeMs * (double) samplingRate) / ((double) blockSize * 1000.0));
   return;
}

template <typename dataType>
void AUDIOLIB_clippingDetector_exec_cn(void    *pIn,
                                       void    *pOut,
                                       size_t   widthIn,
                                       size_t   heightIn,
                                       size_t   strideIn,
                                       uint8_t  isInterleave)
{
   /* Typecast void pointers to respective data type */
   dataType *pInLocal             = (dataType *) pIn;
   int32_t  *pOutLocal            = (int32_t *) pOut;
   float     attackCoefficient    = *getAttackCoefficient();
   float     releaseCoefficient   = *getReleaseCoefficient();
   float     thresholdCoefficient = *getThresholdCoefficient();
   int32_t   holdFrames           = *getHoldFrames();
   float    *envelopeValues       = getEnvelopeValues();
   int32_t  *holdCounts           = getHoldCounts();

   // Non-interleaved: rows are channels, columns are samples; interleaved: rows are samples, columns are channels
   size_t numChannels = (isInterleave != 0U) ? widthIn : heightIn;
   size_t numSamples  = (isInterleave != 0U) ? heightIn : widthIn;
   size_t sampleStep  = (isInterleave != 0U) ? strideIn : 1U;
   size_t channelStep = (isInterleave != 0U) ? 1U : strideIn;

   for (size_t ch = 0; ch < numChannels; ch++) {
      // peak |x| as the IEEE bit pattern; Inf and NaN are clamped to 2^126 and count as clipping
      uint32_t peakBits = 0U;
      for (size_t n = 0; n < numSamples; n++) {
         float    x = (float) pInLocal[ch * channelStep + n * sampleStep];
         uint32_t magnitudeBits;
         memcpy(&magnitudeBits, &x, sizeof(magnitudeBits));
         magnitudeBits &= 0x7FFFFFFFU;
         peakBits = (magnitudeBits > peakBits) ? magnitudeBits : peakBits;
      }
      peakBits = (peakBits < 0x7E800000U) ? peakBits : 0x7E800000U;
      float peak;
      memcpy(&peak, &peakBits, sizeof(peak));

      // one attack/release step per block; a step that rounds back to the old value lands on the peak
      float value       = envelopeValues[ch];
      float coefficient = (value < peak) ? attackCoefficient : releaseCoefficient;
      float next        = (peak * coefficient) + (value * (1.0f - coefficient));
      next              = (next == value) ? peak : next;
      envelopeValues[ch] = next;

      // inclusive threshold compare, then the hold keeps the flag on for holdFrames frames
      int32_t raised    = (thresholdCoefficient <= next) ? 1 : 0;
      int32_t holdCount = holdCounts[ch];
      pOutLocal[ch]     = ((raised != 0) || (holdCount > 0)) ? 1 : 0;
      holdCounts[ch]    = (raised != 0) ? holdFrames : ((holdCount > 0) ? (holdCount - 1) : 0);
   }
   return;
}

template void AUDIOLIB_clippingDetector_exec_cn<float>(void    *pIn,
                                                       void    *pOut,
                                                       size_t   widthIn,
                                                       size_t   heightIn,
                                                       size_t   strideIn,
                                                       uint8_t  isInterleave);

void AUDIOLIB_clippingDetector_cn(void    *pIn,
                                  void    *pOut,
                                  uint32_t data_type,
                                  size_t   widthIn,
                                  size_t   heightIn,
                                  size_t   strideIn,
                                  uint8_t  isInterleave)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_clippingDetector_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, isInterleave);
   }
}
