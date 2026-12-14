// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_dynamicRangeCompressor_cn.h"
#include <audiolib.h>
#include <float.h>
#include <string.h>

float    *getRmsCoefficient();
float    *getAttackCoefficient();
float    *getReleaseCoefficient();
float    *getThresholdDb();
float    *getSlope();
float    *getKneeDb();
float    *getHalfKnee();
float    *getKneeScale();
float    *getMakeupDb();
uint32_t *getLinkMode();
uint32_t *getBypassMode();
float    *getRmsLevel();
float    *getGainDb();
float    *getGainPrev();
float    *getDelayLine();

/* New coefficients from the tunables (times in seconds); the levels, the gain and the delay line are kept, as the
 * node's setParams keeps them. The one-pole coefficients 1 - exp(-B / (fs * time)) are taken in double and rounded
 * once, as the node computes them. */
void AUDIOLIB_dynamicRangeCompressor_cn_set(int32_t  samplingRate,
                                            float    rmsTime,
                                            float    thresholdDb,
                                            float    ratio,
                                            float    kneeDb,
                                            float    attackTime,
                                            float    releaseTime,
                                            float    makeupDb,
                                            uint32_t linkMode,
                                            uint32_t bypassMode,
                                            size_t   blockSize)
{
   double fs         = (double) samplingRate;
   double blockSizeD = (double) blockSize;

   *getRmsCoefficient()     = (float) (1.0 - exp(-blockSizeD / (fs * (double) rmsTime)));
   *getAttackCoefficient()  = (float) (1.0 - exp(-blockSizeD / (fs * (double) attackTime)));
   *getReleaseCoefficient() = (float) (1.0 - exp(-blockSizeD / (fs * (double) releaseTime)));
   *getThresholdDb()        = thresholdDb;
   *getSlope()              = (1.0f / ratio) - 1.0f;
   *getKneeDb()             = kneeDb;
   *getHalfKnee()           = kneeDb * 0.5f;
   *getKneeScale()          = (kneeDb > 0.0f) ? (1.0f / (2.0f * kneeDb)) : 0.0f;
   *getMakeupDb()           = makeupDb;
   *getLinkMode()           = linkMode;
   *getBypassMode()         = bypassMode;
   return;
}

/* Bits of a float as an int32_t, and back */
static int32_t AUDIOLIB_dynamicRangeCompressor_floatBits_cn(float value)
{
   int32_t bits;
   memcpy(&bits, &value, sizeof(bits));
   return bits;
}

static float AUDIOLIB_dynamicRangeCompressor_bitsFloat_cn(int32_t bits)
{
   float value;
   memcpy(&value, &bits, sizeof(value));
   return value;
}

/* Compressor: level per channel (+ 1e-30), the link, the level in dB, the gain law and one attack/release step in
 * dB, the linear gain, then the gain ramped across the frame from the previous frame's gain on the input delayed by
 * lookaheadSamples. Every level (and the kept kRms level) is clamped to [0, FLT_MAX] on its bits, so a NaN or Inf
 * level reads FLT_MAX; the level in dB is 10 log10(2) * log2 with log2 = exponent + x * cubic(x) from the bits, the
 * linear gain 2^(G log2(10) / 20) = 2^n * quartic(f), as the node computes them. */
