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
 * \class NoiseGate
 * @brief Provides node-level APIs for a noise gate built on the AUDIOLIB_subBlockStatistics,
 *        AUDIOLIB_envelopeDetector, AUDIOLIB_delayNChannel and AUDIOLIB_gainSmoothing kernels from AUDIOLIB.
 * @tparam T : Supports float only (a template like its sibling nodes, instantiated for float).
 *
 * @details Attenuates the input to floorGain while its level stays below the threshold; a lookahead delay opens the
 *          gate before an onset reaches the output.
 *
 * @image html noiseGate_node_kernel.svg "NoiseGate node block diagram" width=1000px
 **/

/**
 * @brief Level detector of the @ref NoiseGate node, chosen at construction (@ref NoiseGateConfig::levelDetector).
 */
enum class NoiseGateLevelDetector : uint32_t {
   kBlockEnergy = 0, /**< kBlockEnergy: average energy of the frame per channel */
   kPeak        = 1, /**< kPeak: peak magnitude of the frame per channel, squared and halved */
   kRms         = 2  /**< kRms: average energy of the frame through a one-pole across frames, time constant rmsTime */
};

/**
 * @brief Runtime parameter IDs of the @ref NoiseGate node (@ref NoiseGate::setParams / @ref NoiseGate::getParams).
 */
enum class NoiseGateParamId : uint16_t {
   kBypass      = 0, /**< kBypass: uint32_t bypass mode; `0` applies the gate, `1` copies input to output */
   kThresholdDb = 1, /**< kThresholdDb: Gate threshold of the level in dB, -100 .. 20 */
   kDeltaDb     = 2, /**< kDeltaDb: Hysteresis half-width in dB, 0 .. 20 */
   kHoldTime    = 3, /**< kHoldTime: Hold before the gate closes in seconds, 0 .. 10 */
   kAttackTime  = 4, /**< kAttackTime: Attack time constant of the level in seconds, 1e-5 .. 10 */
   kReleaseTime = 5, /**< kReleaseTime: Release time constant of the level in seconds, 1e-5 .. 10 */
   kOpenTime    = 6, /**< kOpenTime: Time constant of the gain fade when the gate opens, in seconds, 1e-5 .. 10 */
   kCloseTime   = 7, /**< kCloseTime: Time constant of the gain fade when the gate closes, in seconds, 1e-5 .. 10 */
   kFloorGain   = 8, /**< kFloorGain: Linear gain of the closed gate, 0 .. 1 (`0` mutes, `0.01` is -40 dB) */
   kAll         = 9  /**< kAll: all tunable params as one @ref NoiseGateTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref NoiseGate node.
 *
 * @details Fixed for the life of the node: they size the delay line and choose the level detector.
 */
struct NoiseGateConfig {
   int32_t  samplingRate     = 48000;  /*!< Sampling rate of the input in Hz, 1 .. 192000 */
   uint32_t levelDetector    = 0U;     /*!< @ref NoiseGateLevelDetector: `0` kBlockEnergy, `1` kPeak, `2` kRms */
   float    rmsTime          = 0.005f; /*!< Time constant of the kRms level in seconds, 1e-5 .. 10 (kRms only) */
   uint32_t lookaheadSamples = 144U;   /*!< Lookahead: delay of the audio in samples, 1 .. samplingRate */
};

/**
 * @brief Tunable parameters of the @ref NoiseGate node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref NoiseGateParamId::kAll payload of
 *          @ref NoiseGate::setParams / @ref NoiseGate::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct NoiseGateTunableParams {
   float    thresholdDb = -40.0f; /*!< Gate threshold of the level in dB */
   float    deltaDb     = 3.0f;   /*!< Hysteresis half-width in dB */
   float    holdTime    = 0.1f;   /*!< Hold before the gate closes, in seconds */
   float    attackTime  = 0.005f; /*!< Attack time constant of the level in seconds */
   float    releaseTime = 0.02f;  /*!< Release time constant of the level in seconds */
   float    openTime    = 0.001f; /*!< Time constant of the gain fade when the gate opens, in seconds */
   float    closeTime   = 0.02f;  /*!< Time constant of the gain fade when the gate closes, in seconds */
   float    floorGain   = 0.01f;  /*!< Linear gain of the closed gate (`0` mutes) */
   uint32_t bypassMode  = 0U;     /*!< `0`: apply the gate, `1`: copy input to output undelayed; switching it on
                                       clears the state, so the gate restarts closed when it is switched off */
};

