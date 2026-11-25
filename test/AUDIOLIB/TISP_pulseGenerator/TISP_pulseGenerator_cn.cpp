// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_pulseGenerator_cn.h"
#include <audiolib.h>

#if defined(HOST_EMULATION)
#define RESTRICT
#else
#define RESTRICT restrict
#endif

void TISP_pulseGenerator_cn_init(TISP_pulseGenerator_cnState_t *pState)
{
   pState->periodSamples = 1;
   pState->onTimeSamples = 0;
   pState->isOn          = 0;
   pState->count         = 0;
}

void TISP_pulseGenerator_cn_set(TISP_pulseGenerator_cnState_t *pState,
                                float                          period,
                                float                          onTime,
                                int32_t                        isOn,
                                int32_t                        samplingRate)
{
   // Same float operation order as the kernel: ms -> samples, rounded to nearest
   float fs = (float) samplingRate;

   pState->periodSamples = (int32_t) ((period * fs) / 1000.0f + 0.5f);
   pState->onTimeSamples = (int32_t) ((onTime * fs) / 1000.0f + 0.5f);
   if (pState->periodSamples < 1) {
      pState->periodSamples = 1;
   }
   pState->isOn = isOn;
}

template <typename dataType>
void AUDIOLIB_pulseGenerator_exec_cn(TISP_pulseGenerator_cnState_t *pState, void *pOut, size_t widthOut)
{
   /* Typecast void pointers to respective data type */
   dataType *RESTRICT pOutLocal = (dataType *) pOut;

   int32_t count = pState->count;

   for (size_t i = 0; i < widthOut; i++) {
      // idle: isOn is cleared and the last period has finished
      if ((pState->isOn == 0) && (count == 0)) {
         pOutLocal[i] = (dataType) 0.0f;
      }
      else {
         pOutLocal[i] = (count < pState->onTimeSamples) ? (dataType) 1.0f : (dataType) 0.0f;
         count++;
         if (count >= pState->periodSamples) {
            count = 0;
         }
      }
   }
   pState->count = count;
}

template void
AUDIOLIB_pulseGenerator_exec_cn<float>(TISP_pulseGenerator_cnState_t *pState, void *pOut, size_t widthOut);

void AUDIOLIB_pulseGenerator_cn(TISP_pulseGenerator_cnState_t *pState, void *pOut, uint32_t data_type, size_t widthOut)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_pulseGenerator_exec_cn<float>(pState, pOut, widthOut);
   }
}