template <typename dataType>
void AUDIOLIB_dynamicRangeCompressor_compress_exec_cn(void    *pIn,
                                                      void    *pOut,
                                                      size_t   widthIn,
                                                      size_t   heightIn,
                                                      size_t   strideIn,
                                                      size_t   strideOut,
                                                      size_t   isInterleave,
                                                      uint32_t levelDetector,
                                                      uint32_t lookaheadSamples)
{
   dataType *pInLocal  = (dataType *) pIn;
   dataType *pOutLocal = (dataType *) pOut;
   float    *rmsLevel  = getRmsLevel();
   float    *gainDb    = getGainDb();
   float    *gainPrev  = getGainPrev();
   float    *delayLine = getDelayLine();
   int32_t   maxBits   = 0;
   float     level[64];

   // samples are rows when interleaved, columns otherwise
   size_t numSamples  = (isInterleave == 1) ? heightIn : widthIn;
   size_t numChannels = (isInterleave == 1) ? widthIn : heightIn;
   size_t inStepCh    = (isInterleave == 1) ? 1U : strideIn;
   size_t inStepN     = (isInterleave == 1) ? strideIn : 1U;
   size_t outStepCh   = (isInterleave == 1) ? 1U : strideOut;
   size_t outStepN    = (isInterleave == 1) ? strideOut : 1U;

   for (size_t ch = 0; ch < numChannels; ch++) {
      float sum  = 0.0f;
      float peak = 0.0f;
      for (size_t n = 0; n < numSamples; n++) {
         float x = (float) pInLocal[ch * inStepCh + n * inStepN];
         sum += x * x;
         peak = (fabsf(x) > peak) ? fabsf(x) : peak;
      }
      float value = sum * (1.0f / (float) numSamples);
      if (levelDetector == 2U) {
         float   coefficient = *getRmsCoefficient();
         float   rms         = (coefficient * value) + ((1.0f - coefficient) * rmsLevel[ch]);
         int32_t rmsBits     = AUDIOLIB_dynamicRangeCompressor_floatBits_cn(rms) & 0x7FFFFFFF;
         rmsLevel[ch] = AUDIOLIB_dynamicRangeCompressor_bitsFloat_cn((rmsBits < 0x7F7FFFFF) ? rmsBits : 0x7F7FFFFF);
         value        = rmsLevel[ch];
      }
      else if (levelDetector == 1U) {
         value = peak * (0.5f * peak);
      }
      int32_t bits = AUDIOLIB_dynamicRangeCompressor_floatBits_cn(value) & 0x7FFFFFFF;
      bits         = (bits < 0x7F7FFFFF) ? bits : 0x7F7FFFFF;
      maxBits      = (bits > maxBits) ? bits : maxBits;
      level[ch]    = AUDIOLIB_dynamicRangeCompressor_bitsFloat_cn(bits) + 1e-30f;
   }
   float maxLevel = AUDIOLIB_dynamicRangeCompressor_bitsFloat_cn(maxBits) + 1e-30f;

   for (size_t ch = 0; ch < numChannels; ch++) {
      float   linked   = (*getLinkMode() == 0U) ? maxLevel : level[ch];
      int32_t bits     = AUDIOLIB_dynamicRangeCompressor_floatBits_cn(linked);
      float   x        = AUDIOLIB_dynamicRangeCompressor_bitsFloat_cn((bits & 0x007FFFFF) | 0x3F800000) - 1.0f;
      float   exponent = (float) ((bits >> 23) - 127);
      float   log2Lev  = exponent + (x * (((((-0.0828558035f * x) + 0.321871447f) * x) - 0.677739137f) * x + 1.43863745f));
      float   levelDb  = 3.010299957f * log2Lev;
      float inKnee   = (levelDb - *getThresholdDb()) + *getHalfKnee();
      float knee     = (inKnee > 0.0f) ? inKnee : 0.0f;
      knee           = (knee > *getKneeDb()) ? *getKneeDb() : knee;
      float overKnee = (levelDb - *getThresholdDb()) - *getHalfKnee();
      float over     = (overKnee > 0.0f) ? overKnee : 0.0f;
      float targetDb = (*getSlope() * (((knee * knee) * *getKneeScale()) + over)) + *getMakeupDb();
      float isAttack = (targetDb < gainDb[ch]) ? 1.0f : 0.0f;
      float coeff    = *getReleaseCoefficient() + ((*getAttackCoefficient() - *getReleaseCoefficient()) * isAttack);
      gainDb[ch]     = gainDb[ch] + (coeff * (targetDb - gainDb[ch]));

      float t     = gainDb[ch] * 0.1660964047f;
      float n     = (t + 12582912.0f) - 12582912.0f;
      float f     = t - n;
      float p     = (((((0.00967604675f * f) + 0.0559221193f) * f + 0.240221072f) * f + 0.693121024f) * f) + 1.00000008f;
      float gain  = AUDIOLIB_dynamicRangeCompressor_bitsFloat_cn(AUDIOLIB_dynamicRangeCompressor_floatBits_cn(p) +
                                                                ((int32_t) n * 8388608));
      float start = gainPrev[ch];
      float step  = gain - start;
      for (size_t n = 0; n < numSamples; n++) {
         float  ramp    = (float) ((double) (n + 1U) / (double) numSamples);
         size_t inIdx   = ch * inStepCh + (n - lookaheadSamples) * inStepN;
         float  delayed = (n < lookaheadSamples) ? delayLine[ch * lookaheadSamples + n] : (float) pInLocal[inIdx];
         pOutLocal[ch * outStepCh + n * outStepN] = (dataType) (delayed * (start + (step * ramp)));
      }
      gainPrev[ch] = start + step;
   }

   // the delay line moves on by numSamples samples (forward copy: each element is read before it is overwritten)
   for (size_t ch = 0; ch < numChannels; ch++) {
      for (size_t j = 0; j < lookaheadSamples; j++) {
         delayLine[ch * lookaheadSamples + j] =
             ((j + numSamples) < lookaheadSamples)
                 ? delayLine[ch * lookaheadSamples + j + numSamples]
                 : (float) pInLocal[ch * inStepCh + (j + numSamples - lookaheadSamples) * inStepN];
      }
   }
   return;
}

/* Bypass: the input copied to the output undelayed; switching bypass on clears the state (the test does that, as the
 * node's setParams does) */
template <typename dataType>
void AUDIOLIB_dynamicRangeCompressor_bypass_exec_cn(void  *pIn,
                                                    void  *pOut,
                                                    size_t widthIn,
                                                    size_t heightIn,
                                                    size_t strideIn,
                                                    size_t strideOut)
{
   dataType *pInLocal  = (dataType *) pIn;
   dataType *pOutLocal = (dataType *) pOut;

   for (size_t ch = 0; ch < heightIn; ch++) {
      for (size_t n = 0; n < widthIn; n++) {
         pOutLocal[ch * strideOut + n] = pInLocal[ch * strideIn + n];
      }
   }
   return;
}

void AUDIOLIB_dynamicRangeCompressor_cn(void    *pIn,
                                        void    *pOut,
                                        uint32_t data_type,
                                        size_t   widthIn,
                                        size_t   heightIn,
                                        size_t   strideIn,
                                        size_t   strideOut,
                                        size_t   isInterleave,
                                        uint32_t levelDetector,
                                        uint32_t lookaheadSamples)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      if (*getBypassMode() != 0U) {
         AUDIOLIB_dynamicRangeCompressor_bypass_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut);
      }
      else {
         AUDIOLIB_dynamicRangeCompressor_compress_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut,
                                                                 isInterleave, levelDetector, lookaheadSamples);
      }
   }
}
