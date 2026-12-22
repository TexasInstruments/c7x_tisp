// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_multiplexer.hpp"

/**
 * @brief Natural C reference implementation of the multiplexer kernel.
 *
 * Copies the input selected by *pCurrentIdx to the output. If *pCurrentIdx is out of range, the previously
 * selected index *pPrevIdx is used instead and written back to *pCurrentIdx.
 *
 * @param[in]     pIn                Array of pointers to the input buffers, one per source
 * @param[out]    pOut               Pointer to the output buffer
 * @param[in]     widthIn            Width of every input and of the output, in elements
 * @param[in]     heightIn           Height of every input and of the output, in rows
 * @param[in]     inputs             Number of inputs
 * @param[in]     pPrevIdx           Previously selected input index
 * @param[in,out] pCurrentIdx        Requested input index
 * @param[in]     strideInElementsY  Input row stride in elements
 * @param[in]     strideOutElements  Output row stride in elements
 * @param[in]     data_type          Data type: AUDIOLIB_FLOAT32 or AUDIOLIB_FLOAT64
 */
void AUDIOLIB_multiplexer_cn(void   **pIn,
                             void    *pOut,
                             size_t   widthIn,
                             size_t   heightIn,
                             size_t   inputs,
                             size_t  *prevIdx,
                             size_t  *currentIdx,
                             size_t   strideInElementsY,
                             size_t   strideOutElements,
                             uint32_t data_type);
