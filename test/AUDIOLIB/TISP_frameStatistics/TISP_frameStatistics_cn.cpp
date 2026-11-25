// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_frameStatistics_cn.h"
#include <audiolib.h>
#include <float.h>

#if defined(HOST_EMULATION)
#define RESTRICT
#else
#define RESTRICT restrict
#endif

template <typename dataType>
void AUDIOLIB_frameStatistics_exec_cn(void    *pIn,
                                      void    *pOut,
                                      void    *pOutIndex,
                                      uint32_t statisticsType,
                                      size_t   widthIn,
                                      size_t   heightIn,
                                      size_t   strideIn)
{
   /* Typecast void pointers to respective data type */
   dataType *pInLocal       = (dataType *) pIn;
   dataType *pOutLocal      = (dataType *) pOut;
   int32_t  *pOutIndexLocal = (int32_t *) pOutIndex;

   // One statistic across the channels (rows) at every sample time (column)
   for (size_t j = 0; j < widthIn; j++) {
      double  result = 0.0;
      int32_t index  = 0;

      if (statisticsType <= AUDIOLIB_FRAMESTATISTICS_MIN_ABS) {
         // Strict compares in channel order: ties keep the lowest channel, and a NaN never compares true
         bool isMax =
             (statisticsType == AUDIOLIB_FRAMESTATISTICS_MAX) || (statisticsType == AUDIOLIB_FRAMESTATISTICS_MAX_ABS);
         bool     isAbs = (statisticsType >= AUDIOLIB_FRAMESTATISTICS_MAX_ABS);
         dataType best  = (dataType) INFINITY;
         if (statisticsType == AUDIOLIB_FRAMESTATISTICS_MAX) {
            best = (dataType) -INFINITY;
         }
         else if (statisticsType == AUDIOLIB_FRAMESTATISTICS_MAX_ABS) {
            best = (dataType) 0;
         }
         for (size_t i = 0; i < heightIn; i++) {
            dataType x = pInLocal[i * strideIn + j];
            if (isAbs) {
               x = (dataType) fabs(x);
            }
            if ((isMax && (x > best)) || (!isMax && (x < best))) {
               best  = x;
               index = (int32_t) i;
            }
         }
         result = (double) best;
      }
      else {
         // Sums in double, two-pass population variance
         double sum        = 0.0;
         double sumSquares = 0.0;
         for (size_t i = 0; i < heightIn; i++) {
            double x = (double) pInLocal[i * strideIn + j];
            sum += x;
            sumSquares += x * x;
         }
         double mean          = sum / (double) heightIn;
         double sumDeviations = 0.0;
         for (size_t i = 0; i < heightIn; i++) {
            double deviation = (double) pInLocal[i * strideIn + j] - mean;
            sumDeviations += deviation * deviation;
         }
         double variance = sumDeviations / (double) heightIn;

         if (statisticsType == AUDIOLIB_FRAMESTATISTICS_MEAN) {
            result = mean;
         }
         else if (statisticsType == AUDIOLIB_FRAMESTATISTICS_RMS) {
            result = sqrt(sumSquares / (double) heightIn);
         }
         else if (statisticsType == AUDIOLIB_FRAMESTATISTICS_STDDEV) {
            result = sqrt(variance);
         }
         else if (statisticsType == AUDIOLIB_FRAMESTATISTICS_VARIANCE) {
            result = variance;
         }
         else if (statisticsType == AUDIOLIB_FRAMESTATISTICS_AVG_ENERGY) {
            result = sumSquares / (double) heightIn;
         }
         else if (statisticsType == AUDIOLIB_FRAMESTATISTICS_SUM) {
            result = sum;
         }
         else {
            result = sumSquares;
         }
      }

      pOutLocal[j]      = (dataType) result;
      pOutIndexLocal[j] = index;
   }
   return;
}

template void AUDIOLIB_frameStatistics_exec_cn<float>(void    *pIn,
                                                      void    *pOut,
                                                      void    *pOutIndex,
                                                      uint32_t statisticsType,
                                                      size_t   widthIn,
                                                      size_t   heightIn,
                                                      size_t   strideIn);
template void AUDIOLIB_frameStatistics_exec_cn<double>(void    *pIn,
                                                       void    *pOut,
                                                       void    *pOutIndex,
                                                       uint32_t statisticsType,
                                                       size_t   widthIn,
                                                       size_t   heightIn,
                                                       size_t   strideIn);

void AUDIOLIB_frameStatistics_cn(void    *pIn,
                                 void    *pOut,
                                 void    *pOutIndex,
                                 uint32_t data_type,
                                 uint32_t statisticsType,
                                 size_t   widthIn,
                                 size_t   heightIn,
                                 size_t   strideIn)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_frameStatistics_exec_cn<float>(pIn, pOut, pOutIndex, statisticsType, widthIn, heightIn, strideIn);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_frameStatistics_exec_cn<double>(pIn, pOut, pOutIndex, statisticsType, widthIn, heightIn, strideIn);
   }
}
