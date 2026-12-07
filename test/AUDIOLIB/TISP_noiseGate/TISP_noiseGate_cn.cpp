// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_noiseGate_cn.h"
#include <audiolib.h>
#include <float.h>
#include <string.h>

float    *getAttackCoefficient();
float    *getReleaseCoefficient();
float    *getLowerThreshold();
float    *getUpperThreshold();
int32_t  *getHoldBlocks();
float    *getOpenCoefficient();
float    *getCloseCoefficient();
float    *getFloorGain();
float    *getRmsCoefficient();
float    *getEnergy();
int32_t  *getIsOpen();
int32_t  *getHoldCount();
float    *getTargetGain();
float    *getFadeCoefficient();
float    *getCurrentGain();
float    *getRmsLevel();
float    *getDelayLine();
uint32_t *getBypassMode();

/* New coefficients from the tunables (times in seconds); the levels, the gate state, the hold, the gain and the delay
 * line are kept, as the node's setParams keeps them, and the fade restarts from the current gain towards the target of
 * the current decision with the new floor and times. The coefficients are computed as the kernels' set functions
 * compute them: the level ones as AUDIOLIB_envelopeDetector_set with time / B, the fade poles as
 * AUDIOLIB_gainSmoothing_set with the time in ms; the thresholds with pow in double, rounded once, times 2 for kPeak
 * (the level is the squared peak, the threshold is for the squared peak / 2). */
void AUDIOLIB_noiseGate_cn_set(int32_t  samplingRate,
                               uint32_t levelDetector,
                               float    rmsTime,
                               float    thresholdDb,
                               float    deltaDb,
                               float    holdTime,
                               float    attackTime,
                               float    releaseTime,
                               float    openTime,
                               float    closeTime,
                               float    floorGain,
                               uint32_t bypassMode,
                               size_t   blockSize)
{
   float fs         = (float) samplingRate;
   float blockSizeF = (float) blockSize;
   float scale      = (levelDetector == 1U) ? 2.0f : 1.0f;

   *getAttackCoefficient()  = 1.0f - expf(-1.0f / (fs * (attackTime / blockSizeF)));
   *getReleaseCoefficient() = 1.0f - expf(-1.0f / (fs * (releaseTime / blockSizeF)));
   *getLowerThreshold()     = scale * (float) pow(10.0, (double) ((thresholdDb - deltaDb) / 10.0f));
   *getUpperThreshold()     = scale * (float) pow(10.0, (double) ((thresholdDb + deltaDb) / 10.0f));
   *getHoldBlocks()         = (int32_t) (((holdTime * fs) / blockSizeF) + 0.5f);
   *getHoldCount()          = (*getHoldCount() < *getHoldBlocks()) ? *getHoldCount() : *getHoldBlocks();
   *getOpenCoefficient()    = expf(-1.0f / (fs * ((openTime * 1000.0f) / 1000.0f)));
   *getCloseCoefficient()   = expf(-1.0f / (fs * ((closeTime * 1000.0f) / 1000.0f)));
   *getFloorGain()          = floorGain;
   *getRmsCoefficient()     = 1.0f - (float) exp((double) (-blockSizeF / (fs * rmsTime)));
   *getBypassMode()         = bypassMode;

   *getTargetGain()      = (*getIsOpen() != 0) ? 1.0f : floorGain;
   *getFadeCoefficient() = (*getIsOpen() != 0) ? *getOpenCoefficient() : *getCloseCoefficient();
   return;
}

/* Gate: level per channel, max link, one attack/release step of the level, hysteresis and hold, then the lookahead
 * delay and the one-pole gain g[n] = a * g[n-1] + (1 - a) * T on the delayed frame. The target is constant within the
 * frame, so g[n] = T + (g[-1] - T) * a^(n+1), taken in double and rounded once: a float recursion stops moving once
 * (1 - a) * |T - g| is below half an ulp of g (at 1 - g ~ 2.9e-5 for a 0.02 s fade at 48 kHz). */
