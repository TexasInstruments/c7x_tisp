// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_effectBlend_cn.h"
#include <audiolib.h>

namespace {

constexpr double kGainEpsilon = 1e-6;

// Running gains and targets, carried across calls like the kernel handle holds them
double gainDry   = 1.0;
double gainWet   = 0.0;
double targetDry = 1.0;
double targetWet = 0.0;
double alpha     = 0.0;

} // namespace

/* All dry, as AUDIOLIB_effectBlend_init leaves the gains */
void AUDIOLIB_effectBlend_cn_reset()
{
   gainDry   = 1.0;
   gainWet   = 0.0;
   targetDry = 1.0;
   targetWet = 0.0;
   alpha     = 0.0;
}

/* Target gains and smoothing coefficient, as AUDIOLIB_effectBlend_set computes them */
void AUDIOLIB_effectBlend_cn_set(int32_t samplingRate, float mix, uint32_t mixType, float smoothingTime)
{
   const double m = (double) mix;

   if (mixType == 1U) {
      targetDry = sqrt(1.0 - m);
      targetWet = sqrt(m);
   }
   else {
      targetDry = 1.0 - m;
      targetWet = m;
   }

   if (smoothingTime > 0.0f) {
      alpha = exp(-1.0 / ((double) (float) samplingRate * ((double) smoothingTime / 1000.0)));
   }
   else {
      alpha   = 0.0;
      gainDry = targetDry;
      gainWet = targetWet;
   }
}

template <typename dataType>
void AUDIOLIB_effectBlend_exec_cn(void    *pDry,
                                  void    *pWet,
                                  void    *pOut,
                                  size_t   widthIn,
                                  size_t   heightIn,
                                  size_t   strideDry,
                                  size_t   strideWet,
                                  size_t   strideOut,
                                  uint32_t isInterleave)
{
   const dataType *pDryLocal = (const dataType *) pDry;
   const dataType *pWetLocal = (const dataType *) pWet;
   dataType       *pOutLocal = (dataType *) pOut;

   const dataType a             = (dataType) alpha;
   const dataType oneMinusAlpha = (dataType) 1 - a;
   const dataType tDry          = (dataType) targetDry;
   const dataType tWet          = (dataType) targetWet;
   dataType       gDry          = (dataType) gainDry;
   dataType       gWet          = (dataType) gainWet;

   // Planar: one gain update per column (sample), applied down the rows (channels).
   // Interleaved: one gain update per row (sample), applied across the columns (channels).
   const size_t numGainUpdates     = (isInterleave != 0U) ? heightIn : widthIn;
   const size_t elemsPerGainUpdate = (isInterleave != 0U) ? widthIn : heightIn;

   // Gains that reached their targets are held there
   const bool converged =
       (fabs((double) (gDry - tDry)) < kGainEpsilon) && (fabs((double) (gWet - tWet)) < kGainEpsilon);
   if (converged) {
      gDry = tDry;
      gWet = tWet;
   }

   for (size_t upd = 0; upd < numGainUpdates; upd++) {
      if (!converged) {
         gDry = (a * gDry) + (oneMinusAlpha * tDry);
         gWet = (a * gWet) + (oneMinusAlpha * tWet);
      }
      for (size_t e = 0; e < elemsPerGainUpdate; e++) {
         const size_t row = (isInterleave != 0U) ? upd : e;
         const size_t col = (isInterleave != 0U) ? e : upd;

         pOutLocal[(row * strideOut) + col] =
             (pDryLocal[(row * strideDry) + col] * gDry) + (pWetLocal[(row * strideWet) + col] * gWet);
      }
   }

   gainDry = (double) gDry;
   gainWet = (double) gWet;
}

void AUDIOLIB_effectBlend_cn(void    *pDry,
                             void    *pWet,
                             void    *pOut,
                             uint32_t data_type,
                             size_t   widthIn,
                             size_t   heightIn,
                             size_t   strideDry,
                             size_t   strideWet,
                             size_t   strideOut,
                             uint32_t isInterleave)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_effectBlend_exec_cn<float>(pDry, pWet, pOut, widthIn, heightIn, strideDry, strideWet, strideOut,
                                          isInterleave);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_effectBlend_exec_cn<double>(pDry, pWet, pOut, widthIn, heightIn, strideDry, strideWet, strideOut,
                                           isInterleave);
   }
}
