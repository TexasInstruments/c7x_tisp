// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <array>

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class SmoothedDelayNChannel
 * @brief Provides node-level APIs for the AUDIOLIB_smoothedDelayNChannel kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 * @details Delays every channel by its own whole number of samples, like @ref DelayNChannel, but the delays are
 *          runtime parameters and a delay change never jumps: the node cross-fades from the old delay tap to the
 *          new one, with one fade shared by all channels.
 *          @code
 *          steady : y_ch[n] = x_ch[n - D_ch]
 *          fading : y_ch[n] = x_ch[n - Dnew_ch] + w[n] * (x_ch[n - Dold_ch] - x_ch[n - Dnew_ch])
 *                   w[n] = w[n-1] * (1 - k), w[-1] = 1, k = 1 - exp(-1 / (fs * smoothingTime / 1000))
 *          @endcode
 *          Every channel starts at delay 0. @ref SmoothedDelayNChannelTunableParams::smoothingTime is the one-pole
 *          time constant in ms; `0` switches to the new delays at the next frame. A change set while a fade runs
 *          starts its own fade after the running one ends. Every delay must lie in [0, max delay].
 *
 *          The delays and the max delay are given in @ref SmoothedDelayNChannelConfig::delayUnit, fixed at
 *          construction:
 *          | delayUnit      | Max delay field                                   | Each pDelay value |
 *          |----------------|---------------------------------------------------|-------------------|
 *          | `0` samples    | @ref SmoothedDelayNChannelConfig::maxDelaySamples | uint32_t          |
 *          | `1` ms         | @ref SmoothedDelayNChannelConfig::maxDelayMs      | float             |
 *          A ms value becomes floor(ms * samplingRate / 1000) samples; in the table below, maxDelay is the
 *          max delay in samples.
 *
 *          Input and output share one layout (interleaved or non-interleaved) and hold at most
 *          @ref kSmoothedDelayNChannelMaxChannels channels. The delay state has one row per channel
 *          whatever the layout; with L = state @c pitchBytes / sizeof(T):
 *          | Mode         | Row length L                                       | Extra rule              |
 *          |--------------|----------------------------------------------------|-------------------------|
 *          | `0` linear   | L >= maxDelay + numSamples                         | none                    |
 *          | `1` circular | power of two, L >= max(128, maxDelay + numSamples) | pBuf aligned to pitch   |
 *
 *          The node owns the delay values (one per channel): the array passed to @ref setParams is copied, so the
 *          caller may reuse it.
 *
 * <b>Example: </b>
 *
 * <b>Input</b>: No. of samples = N; No. of channels = 2; D_ch0 = 2, D_ch1 = 0, smoothingTime = 0, cleared state.
 *  | Channel/Sample | s0  | s1  | s2  | s3  | ... |
 *  |----------------|-----|-----|-----|-----|-----|
 *  |      ch0       | 1.0 | 2.0 | 3.0 | 4.0 | ... |
 *  |      ch1       | 5.0 | 6.0 | 7.0 | 8.0 | ... |
 *
 * <b>Output</b>: No. of samples = N; No. of channels = 2.
 *  | Channel/Sample | s0  | s1  | s2  | s3  | ... |
 *  |----------------|-----|-----|-----|-----|-----|
 *  |      ch0       | 0.0 | 0.0 | 1.0 | 2.0 | ... |
 *  |      ch1       | 5.0 | 6.0 | 7.0 | 8.0 | ... |
 *
 * @image html smoothedDelayNChannel_node_kernel.svg "SmoothedDelayNChannel node block diagram" width=1000px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The SmoothedDelayNChannel node supports dynamic parameter updates via a robust runtime API. Users can modify
 * the delays and the cross-fade time without needing to reconstruct the node.
 */
