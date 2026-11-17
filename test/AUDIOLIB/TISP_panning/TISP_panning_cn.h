// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include <cstddef>
#include <cstdint>

#include "TISP_panning.hpp"

/*! @brief Largest layout the natural-C reference supports. */
#define TISP_PANNING_CN_MAX_CHANNELS (64U)

/*
 * Natural-C reference of AUDIOLIB_panning (2D VBAP with first-order exponential gain smoothing).
 * Mirrors the kernel: the LFE is excluded, co-located channels share one direction and its full gain, the
 * pair bracketing the source is chosen with az[i] <= src < az[i + 1] (wrapping), and a non-positive pair gain
 * falls back to unity gain on the nearest direction. Running gains start at zero and persist across exec calls.
 */
typedef struct {
   uint32_t numChannels;
   uint32_t nodeCount;                                  /* distinct directions                    */
   float    nodeAzimuth[TISP_PANNING_CN_MAX_CHANNELS];  /* ascending                              */
   uint32_t nodeFirst[TISP_PANNING_CN_MAX_CHANNELS];    /* first entry of the node in sortedIndex */
   uint32_t nodeSize[TISP_PANNING_CN_MAX_CHANNELS];   /* channels at the node                   */
   uint32_t sortedIndex[TISP_PANNING_CN_MAX_CHANNELS];  /* channel indices sorted by azimuth      */
   float    target[TISP_PANNING_CN_MAX_CHANNELS];
   float    current[TISP_PANNING_CN_MAX_CHANNELS];
   float    alpha;
} TISP_panning_cnState_t;

/* Returns 0 on success, -1 if the layout is unsupported (too many channels or fewer than two directions). */
int32_t TISP_panning_cn_init(TISP_panning_cnState_t *pState, const int32_t *channelConfig, uint32_t numChannels);

void TISP_panning_cn_set(TISP_panning_cnState_t *pState,
                         float                   sourceAzimuth,
                         float                   smoothingTime,
                         int32_t                 samplingRate);

/* Strides are in elements. Planar: input one row, output numChannels rows of numSamples.
 * Interleaved: input numSamples rows of one element, output numSamples rows of numChannels. */
void TISP_panning_cn_exec(TISP_panning_cnState_t *pState,
                          const float            *pIn,
                          float                  *pOut,
                          size_t                  numSamples,
                          size_t                  strideIn,
                          size_t                  strideOut,
                          uint32_t                isInterleave);
