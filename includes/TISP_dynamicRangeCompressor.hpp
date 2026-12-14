// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <audiolib.h>

// <mathlib.h> pulls in the compiler's c6x_migration.h, which #undefs __PRAGMA and __INLINE_FUNC at
// its end. AUDIOLIB_types.h is include-guarded and will not restore them, so redefine them here
// (same tokens as AUDIOLIB/FFTLIB) when this header is included after <mathlib.h>.
#ifndef __PRAGMA
#define __PRAGMA(x) _Pragma(#x)
#endif
#ifndef __INLINE_FUNC
#define __INLINE_FUNC(x) __PRAGMA(FUNC_ALWAYS_INLINE)
#endif

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class DynamicRangeCompressor
 * @brief Provides node-level APIs for a dynamic range compressor built on the AUDIOLIB_subBlockStatistics and
 *        AUDIOLIB_delayNChannelGain kernels from AUDIOLIB.
 * @tparam T : Supports float only (a template like its sibling nodes, instantiated for float).
 *
 * @details Lowers the gain by a ratio while the level is above the threshold, once per frame; a lookahead delay lowers
 *          the gain before a loud onset reaches the output.
 *
 * @image html dynamicRangeCompressor_node_kernel.svg "Planar input and output" width=1000px
 * @image html dynamicRangeCompressor_node_kernel_interleave.svg "Interleaved input and output" width=1000px
 **/

/**
 * @brief Level detector of the @ref DynamicRangeCompressor node, chosen at construction
 *        (@ref DynamicRangeCompressorConfig::levelDetector).
 */
enum class DynamicRangeCompressorLevelDetector : uint32_t {
   kBlockEnergy = 0, /**< kBlockEnergy: average energy of the frame per channel */
   kPeak        = 1, /**< kPeak: peak magnitude p of the frame per channel, squared and halved (p^2 / 2): a sine of
                          amplitude A reads A^2 / 2 as in the energy detectors, so a peak p reads 3 dB below p^2 */
   kRms         = 2  /**< kRms: average energy of the frame through a one-pole across frames, time constant rmsTime */
};

/**
 * @brief Runtime parameter IDs of the @ref DynamicRangeCompressor node (@ref DynamicRangeCompressor::setParams /
 *        @ref DynamicRangeCompressor::getParams).
 */
