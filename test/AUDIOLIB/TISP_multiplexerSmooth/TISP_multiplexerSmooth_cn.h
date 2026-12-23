// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_multiplexerSmooth.hpp"

/**
 * @brief Natural C reference implementation of the multiplexer with smooth source switching.
 *
 * Routes input @c *currentIdx to the output. When the source differs from @c *prevIdx, the leading
 * @c smoothedSamples samples are crossfaded with the history of the previously routed samples; the history
 * is then refreshed with the leading samples of the routed input.
 *
 * @param[in]     pIn               Array of pointers to the input buffers, one per source
 * @param[in,out] pHistory          Dense history of the routed samples [height x smoothedSamples] (planar) or
 *                                  [smoothedSamples x width] (interleaved)
 * @param[in]     pGainFadeOut      Fade-out (cos) gains, smoothedSamples elements
 * @param[in]     pGainFadeIn       Fade-in (sin) gains, smoothedSamples elements
 * @param[out]    pOut              Output buffer
 * @param[in]     width             Buffer width in elements
 * @param[in]     height            Buffer height in rows
 * @param[in]     inputs            Number of sources
 * @param[in]     strideInElements  Input pitch in elements
 * @param[in]     strideOutElements Output pitch in elements
 * @param[in,out] prevIdx           Source routed by the previous call
 * @param[in,out] currentIdx        Requested source; an out-of-range request falls back to *prevIdx
 * @param[in]     smoothedSamples   Number of samples to crossfade
 * @param[in]     isInterleave      1 = interleaved (samples x channels), 0 = planar (channels x samples)
 * @param[in]     data_type         AUDIOLIB_FLOAT32 or AUDIOLIB_FLOAT64
 */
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
                                   size_t  *prevIdx,
                                   size_t  *currentIdx,
                                   size_t   smoothedSamples,
                                   size_t   isInterleave,
                                   uint32_t data_type);
