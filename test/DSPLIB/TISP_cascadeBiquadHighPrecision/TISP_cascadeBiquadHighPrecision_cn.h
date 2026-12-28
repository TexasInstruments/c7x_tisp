// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dsplib.h>

#include "TISP_cascadeBiquadHighPrecision_idat.h"

DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn_initArgs(const TISP_cascadeBiquadHighPrecision_testParams_t &prm,
                                                          DSPLIB_cascadeBiquadHighPrecision_InitArgs *pKerInitArgs,
                                                          DSPLIB_bufParams2D_t                       *pCoeffBufParams);
DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn_init(const TISP_cascadeBiquadHighPrecision_testParams_t &prm);
DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn_set(const TISP_cascadeBiquadHighPrecision_testParams_t &prm,
                                                     const void                                         *pRawCoeffs);
DSPLIB_STATUS TISP_cascadeBiquadHighPrecision_cn(void *pIn, void *pOut);