enum class DynamicRangeCompressorParamId : uint16_t {
   kBypass      = 0, /**< kBypass: uint32_t bypass mode; `0` applies the compressor, `1` copies input to output
                          undelayed (the latency drops from lookaheadSamples to 0); switching it on clears the state,
                          so switching it off restarts from silence */
   kThresholdDb = 1, /**< kThresholdDb: Threshold of the level in dB, -100 .. 20 */
   kRatio       = 2, /**< kRatio: Compression ratio above the threshold, 1 .. 100 */
   kKneeDb      = 3, /**< kKneeDb: Width of the soft knee in dB, 0 .. 40 (`0` is the hard knee) */
   kAttackTime  = 4, /**< kAttackTime: Attack time constant of the gain in seconds, 1e-5 .. 10; the gain steps once
                          per frame, so any time up to B / fs reaches the target within one frame */
   kReleaseTime = 5, /**< kReleaseTime: Release time constant of the gain in seconds, 1e-5 .. 10; one step per frame,
                          as kAttackTime */
   kMakeupDb    = 6, /**< kMakeupDb: Make-up gain in dB, -40 .. 40 */
   kLinkMode    = 7, /**< kLinkMode: uint32_t `0` one gain from the loudest channel, `1` one gain per channel */
   kAll         = 8  /**< kAll: all tunable params as one @ref DynamicRangeCompressorTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref DynamicRangeCompressor node.
 *
 * @details Fixed for the life of the node: they size the delay line and choose the level detector.
 */
struct DynamicRangeCompressorConfig {
   int32_t  samplingRate     = 48000; /*!< Sampling rate of the input in Hz, 1 .. 192000 */
   uint32_t levelDetector    = 2U;    /*!< @ref DynamicRangeCompressorLevelDetector: `0`, `1` or `2` (kRms) */
   float    rmsTime          = 0.01f; /*!< Time constant of the kRms level in seconds, 1e-5 .. 10 (kRms only) */
   uint32_t lookaheadSamples = 240U;  /*!< Lookahead: delay of the audio in samples, B .. samplingRate (at least the
                                           block size B, so the gain is down before a loud onset reaches the output) */
};

/**
 * @brief Tunable parameters of the @ref DynamicRangeCompressor node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref DynamicRangeCompressorParamId::kAll payload of
 *          @ref DynamicRangeCompressor::setParams / @ref DynamicRangeCompressor::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct DynamicRangeCompressorTunableParams {
   float    thresholdDb = -20.0f; /*!< Threshold of the level in dB (power units: a sine of amplitude A reads
                                       10 log10(A^2 / 2) in every level detector) */
   float    ratio       = 4.0f;   /*!< Compression ratio above the threshold */
   float    kneeDb      = 0.0f;   /*!< Width of the soft knee in dB (`0`: hard knee) */
   float    attackTime  = 0.005f; /*!< Attack time constant of the gain in seconds (one step per frame: the
                                       fastest attack is one frame, B / fs) */
   float    releaseTime = 0.05f;  /*!< Release time constant of the gain in seconds */
   float    makeupDb    = 0.0f;   /*!< Make-up gain in dB */
   uint32_t linkMode    = 0U;     /*!< `0`: one gain from the loudest channel, `1`: one gain per channel */
   uint32_t bypassMode  = 0U;     /*!< `0`: apply the compressor, `1`: copy input to output undelayed; switching it
                                       on clears the state, so the compressor restarts fresh when it is switched off */
};

