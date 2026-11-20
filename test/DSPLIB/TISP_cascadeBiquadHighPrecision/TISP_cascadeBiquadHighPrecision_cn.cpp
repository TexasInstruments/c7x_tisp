// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_cascadeBiquadHighPrecision_cn.h"

// Reference state, owned by the test: the natural C handle of DSPLIB_cascadeBiquadHighPrecision, its coefficient
// buffer, its filter state and the raw coefficients in the order of the kernel
DSPLIB_kernelHandle getCnHandle();
float              *getCnCoeffs();
float              *getCnState();
float              *getCnRawCoeffs();

DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn_initArgs(const TISP_cascadeBiquadHighPrecision_testParams_t &prm,
                                                          DSPLIB_cascadeBiquadHighPrecision_InitArgs *pKerInitArgs,
                                                          DSPLIB_bufParams2D_t                       *pCoeffBufParams)
{
   pKerInitArgs->funcStyle       = DSPLIB_FUNCTION_NATC;
   pKerInitArgs->dataSize        = prm.dataSize;
   pKerInitArgs->numStages       = prm.numStages;
   pKerInitArgs->numChannels     = prm.numChannels;
   pKerInitArgs->enableNChCoeffs = prm.enableNChCoeffs;
   pKerInitArgs->enableSmoothing = (prm.smoothingTimeMs > 0.0f) ? 1U : 0U;
   pKerInitArgs->smoothingCoeff  = 1.0f;

   DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(
       prm.smoothingTimeMs, prm.sampleRate, prm.dataSize, &pKerInitArgs->smoothingCoeff);
   if (status == DSPLIB_SUCCESS) {
      status = DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(DSPLIB_FLOAT32, prm.numStages, prm.numChannels,
                                                                    prm.enableNChCoeffs, pKerInitArgs->enableSmoothing,
                                                                    pCoeffBufParams);
   }
   return status;
}

DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn_init(const TISP_cascadeBiquadHighPrecision_testParams_t &prm)
{
   DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs;
   DSPLIB_bufParams2D_t                       bufParamsCoeff;
   DSPLIB_bufParams2D_t bufParamsIn  = {DSPLIB_FLOAT32, prm.numChannels, prm.dataSize, (int32_t) prm.dataPitch};
   DSPLIB_bufParams2D_t bufParamsVar = {DSPLIB_FLOAT32, prm.numChannels,
                                        prm.numStages * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS,
                                        (int32_t) prm.filterVarPitch};

   DSPLIB_STATUS status = TISP_cascadeBiquadHighPrecision_cn_initArgs(prm, &kerInitArgs, &bufParamsCoeff);
   if (status == DSPLIB_SUCCESS) {
      status = DSPLIB_cascadeBiquadHighPrecision_init(getCnHandle(), &bufParamsIn, &bufParamsCoeff, &bufParamsVar,
                                                      &bufParamsIn, &kerInitArgs);
   }
   memset(getCnState(), 0, bufParamsVar.dim_y * bufParamsVar.stride_y);
   return status;
}

DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn_set(const TISP_cascadeBiquadHighPrecision_testParams_t &prm,
                                                     const void                                         *pRawCoeffs)
{
   DSPLIB_STATUS status = DSPLIB_cascadeBiquadHighPrecision_reorderCoeffs(
       prm.numStages, prm.numChannels, prm.enableNChCoeffs, pRawCoeffs, getCnRawCoeffs());
   if (status == DSPLIB_SUCCESS) {
      status = DSPLIB_cascadeBiquadHighPrecision_set(getCnHandle(), getCnRawCoeffs(), getCnCoeffs());
   }
   return status;
}

DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn(void *pIn, void *pOut)
{
   return DSPLIB_cascadeBiquadHighPrecision_exec(getCnHandle(), pIn, getCnCoeffs(), getCnState(), pOut);
}