template <typename dataType>
void AUDIOLIB_noiseGate_gate_exec_cn(void    *pIn,
                                     void    *pOut,
                                     size_t   widthIn,
                                     size_t   heightIn,
                                     size_t   strideIn,
                                     size_t   strideOut,
                                     uint32_t levelDetector,
                                     uint32_t lookaheadSamples)
{
   dataType *pInLocal  = (dataType *) pIn;
   dataType *pOutLocal = (dataType *) pOut;
   float    *rmsLevel  = getRmsLevel();
   float    *delayLine = getDelayLine();
   float    *energy    = getEnergy();
   int32_t  *isOpen    = getIsOpen();
   int32_t  *holdCount = getHoldCount();

   // level per channel and the max link: the average energy (kBlockEnergy), its one-pole across frames (kRms), or the
   // squared peak (kPeak)
   float linkedLevel = 0.0f;
   for (size_t ch = 0; ch < heightIn; ch++) {
      float sum  = 0.0f;
      float peak = 0.0f;
      for (size_t n = 0; n < widthIn; n++) {
         float x = (float) pInLocal[ch * strideIn + n];
         sum += x * x;
         peak = (fabsf(x) > peak) ? fabsf(x) : peak;
      }
      float level = sum * (1.0f / (float) widthIn);
      if (levelDetector == 2U) {
         float coefficient = *getRmsCoefficient();
         rmsLevel[ch]      = (coefficient * level) + ((1.0f - coefficient) * rmsLevel[ch]);
         level             = rmsLevel[ch];
      }
      else if (levelDetector == 1U) {
         level = peak;
      }
      linkedLevel = (level > linkedLevel) ? level : linkedLevel;
   }
   if (levelDetector == 1U) {
      linkedLevel = linkedLevel * linkedLevel;
   }

   // the level, then the decision: an open gate counts the hold down while the level is below the lower threshold and
   // closes when it reaches 0, a closed gate opens above the upper threshold; both restart the hold otherwise
   float coefficient = (linkedLevel > *energy) ? *getAttackCoefficient() : *getReleaseCoefficient();
   *energy           = *energy + (coefficient * (linkedLevel - *energy));
   int32_t below     = (*energy < *getLowerThreshold()) ? 1 : 0;
   int32_t above     = (*energy > *getUpperThreshold()) ? 1 : 0;
   int32_t count     = (below != 0) ? (*holdCount - 1) : *getHoldBlocks();
   int32_t open      = (*isOpen != 0) ? ((count > 0) ? 1 : 0) : above;
   *holdCount        = (*isOpen != 0) ? count : *getHoldBlocks();
   if (open != *isOpen) {
      *getTargetGain()      = (open != 0) ? 1.0f : *getFloorGain();
      *getFadeCoefficient() = (open != 0) ? *getOpenCoefficient() : *getCloseCoefficient();
   }
   *isOpen = open;

   double pole   = (double) *getFadeCoefficient();
   double target = (double) *getTargetGain();
   double delta  = (double) *getCurrentGain() - target;
   double power  = 1.0;
   float  gain   = *getCurrentGain();
   for (size_t n = 0; n < widthIn; n++) {
      power *= pole;
      gain = (float) (target + (delta * power));
      // the input delayed by lookaheadSamples: the delay line holds the last lookaheadSamples samples of each channel
      for (size_t ch = 0; ch < heightIn; ch++) {
         float delayed                 = (n < lookaheadSamples) ? delayLine[ch * lookaheadSamples + n]
                                                                : (float) pInLocal[ch * strideIn + (n - lookaheadSamples)];
         pOutLocal[ch * strideOut + n] = (dataType) (delayed * gain);
      }
   }
   *getCurrentGain() = gain;

   // the delay line moves on by widthIn samples (forward copy: each element is read before it is overwritten)
   for (size_t ch = 0; ch < heightIn; ch++) {
      for (size_t j = 0; j < lookaheadSamples; j++) {
         delayLine[ch * lookaheadSamples + j] =
             ((j + widthIn) < lookaheadSamples) ? delayLine[ch * lookaheadSamples + j + widthIn]
                                                : (float) pInLocal[ch * strideIn + (j + widthIn - lookaheadSamples)];
      }
   }
   return;
}

/* Bypass: the input copied to the output undelayed; switching bypass on clears the state (the test does that, as the
 * node's setParams does) */
template <typename dataType>
void AUDIOLIB_noiseGate_bypass_exec_cn(void *pIn, void *pOut, size_t widthIn, size_t heightIn, size_t strideIn,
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

void AUDIOLIB_noiseGate_cn(void    *pIn,
                           void    *pOut,
                           uint32_t data_type,
                           size_t   widthIn,
                           size_t   heightIn,
                           size_t   strideIn,
                           size_t   strideOut,
                           uint32_t levelDetector,
                           uint32_t lookaheadSamples)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      if (*getBypassMode() != 0U) {
         AUDIOLIB_noiseGate_bypass_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut);
      }
      else {
         AUDIOLIB_noiseGate_gate_exec_cn<float>(pIn, pOut, widthIn, heightIn, strideIn, strideOut, levelDetector,
                                                lookaheadSamples);
      }
   }
}