template <typename T> class DynamicRangeCompressor final : public VirtualOp {

   NodeInfo                               _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                         _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                         _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                         _state;    /*!< Delay line descriptor, one ring per channel */
   DynamicRangeCompressorConfig           _config;   /*!< Construction-time parameters */
   DynamicRangeCompressorTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   size_t   _numChannels;  /*!< Number of channels C (input height; input width when interleaved) */
   size_t   _blockSize;    /*!< Number of samples B per channel per frame (input width; height when interleaved) */
   float    _rmsCoeff;     /*!< kRms one-pole coefficient a, 1 - exp(-B / (fs * rmsTime)) (kRms only) */
   float    _attackCoeff;  /*!< Attack coefficient of the gain per frame, 1 - exp(-B / (fs * attackTime)) */
   float    _releaseCoeff; /*!< Release coefficient of the gain per frame, 1 - exp(-B / (fs * releaseTime)) */
   float    _slope;        /*!< Gain slope above the threshold, 1 / ratio - 1 */
   float    _halfKnee;     /*!< Half the knee width in dB */
   float    _kneeScale;    /*!< 1 / (2 * kneeDb), 0 for the hard knee */
   uint32_t _isLinked;     /*!< `1` while linked (linkMode 0), `0` per channel */

   TISP::HandlePtr<char> _handleStats;     /*!< Handle to low level AUDIOLIB_subBlockStatistics kernel */
   TISP::HandlePtr<char> _handleDelayGain; /*!< Handle to low level AUDIOLIB_delayNChannelGain kernel */
   TISP::HandlePtr<char> _handleDeinterleave;  /*!< Handle to low level DSPLIB_deinterleave kernel (interleaved only) */
   char                 *_pHandleStats;        /*!< _handleStats.get() */
   char                 *_pHandleDelayGain;    /*!< _handleDelayGain.get() */
   char                 *_pHandleDeinterleave; /*!< _handleDeinterleave.get() (interleaved only, else nullptr) */
   T    *_pRmsLevel;     /*!< kRms level per channel, carried across frames: state 1, row 2 (kRms only, else nullptr) */
   T    *_pGainDb;       /*!< Gain per channel in dB after attack / release, carried across frames: state 1, row 0 */
   T    *_pGainPrev;     /*!< Linear gain per channel at the end of the previous frame (ramp start): state 1, row 1 */
   T    *_pChannelLevel; /*!< AUDIOLIB_subBlockStatistics output, C values: scratch, offset 0 */
   T    *_pLevel;        /*!< Power per channel, clamped to [0, FLT_MAX], before the link: scratch, C values */
   T    *_pGain;         /*!< Linear gain per channel of this frame, from @ref updateGain: scratch, C values */
   T    *_pPlanarIn;     /*!< Planar copy of the interleaved input that the level detector reads: scratch, C rows of
                              alignElements(B) values (interleaved only, else nullptr) */
   T *_pDelayGainScratch; /*!< AUDIOLIB_delayNChannelGain scratch: alignElements(C) x B values after the planar
                               copy (interleaved only, else nullptr) */

   void (DynamicRangeCompressor::*_execImpl)() noexcept; /*!< What exec() runs: @ref execEnergy, @ref execRms or
                                                              @ref execPeak by level detector (their *Interleave
                                                              forms for interleaved buffers), @ref bypassCopy in
                                                              bypass */

   /**
    * @brief One frame of the compressor with kBlockEnergy: level, link, dB, gain law with attack/release, linear
    *        gain, lookahead delay and the ramped gain
    *
    * @retval None
    * @throw None
    */
   void execEnergy() noexcept;

   /**
    * @brief One frame of the compressor with kRms, as @ref execEnergy with the kRms level
    *
    * @retval None
    * @throw None
    */
   void execRms() noexcept;

   /**
    * @brief One frame of the compressor with kPeak, as @ref execEnergy with the kPeak level
    *
    * @retval None
    * @throw None
    */
   void execPeak() noexcept;

   /**
    * @brief One frame of the compressor with kBlockEnergy on interleaved buffers: as @ref execEnergy, with the level
    *        read from a planar copy of the input made by DSPLIB_deinterleave
    *
    * @retval None
    * @throw None
    */
   void execEnergyInterleave() noexcept;

   /**
    * @brief One frame of the compressor with kRms on interleaved buffers, as @ref execEnergyInterleave with the kRms
    *        level
    *
    * @retval None
    * @throw None
    */
   void execRmsInterleave() noexcept;

   /**
    * @brief One frame of the compressor with kPeak on interleaved buffers, as @ref execEnergyInterleave with the
    *        kPeak level
    *
    * @retval None
    * @throw None
    */
   void execPeakInterleave() noexcept;

   /**
    * @brief Levels of kBlockEnergy: the energy of each channel; writes @ref _pLevel
    *
    * @retval The loudest power while linked, else 0
    * @throw None
    */
   __INLINE_FUNC(updateEnergyLevels)
   inline float updateEnergyLevels() noexcept;

   /**
    * @brief Levels of kRms: one kRms step of every channel's level (state 1, row 2); writes the power of each channel
    *        to @ref _pLevel
    *
    * @retval The loudest power while linked, else 0
    * @throw None
    */
   __INLINE_FUNC(updateRmsLevels)
   inline float updateRmsLevels() noexcept;

   /**
    * @brief Levels of kPeak: half the squared peak of each channel; writes @ref _pLevel
    *
    * @retval The loudest power while linked, else 0
    * @throw None
    */
   __INLINE_FUNC(updatePeakLevels)
   inline float updatePeakLevels() noexcept;

   /**
    * @brief The link, the level in dB from @ref _pLevel, the gain law and one attack/release step of @ref _pGainDb
    *        towards it, then the linear gain of this frame into @ref _pGain
    *
    * @param [in] linkedPower : The loudest power while linked, else 0 (from the level detector)
    *
    * @retval None
    * @throw None
    */
   __INLINE_FUNC(updateGain)
   inline void updateGain(float linkedPower) noexcept;

   /**
    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    *
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

   /**
    * @brief Checks the tunable parameters against their ranges; NaN fails every check
    *
    * @param [in]     params   : Tunable parameters to check
    * @param [in]     funcName : Caller name for the error message
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true  : All parameters are in range
    * @retval false : A parameter is out of range
    * @throw None
    */
   bool checkTunableParams(const DynamicRangeCompressorTunableParams<T> &params,
                           const char                                   *funcName,
                           ErrorCtxt                                    &errorCtx) noexcept;

   /**
    * @brief Attack and release coefficients, slope, knee and link flag from the tunable parameters
    *
    * @retval None
    * @throw None
    */
   void setCoeffs() noexcept;

   /**
    * @brief Selects @ref bypassCopy in bypass, else @ref execEnergy, @ref execRms or @ref execPeak by level detector
    *
    * @retval None
    * @throw None
    */
   void selectExec() noexcept;

   /**
    * @brief Elements of @p numElements rounded up to @ref TISP_SE_SA_ALIGN_BYTES
    *
    * @param [in] numElements : Number of elements of T
    *
    * @retval size_t : The rounded number of elements
    * @throw None
    */
   static size_t alignElements(size_t numElements) noexcept;

 public:
   /**
    * @brief Creates a dynamic range compressor node.
    *
    * @details Validates the buffer descriptors and the parameters, initializes AUDIOLIB_subBlockStatistics and
    *          AUDIOLIB_delayNChannelGain, and clears the delay line, the levels and the gain.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one float buffer of C channels (at most
    *                                    64) x B samples, planar (C rows of B) or interleaved (B rows of C). Its
    *                                    @c pBuf is the initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one float buffer of the input's width,
    *                                    height and layout.
    * @param [in] pStates               : State buffer descriptors, written by the node; exactly two: [0] the delay
    *                                    line, at least C rows with a pitch of @ref calcDelayLinePitch
    *                                    (lookaheadSamples, B) bytes, its pBuf aligned to that pitch (one ring per
    *                                    channel), [1] the channel state, rows of @ref calcChannelStateWidth (C)
    *                                    elements: the gain in dB, the previous linear gain and, for kRms only, the
    *                                    kRms level (at least 3 rows for kRms, 2 otherwise).
    * @param [in] pScratch              : Scratch buffer; required. Its parts start at multiples of
    *                                    @ref TISP_SE_SA_ALIGN_BYTES from pScratch.
    * @param [in] scratchBytes          : Size of @c pScratch in bytes; at least @ref calcScratchSize (C, B,
    *                                    isInterleave).
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   DynamicRangeCompressor(const TISP_BufDescList                       *pInputs,
                          const TISP_BufDescList                       *pOutputs,
                          const TISP_BufDescList                       *pStates,
                          void                                         *pScratch,
                          size_t                                        scratchBytes,
                          const DynamicRangeCompressorConfig           *pConfig,
                          const DynamicRangeCompressorTunableParams<T> *pDefaultTunableParams,
                          const char                                   *nodeName,
                          uint32_t                                      nodeId,
                          ErrorCtxt                                    &errorCtx);

   /**
    * @brief Size of the scratch buffer: three rows of C values (channel levels, linked levels, linear gains); when
    *        interleaved, also the planar copy for the level detector (C rows of B) and the AUDIOLIB_delayNChannelGain
    *        scratch (C x B). Every row is rounded up to whole @ref TISP_SE_SA_ALIGN_BYTES
    *
    * @param [in] numChannels  : Number of channels C
    * @param [in] numSamples   : Number of samples B per channel per frame
    * @param [in] isInterleave : `1` for interleaved buffers, `0` for planar
    * @retval     size_t       : Scratch size in bytes
    */
   static size_t calcScratchSize(size_t numChannels, size_t numSamples, uint8_t isInterleave) noexcept;

   /**
    * @brief Width in elements of each channel state row (state 1): C rounded up to whole
    *        @ref TISP_SE_SA_ALIGN_BYTES, so the gain is computed on whole vectors
    *
    * @param [in] numChannels : Number of channels C
    * @retval     size_t      : Row width in elements
    */
   static size_t calcChannelStateWidth(size_t numChannels) noexcept;

   /**
    * @brief Pitch in bytes of each delay line row (state 0), which is also its alignment: the smallest power of two of
    *        at least 512 bytes that holds lookaheadSamples + B elements (a ring of the kernel's circular mode)
    *
    * @param [in] lookaheadSamples : Lookahead delay in samples (@ref DynamicRangeCompressorConfig::lookaheadSamples)
    * @param [in] blockSize        : Number of samples B per channel per frame (input width)
    * @retval     size_t           : Row pitch in bytes
    */
   static size_t calcDelayLinePitch(uint32_t lookaheadSamples, size_t blockSize) noexcept;

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0: input buffer (@ref _in) - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer (0)
    * @retval     void* : Pointer to the input buffer, or nullptr if the index is invalid
    */
   void *getInputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the address of an output buffer
    *
    * Buffer Address Mapping:
    * - index 0: output buffer (@ref _out) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0)
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of input buffers
    *
    * @retval    size_t : The number of input buffers (1: input buffer)
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (1: output buffer)
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Rebinds the input and output frame buffers
    *
    * Points the compressor at the next input frame (src[0]) and/or output frame (dst[0]); the state and scratch
    * buffers stay where they are.
    *
    * @param [in] addrs  : Structure containing source and destination addresses
    * @param [in] mode   : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Update runtime parameters with detailed error reporting
    *
    * Updates the specified runtime parameter by ID with the data provided in the value buffer.
    * The node strictly validates that the provided `size` argument matches or exceeds the
    * expected byte size for the given parameter before mapping the state into the active node memory.
    * Switching kBypass on clears the state, as @ref cleanInternalBuffers does.
    *
    * @param [in] paramId      : Parameter ID to update
    * @param [in] value        : Pointer to a buffer containing the new parameter value
    * @param [in] size         : The size in bytes of the payload
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true         : Parameters updated successfully
    * @retval false        : Failed to update parameters
    */
   bool setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Retrieve current runtime parameters with detailed error reporting
    *
    * This API fetches the current live state from the node for the specified parameter ID
    * and writes it into the provided buffer.
    *
    * If the user provides a buffer, it populates the requested data. If the buffer is too small
    * (or `value` is `nullptr`), it safely fails (returns `false`) but injects the exact required
    * byte capacity into `*size`, allowing the application to re-allocate precisely.
    *
    * @param [in] paramId      : Parameter ID to query
    * @param [out] value       : Pointer to a buffer where parameters will be stored
    * @param [in,out] size     : Input: Capacity of value buffer in bytes. Output: Actual bytes written or required.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Processes one frame
    *
    * Measures the frame level, steps the gain in dB towards the gain law with the attack and release times, and
    * writes the input delayed by lookaheadSamples times the gain ramped across the frame; in bypass copies the input
    * to the output undelayed.
    */
   void exec() noexcept override;

   /**
    * @brief Get the name of the node
    *
    * This function returns the name of the node.
    *
    * @retval const char* The name of the node
    */
   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }

   /**
    * @brief Get the ID of the node
    *
    * This function returns the ID of the node.
    *
    * @retval uint32_t The ID of the node
    */
   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }

   /**
    * @brief Get the parameters of the node
    *
    * This function returns a string containing the parameters of the node.
    *
    * @retval const char* The parameters of the node
    */
   const char *getNodeParams() const noexcept override { return _nodeInfo.getNodeParams(); }

   /**
    * @brief Get the input and output buffer parameters of the node
    *
    * This function returns reference to node's i/o buffer properties
    *
    * @retval const NodeBufParams& : A constant reference to the NodeBufParams representing node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Clears the delay line and the levels and sets the gain to the gain of silence, makeupDb, with the ramp
    *        start at the make-up gain, as after construction
    *
    * @retval None
    * @throw None
    */
   void cleanInternalBuffers() noexcept override;

   /**
    * @brief Destructor
    *
    * This destructor is set to default
    *
    */
   ~DynamicRangeCompressor() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