enum class SmoothedDelayNChannelParamId : uint16_t {
   kBypass        = 0, /**< kBypass: uint32_t bypass mode; `0` applies the delay, `1` copies input to output */
   kDelay         = 1, /**< kDelay: numChannels delays in delayUnit: uint32_t samples (`0`) or float ms (`1`) */
   kSmoothingTime = 2, /**< kSmoothingTime: float cross-fade time constant in ms */
   kAll           = 3  /**< kAll: all tunable params as one @ref SmoothedDelayNChannelTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref SmoothedDelayNChannel node.
 * @details Required; fixed for the node's lifetime.
 */
struct SmoothedDelayNChannelConfig {
   uint32_t maxDelaySamples = 128U; /*!< Longest delay any channel can take, in samples; used when delayUnit is
                                         `0`. At most AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY (48000). Sizes the
                                         delay state rows. */
   uint32_t mode         = 0U;      /*!< `0`: linear delay, `1`: circular delay. */
   int32_t  samplingRate = 48000;   /*!< Sampling rate in Hz; converts smoothingTime and ms delays to samples. */
   uint32_t delayUnit    = 0U;      /*!< Unit of the max delay and every delay: `0` samples, `1` ms. */
   float    maxDelayMs   = 0.0f;    /*!< Longest delay in ms; used when delayUnit is `1`. In samples it must not
                                         exceed AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY. */
};

/**
 * @brief Tunable parameters of the @ref SmoothedDelayNChannel node, with their default values.
 * @details Initial values of the runtime parameters, and the @ref SmoothedDelayNChannelParamId::kAll payload of
 *          @ref SmoothedDelayNChannel::setParams / @ref SmoothedDelayNChannel::getParams.
 * @tparam T : Node element type (float or double).
 */
template <typename T> struct SmoothedDelayNChannelTunableParams {
   uint32_t bypassMode = 0U;   /*!< `0`: apply the delay, `1`: copy input to output; the delay state is not
                                    updated while bypassed and is cleared when bypass ends. */
   void *pDelay = nullptr;     /*!< Caller-owned array, one delay per channel in delayUnit, each <= max delay:
                                    uint32_t samples when delayUnit is `0`, float ms when `1`. Copied by the node.
                                    At construction nullptr means every delay is 0; for getParams(kAll) it must
                                    point to numChannels writable values. */
   float smoothingTime = 0.0f; /*!< Cross-fade time constant in ms; `0` applies new delays at once. */
};

/** @brief Most channels a @ref SmoothedDelayNChannel node takes (AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_NUM_CHANNELS). */
constexpr size_t kSmoothedDelayNChannelMaxChannels = 64U;

template <typename T> class SmoothedDelayNChannel final : public VirtualOp {

   NodeInfo                    _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D              _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D              _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D              _state;         /*!< Delay state descriptor, one row per channel */
   void                       *_scratch;       /*!< Caller-owned scratch, at least the kernel's getScratchSize bytes */
   SmoothedDelayNChannelConfig _config;        /*!< Construction-time parameters, as the user gave them */
   size_t                      _numChannels;   /*!< Channel count: input width if interleaved, else its height */
   float                       _smoothingTime; /*!< Current cross-fade time constant in ms */
   uint32_t                    _bypassMode;    /*!< `0`: apply the delay, `1`: copy input to output */
   uint32_t                    _maxDelay;      /*!< Longest delay in samples, from maxDelaySamples or maxDelayMs */
   std::array<uint32_t, kSmoothedDelayNChannelMaxChannels> _delaySamples; /*!< Target delay per channel in samples */
   std::array<uint32_t, kSmoothedDelayNChannelMaxChannels> _delayUser;    /*!< Delays as the caller gave them (raw
                                                                                uint32_t or float bits); getParams
                                                                                returns these */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_smoothedDelayNChannel kernel */

   /**
    * @brief Checks @p pDelay (numChannels values in delayUnit) and converts it to samples.
    *
    * @param [in]  pDelay       : Delays as uint32_t samples (delayUnit `0`) or float ms (delayUnit `1`)
    * @param [out] pDelaySamples: numChannels delays in samples; written only for the channels that pass
    * @param [in]  funcName     : Function name for the error report
    * @param [in]  errorCtx     : Error context for reporting an invalid delay
    * @retval true  : Every delay is valid and at most maxDelay.
    * @retval false : A delay is invalid or exceeds maxDelay.
    */
   bool validateAndConvertDelays(const void *pDelay,
                                 uint32_t   *pDelaySamples,
                                 const char *funcName,
                                 ErrorCtxt  &errorCtx) noexcept;

   /**
    * @brief Hands checked tunable parameters to the kernel's set function, then keeps them.
    *
    * @param [in] params        : Tunable parameters to apply
    * @param [in] pDelaySamples : numChannels delays of @p params in samples, from @ref validateAndConvertDelays
    * @param [in] errorCtx      : Error context for reporting a kernel error
    */
   void applyTunableParams(const SmoothedDelayNChannelTunableParams<T> &params,
                           uint32_t                                    *pDelaySamples,
                           ErrorCtxt                                   &errorCtx) noexcept;

   /**
    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

 public:
   /**
    * @brief Creates an AUDIOLIB_smoothedDelayNChannel node.
    * @details Validates the configuration and buffer descriptors, initializes the AUDIOLIB_smoothedDelayNChannel
    *          kernel, loads the default delays and smoothing time, and clears the delay state.
    * @param [in] pInputs               : Input buffer descriptors; exactly one buffer, interleaved or
    *                                     non-interleaved. Its @c pBuf is rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with the input's layout,
    *                                     width and height, not overlapping the input.
    * @param [in] pStates               : State buffer descriptors; exactly one delay state with at least one row per
    *                                     channel and the row pitch the mode needs (see the class description).
    * @param [in] pScratch              : Scratch buffer, 64-byte aligned; required.
    * @param [in] scratchBytes          : Size of @c pScratch in bytes; at least the kernel's
    *                                     AUDIOLIB_smoothedDelayNChannel_getScratchSize, in elements of T: numSamples rounded
    * up to 4 vectors, plus (numChannels rounded up to a vector) x numSamples when interleaved.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required. A null @c pDelay starts every
    *                                     channel at delay 0.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    * @throw None
    */
   SmoothedDelayNChannel(const TISP_BufDescList                      *pInputs,
                         const TISP_BufDescList                      *pOutputs,
                         const TISP_BufDescList                      *pStates,
                         void                                        *pScratch,
                         size_t                                       scratchBytes,
                         const SmoothedDelayNChannelConfig           *pConfig,
                         const SmoothedDelayNChannelTunableParams<T> *pDefaultTunableParams,
                         const char                                  *nodeName,
                         uint32_t                                     nodeId,
                         ErrorCtxt                                   &errorCtx);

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
    * @retval    size_t : The number of input buffers (1: input buffer)
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    * @retval    size_t : The number of output buffers (1: output buffer)
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Set source and destination addresses for the operation
    * @param [in] addrs : Structure containing source and destination addresses
    * @param [in] mode  : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Update runtime parameters with detailed error reporting
    *
    * A new delay starts a cross-fade from the running delays (or waits for a running fade to end).
    *
    * @param [in] paramId  : Parameter ID, see @ref SmoothedDelayNChannelParamId
    * @param [in] value    : Pointer to the new value(s)
    * @param [in] size     : Size of @p value in bytes
    * @param [in] errorCtx : Error context for reporting errors
    * @retval true         : Parameters updated
    * @retval false        : Failed to update parameters
    */
   bool setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Retrieve current runtime parameters with detailed error reporting
    *
    * If the buffer is too small (or `value` is `nullptr`), it fails (returns `false`) but writes the required
    * byte count into `*size`.
    *
    * @param [in]     paramId  : Parameter ID to query, see @ref SmoothedDelayNChannelParamId
    * @param [out]    value    : Buffer receiving the value(s)
    * @param [in,out] size     : In: capacity of @p value in bytes. Out: bytes required
    * @param [in]     errorCtx : Error context for reporting errors
    * @retval true             : Parameters retrieved
    * @retval false            : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Execute the operation
    * @details In bypass mode the input is copied to the output and the delay state is left untouched; it is
    *          cleared when bypass is switched off.
    */
   void exec() noexcept override;

   /**
    * @brief Get the name of the node
    * @retval const char* The name of the node
    */
   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }

   /**
    * @brief Get the ID of the node
    * @retval uint32_t The ID of the node
    */
   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }

   /**
    * @brief Get the parameters of the node
    * @retval const char* The parameters of the node
    */
   const char *getNodeParams() const noexcept override { return _nodeInfo.getNodeParams(); }

   /**
    * @brief Get the input and output buffer parameters of the node
    * @retval const NodeBufParams& : A constant reference to the node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Clear the delay state to zero
    * @retval None
    * @throw None
    */
   void cleanInternalBuffers() noexcept override;

   /**
    * @brief Destructor
    */
   ~SmoothedDelayNChannel() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
