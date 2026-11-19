// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_panning_cn.h"
#include <audiolib.h>
#include <float.h>
#include <math.h>
#include <string.h>

#define TISP_PANNING_CN_PI (3.14159265358979323846f)

int32_t TISP_panning_cn_init(TISP_panning_cnState_t *pState, const int32_t *channelConfig, uint32_t numChannels)
{
   if (numChannels > TISP_PANNING_CN_MAX_CHANNELS) {
      return -1;
   }

   memset(pState, 0, sizeof(*pState));
   pState->numChannels = numChannels;

   /* Directional channels, insertion-sorted (stable) by azimuth */
   float    azimuth[TISP_PANNING_CN_MAX_CHANNELS];
   uint32_t numValid = 0U;
   for (uint32_t i = 0U; i < numChannels; i++) {
      if (channelConfig[i] == (int32_t) AUDIOLIB_CHANNEL_LOW_FREQUENCY_EFFECTS) {
         continue;
      }
      const float az = gChannelPositionMap[channelConfig[i]].azimuth;
      uint32_t    j  = numValid;
      while ((j > 0U) && (azimuth[j - 1U] > az)) {
         azimuth[j]             = azimuth[j - 1U];
         pState->sortedIndex[j] = pState->sortedIndex[j - 1U];
         j--;
      }
      azimuth[j]             = az;
      pState->sortedIndex[j] = i;
      numValid++;
   }

   /* Collapse co-located channels into nodes */
   for (uint32_t i = 0U; i < numValid; i++) {
      if ((pState->nodeCount == 0U) || (azimuth[i] != pState->nodeAzimuth[pState->nodeCount - 1U])) {
         pState->nodeAzimuth[pState->nodeCount] = azimuth[i];
         pState->nodeFirst[pState->nodeCount]   = i;
         pState->nodeSize[pState->nodeCount]  = 1U;
         pState->nodeCount++;
      }
      else {
         pState->nodeSize[pState->nodeCount - 1U]++;
      }
   }

   return (pState->nodeCount < 2U) ? -1 : 0;
}

static void TISP_panning_cn_setNode(TISP_panning_cnState_t *pState, uint32_t node, float gain)
{
   for (uint32_t k = 0U; k < pState->nodeSize[node]; k++) {
      pState->target[pState->sortedIndex[pState->nodeFirst[node] + k]] = gain;
   }
}

void TISP_panning_cn_set(TISP_panning_cnState_t *pState,
                         float                   sourceAzimuth,
                         float                   smoothingTime,
                         int32_t                 samplingRate)
{
   const uint32_t last = pState->nodeCount - 1U;

   memset(pState->target, 0, sizeof(pState->target));

   /* Wrap into [-180, 180] */
   float az = fmodf(sourceAzimuth + 180.0f, 360.0f);
   if (az < 0.0f) {
      az += 360.0f;
   }
   az -= 180.0f;

   uint32_t left = last;
   for (uint32_t i = 0U; i < last; i++) {
      if ((pState->nodeAzimuth[i] <= az) && (az < pState->nodeAzimuth[i + 1U])) {
         left = i;
         break;
      }
   }
   const uint32_t right = (left == last) ? 0U : (left + 1U);

   const float r1  = pState->nodeAzimuth[left] * (TISP_PANNING_CN_PI / 180.0f);
   const float r2  = pState->nodeAzimuth[right] * (TISP_PANNING_CN_PI / 180.0f);
   const float rs  = az * (TISP_PANNING_CN_PI / 180.0f);
   const float l1X = cosf(r1), l1Y = sinf(r1), l2X = cosf(r2), l2Y = sinf(r2);
   const float pX = cosf(rs), pY = sinf(rs);
   const float det = (l1X * l2Y) - (l1Y * l2X);

   float g1 = 0.0f, g2 = 0.0f;
   if (fabsf(det) >= 1e-6f) {
      /* Cramer's rule for [l1 l2] g = p */
      g1 = ((pX * l2Y) - (pY * l2X)) / det;
      g2 = ((l1X * pY) - (l1Y * pX)) / det;
   }

   if ((g1 > 0.0f) && (g2 > 0.0f)) {
      const float norm = sqrtf((g1 * g1) + (g2 * g2));
      TISP_panning_cn_setNode(pState, left, g1 / norm);
      TISP_panning_cn_setNode(pState, right, g2 / norm);
   }
   else {
      float    minDistance = FLT_MAX;
      uint32_t nearest     = 0U;
      for (uint32_t i = 0U; i <= last; i++) {
         float d = fabsf(az - pState->nodeAzimuth[i]);
         d       = (d > 180.0f) ? (360.0f - d) : d;
         if (d < minDistance) {
            minDistance = d;
            nearest     = i;
         }
      }
      TISP_panning_cn_setNode(pState, nearest, 1.0f);
   }

   const float samplesPerTimeConstant = (float) samplingRate * (smoothingTime / 1000.0f);
   if (samplesPerTimeConstant <= 0.0f) {
      pState->alpha = 0.0f;
      memcpy(pState->current, pState->target, sizeof(float) * pState->numChannels);
   }
   else {
      pState->alpha = expf(-1.0f / samplesPerTimeConstant);
   }
}

void TISP_panning_cn_exec(TISP_panning_cnState_t *pState,
                          const float            *pIn,
                          float                  *pOut,
                          size_t                  numSamples,
                          size_t                  strideIn,
                          size_t                  strideOut,
                          uint32_t                isInterleave)
{
   const float alpha = pState->alpha;

   for (uint32_t ch = 0U; ch < pState->numChannels; ch++) {
      const float target = pState->target[ch];
      float       gain   = pState->current[ch];
      for (size_t n = 0U; n < numSamples; n++) {
         gain              = (alpha * gain) + ((1.0f - alpha) * target);
         const float x     = (isInterleave == 1U) ? pIn[n * strideIn] : pIn[n];
         const size_t outI = (isInterleave == 1U) ? ((n * strideOut) + ch) : ((ch * strideOut) + n);
         pOut[outI]        = x * gain;
      }
      pState->current[ch] = gain;
   }
}
