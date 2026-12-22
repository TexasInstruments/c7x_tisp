// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_multiplexerSmooth_cn.h"
#include <audiolib.h>
#include <math.h>

template <typename dataType>
void AUDIOLIB_multiplexerSmooth_exec_cn(void   **pIn,
                                        void    *pHistory,
                                        void    *pGainFadeOut,
                                        void    *pGainFadeIn,
                                        void    *pOut,
                                        size_t   width,
                                        size_t   height,
                                        size_t   inputs,
                                        size_t   strideInElements,
                                        size_t   strideOutElements,
                                        size_t  *pPrevIdx,
                                        size_t  *pCurrentIdx,
                                        size_t   smoothedSamples,
                                        size_t   isInterleave)
{
   dataType *pHist     = (dataType *) pHistory;
   dataType *pGainCos  = (dataType *) pGainFadeOut;
   dataType *pGainSine = (dataType *) pGainFadeIn;
   dataType *pOutLocal = (dataType *) pOut;

   if (*pCurrentIdx >= inputs) {
      *pCurrentIdx = *pPrevIdx;
   }

   const dataType *pInLocal = (const dataType *) pIn[*pCurrentIdx];

   /* The faded region: the leading smoothedSamples samples of every channel */
   const size_t fadeRows = isInterleave ? smoothedSamples : height;
   const size_t fadeCols = isInterleave ? width : smoothedSamples;

   if ((*pPrevIdx == *pCurrentIdx) || (smoothedSamples == 0)) {
      for (size_t row = 0; row < height; row++) {
         for (size_t col = 0; col < width; col++) {
            pOutLocal[row * strideOutElements + col] = pInLocal[row * strideInElements + col];
         }
      }
   }
   else {
      /* Crossfade the previous (history) and the current samples */
      for (size_t row = 0; row < fadeRows; row++) {
         for (size_t col = 0; col < fadeCols; col++) {
            const size_t sample = isInterleave ? row : col;
            pOutLocal[row * strideOutElements + col] = pInLocal[row * strideInElements + col] * pGainSine[sample] +
                                                       pHist[row * fadeCols + col] * pGainCos[sample];
         }
      }

      /* Copy the samples that are not faded */
      for (size_t row = 0; row < height; row++) {
         for (size_t col = 0; col < width; col++) {
            const size_t sample = isInterleave ? row : col;
            if (sample >= smoothedSamples) {
               pOutLocal[row * strideOutElements + col] = pInLocal[row * strideInElements + col];
            }
         }
      }
   }

   /* Keep the leading samples of the routed input as the history */
   for (size_t row = 0; row < fadeRows; row++) {
      for (size_t col = 0; col < fadeCols; col++) {
         pHist[row * fadeCols + col] = pInLocal[row * strideInElements + col];
      }
   }
}

void AUDIOLIB_multiplexerSmooth_cn(void   **pIn,
                                   void    *pHistory,
                                   void    *pGainFadeOut,
                                   void    *pGainFadeIn,
                                   void    *pOut,
                                   size_t   width,
                                   size_t   height,
                                   size_t   inputs,
                                   size_t   strideInElements,
                                   size_t   strideOutElements,
                                   size_t  *pPrevIdx,
                                   size_t  *pCurrentIdx,
                                   size_t   smoothedSamples,
                                   size_t   isInterleave,
                                   uint32_t data_type)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_multiplexerSmooth_exec_cn<float>(pIn, pHistory, pGainFadeOut, pGainFadeIn, pOut, width, height, inputs,
                                                strideInElements, strideOutElements, pPrevIdx, pCurrentIdx,
                                                smoothedSamples, isInterleave);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_multiplexerSmooth_exec_cn<double>(pIn, pHistory, pGainFadeOut, pGainFadeIn, pOut, width, height,
                                                 inputs, strideInElements, strideOutElements, pPrevIdx, pCurrentIdx,
                                                 smoothedSamples, isInterleave);
   }
}