template <typename T> class NoiseGate final : public VirtualOp {

   NodeInfo                  _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D            _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D            _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D            _state;         /*!< Delay line descriptor, one row per channel */
   NoiseGateConfig           _config;        /*!< Construction-time parameters */
   NoiseGateTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   size_t  _numChannels;    /*!< Number of channels (input height) */
   size_t  _blockSize;      /*!< Number of samples per channel per frame (input width) */
   float   _rmsCoeff;       /*!< kRms one-pole coefficient a, 1 - exp(-B / (fs * rmsTime)) (kRms only) */
   float   _lowerThreshold; /*!< Level below which the hold counts down */
   float   _upperThreshold; /*!< Level above which a closed gate opens */
   int32_t _holdBlocks;     /*!< Hold in frames, round(holdTime * fs / B) */
   float   _loudestLevel;   /*!< Linked level of this frame, the input of AUDIOLIB_envelopeDetector */
   float   _level;          /*!< Level E, the AUDIOLIB_envelopeDetector output of this frame */
   int32_t _isOpen;         /*!< Gate state, `1` while open, carried across frames */
   int32_t _holdCount;      /*!< Frames left before an open gate closes */
   AUDIOLIB_envelopeDetector_SetArgs _levelSetArgs; /*!< Attack and release of AUDIOLIB_envelopeDetector, times / B */
   AUDIOLIB_gainSmoothing_SetArgs    _gainSetArgs;  /*!< Fade of AUDIOLIB_gainSmoothing for the current gate state */

   TISP::HandlePtr<char> _handleStats; /*!< Handle to low level AUDIOLIB_subBlockStatistics kernel */
   TISP::HandlePtr<char> _handleLevel; /*!< Handle to low level AUDIOLIB_envelopeDetector kernel */
   TISP::HandlePtr<char> _handleDelay; /*!< Handle to low level AUDIOLIB_delayNChannel kernel */
   TISP::HandlePtr<char> _handleGain;  /*!< Handle to low level AUDIOLIB_gainSmoothing kernel */
   char *_pHandleStats;  /*!< _handleStats.get() */
   char *_pHandleLevel;  /*!< _handleLevel.get() */
   char *_pHandleDelay;  /*!< _handleDelay.get() */
   char *_pHandleGain;   /*!< _handleGain.get() */
   T    *_pRmsLevel;     /*!< kRms level per channel, carried across frames: state 1 (kRms only, else nullptr) */
   T    *_pDelayed;      /*!< Delayed frame, C x B: scratch, offset 0 */
   T    *_pChannelLevel; /*!< AUDIOLIB_subBlockStatistics output, C values: scratch, after the delayed frame */
   T    *_pDelayScratch; /*!< AUDIOLIB_delayNChannel scratch, C x B: scratch, after the channel levels */

   void (NoiseGate::*_execImpl)() noexcept; /*!< What exec() runs: @ref execGate, or @ref execBypass in bypass */
   void (NoiseGate::*_linkImpl)() noexcept; /*!< By level detector: @ref linkEnergyLevels, @ref linkPeakLevel or
                                                 @ref linkRmsLevels */
   AUDIOLIB_STATUS (NoiseGate::*_gainChangeImpl[2])(); /*!< By "decision changed": [0] @ref keepGain,
                                                            [1] @ref startGain */

   /**
    * @brief One frame of the gate: level, link, attack/release, decision, lookahead delay and the fading gain
    *
    * @retval None
    * @throw None
    */
   void execGate() noexcept;

   /**
    * @brief One frame in bypass: the input copied to the output undelayed (@ref bypassCopy)
    *
    * @retval None
    * @throw None
    */
   void execBypass() noexcept;

   /**
    * @brief The "decision unchanged" entry of @ref _gainChangeImpl: the running fade goes on
    *
    * @retval AUDIOLIB_SUCCESS
    * @throw None
    */
   AUDIOLIB_STATUS keepGain() noexcept;

   /**
    * @brief Starts the fade of the current decision from the current gain: towards 1 over openTime while open,
    *        towards floorGain over closeTime while closed
    *
    * @retval AUDIOLIB_STATUS : Status of AUDIOLIB_gainSmoothing_set
    * @throw None
    */
   AUDIOLIB_STATUS startGain() noexcept;

   /**
    * @brief The link of kBlockEnergy: the maximum of the channel energies; writes @ref _loudestLevel
    *
    * @retval None
    * @throw None
    */
   void linkEnergyLevels() noexcept;

   /**
    * @brief The link of kRms: one kRms step of every channel's level (state 1), then the maximum over the channels;
    *        writes @ref _loudestLevel
    *
    * @retval None
    * @throw None
    */
   void linkRmsLevels() noexcept;

   /**
    * @brief The link of kPeak: the peak of all channels, squared; writes @ref _loudestLevel
    *
    * @retval None
    * @throw None
    */
   void linkPeakLevel() noexcept;

   /**
    * @brief The open/close decision from @ref _level, with hysteresis and hold; updates @ref _isOpen and
    *        @ref _holdCount
    *
    * @retval 1 when the decision changed in this frame, 0 otherwise
    * @throw None
    */
   __INLINE_FUNC(updateGateState)
   inline int32_t updateGateState() noexcept;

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
   bool checkTunableParams(const NoiseGateTunableParams<T> &params, const char *funcName, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Thresholds, hold and the AUDIOLIB_envelopeDetector attack and release from the tunable parameters
    *
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval None
    * @throw None
    */
   void setCoeffs(ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Selects @ref execGate or @ref execBypass from the bypass mode
    *
    * @retval None
    * @throw None
    */
   void selectExec() noexcept;

   /**
    * @brief Clears the delay line and the levels, closes the gate and sets the gain to @c floorGain
    *
    * @param [in,out] errorCtx : Error context for reporting kernel errors
    *
    * @retval None
    * @throw None
    */
   void resetState(ErrorCtxt &errorCtx) noexcept;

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
    * @brief Creates a noise gate node.
    *
    * @details Validates the buffer descriptors and the parameters, initializes AUDIOLIB_subBlockStatistics,
    *          AUDIOLIB_envelopeDetector, AUDIOLIB_delayNChannel and AUDIOLIB_gainSmoothing, clears the delay line
    *          and the levels, and starts the gate closed at gain @c floorGain.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one planar float buffer of C channels
    *                                    (height, at most 64) x B samples (width). Its @c pBuf is the initial input
    *                                    pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one planar float buffer of C x B; it may
    *                                    be the input buffer.
    * @param [in] pStates               : State buffer descriptors, cleared by the node: [0] the delay line, at least
    *                                    C rows of lookaheadSamples + B elements (width), always required; [1] the kRms
    *                                    levels, at least one row of C elements, required for kRms only (kBlockEnergy
    *                                    and kPeak take one or two descriptors and never use [1]).
    * @param [in] pScratch              : Scratch buffer; required. Its parts start at multiples of
    *                                    @ref TISP_SE_SA_ALIGN_BYTES from pScratch.
    * @param [in] scratchBytes          : Size of @c pScratch in bytes; at least @ref calcScratchSize (C, B).
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   NoiseGate(const TISP_BufDescList          *pInputs,
             const TISP_BufDescList          *pOutputs,
             const TISP_BufDescList          *pStates,
             void                            *pScratch,
             size_t                           scratchBytes,
             const NoiseGateConfig           *pConfig,
             const NoiseGateTunableParams<T> *pDefaultTunableParams,
             const char                      *nodeName,
             uint32_t                         nodeId,
             ErrorCtxt                       &errorCtx);

   /**
    * @brief Size of the scratch buffer: the delayed frame, the channel levels and the AUDIOLIB_delayNChannel scratch,
    *        each starting on a @ref TISP_SE_SA_ALIGN_BYTES boundary
    *
    * @param [in] numChannels : Number of channels C (input height)
    * @param [in] blockSize   : Number of samples B per channel per frame (input width)
    * @retval     size_t      : Scratch size in bytes
    */
   static size_t calcScratchSize(size_t numChannels, size_t blockSize) noexcept;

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
    * Points the gate at the next input frame (src[0]) and/or output frame (dst[0]); the state and scratch buffers
    * stay where they are.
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
    * Measures the frame level, decides open or closed with hysteresis and hold, and writes the input delayed by
    * lookaheadSamples times the fading gain; in bypass copies the input to the output undelayed.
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
    * @brief Clears the delay line and the levels, closes the gate and sets the gain to @c floorGain, as after
    *        construction (@ref resetState)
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
   ~NoiseGate() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
