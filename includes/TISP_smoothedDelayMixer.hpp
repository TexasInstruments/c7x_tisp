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
 * \class SmoothedDelayMixer
 * @brief Provides node-level APIs for the AUDIOLIB_smoothedDelayMixer kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 * @details Mixes N input channels into M output channels. Every input-to-output path has its own whole-number delay
 *          and its own linear gain; path p = m * N + i is input i feeding output m. Delay changes are cross-faded
 *          like @ref SmoothedDelayNChannel (one fade shared by all paths) and gain changes move one-pole towards
 *          the target.
 *          @code
 *          y_m[n]   = sum_i g_mi[n] * x_mi[n]
 *          steady : x_mi[n] = x_i[n - D_mi]
 *          fading : x_mi[n] = x_i[n - Dnew_mi] + w[n] * (x_i[n - Dold_mi] - x_i[n - Dnew_mi])
 *                   w[n] = w[n-1] * (1 - kd), w[-1] = 1, kd = 1 - exp(-1 / (fs * smoothingTimeDelay / 1000))
 *          gain   : g[n] = g[n-1] * (1 - kg) + G * kg,      kg = 1 - exp(-1 / (fs * smoothingTimeGain / 1000))
 *          @endcode
 *          By default every path starts at delay 0 and gain 1. A smoothing time of `0` applies the new delays or
 *          gains at the next frame. A delay change set while a fade runs starts its own fade after the running one
 *          ends. Every delay must lie in [0, maxDelay]; every gain must be finite.
 *
 *          Input and output share one layout (interleaved or non-interleaved) and one sample count; the input holds
 *          at most @ref kSmoothedDelayMixerMaxInChannels channels and the output at most
 *          @ref kSmoothedDelayMixerMaxOutChannels. The delay state has one row per INPUT channel whatever the
 *          layout; with L = state @c pitchBytes / sizeof(T):
 *          | Mode          | Row length L                                       | Extra rule                         |
 *          |---------------|----------------------------------------------------|------------------------------------|
 *          | `0` linear    | L >= maxDelay + numSamples                         | none                               |
 *          | `1` circular  | power of two, L >= max(128, maxDelay + numSamples) | state pBuf aligned to pitchBytes   |
 *
 *          The node owns the delay and gain values (N * M each): the arrays passed to @ref setParams are copied, so
 *          the caller may reuse them.
 *
 * <b>Example: </b>
 *
 * <b>Input</b>: No. of samples = N; 2 inputs, 1 output; D = {2, 0}, G = {1.0, 0.5}, smoothing times 0, cleared state.
 *  | Channel/Sample | s0  | s1  | s2  | s3  | ... |
 *  |----------------|-----|-----|-----|-----|-----|
 *  |      in0       | 1.0 | 2.0 | 3.0 | 4.0 | ... |
 *  |      in1       | 5.0 | 6.0 | 7.0 | 8.0 | ... |
 *
 * <b>Output</b>: No. of samples = N; 1 channel.
 *  | Channel/Sample | s0  | s1  | s2  | s3  | ... |
 *  |----------------|-----|-----|-----|-----|-----|
 *  |      out0      | 2.5 | 3.0 | 4.5 | 6.0 | ... |
 *
 * @image html smoothedDelayMixer_node_kernel.svg "SmoothedDelayMixer node block diagram" width=1000px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The SmoothedDelayMixer node supports dynamic parameter updates via a robust runtime API. Users can modify the
 * delays, the gains and both smoothing times without needing to reconstruct the node.
 */
enum class SmoothedDelayMixerParamId : uint16_t {
   kDelay              = 0, /**< kDelay: uint32_t delay in samples for each path (N * M values) */
   kGain               = 1, /**< kGain: float linear gain for each path (N * M values) */
   kSmoothingTimeDelay = 2, /**< kSmoothingTimeDelay: float delay cross-fade time constant in ms */
   kSmoothingTimeGain  = 3, /**< kSmoothingTimeGain: float gain smoothing time constant in ms */
   kAll                = 4  /**< kAll: all tunable params as one @ref SmoothedDelayMixerTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref SmoothedDelayMixer node.
 * @details Required; fixed for the node's lifetime.
 */
struct SmoothedDelayMixerConfig {
   uint32_t maxDelay = 128U;         /*!< Longest delay any path can take, in samples; at most
                                          AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_DELAY (48000). Sizes the delay state rows. */
   uint32_t mode         = 0U;       /*!< `0`: linear delay, `1`: circular delay. */
   int32_t  samplingRate = 48000;    /*!< Sampling rate in Hz, used to convert the smoothing times to coefficients. */
};

/**
 * @brief Tunable parameters of the @ref SmoothedDelayMixer node, with their default values.
 * @details Initial values of the runtime parameters, and the @ref SmoothedDelayMixerParamId::kAll payload of
 *          @ref SmoothedDelayMixer::setParams / @ref SmoothedDelayMixer::getParams. Both arrays hold N * M values,
 *          output-major: index m * N + i is input i feeding output m.
 * @tparam T : Node element type (float or double).
 */
template <typename T> struct SmoothedDelayMixerTunableParams {
   uint32_t *pDelay = nullptr;      /*!< Caller-owned array, one delay in samples per path, each <= maxDelay. Copied
                                         by the node. At construction nullptr means every delay is 0; for
                                         getParams(kAll) it must point to N * M writable values. */
   float *pGain = nullptr;          /*!< Caller-owned array, one finite linear gain per path. Copied by the node. At
                                         construction nullptr means every gain is 1; for getParams(kAll) it must
                                         point to N * M writable values. */
   float smoothingTimeDelay = 0.0f; /*!< Delay cross-fade time constant in ms; `0` applies new delays at once. */
   float smoothingTimeGain  = 0.0f; /*!< Gain smoothing time constant in ms; `0` applies new gains at once. */
};

/** @brief Most input channels of a @ref SmoothedDelayMixer (AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_NUM_IN_CHANNELS). */
constexpr size_t kSmoothedDelayMixerMaxInChannels = 16U;

/** @brief Most output channels of a @ref SmoothedDelayMixer (AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_NUM_OUT_CHANNELS). */
constexpr size_t kSmoothedDelayMixerMaxOutChannels = 16U;

/** @brief Length of the delay and gain arrays (AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_NUM_PATHS). */
constexpr size_t kSmoothedDelayMixerMaxPaths = kSmoothedDelayMixerMaxInChannels * kSmoothedDelayMixerMaxOutChannels;

template <typename T> class SmoothedDelayMixer final : public VirtualOp {

   NodeInfo                 _nodeInfo;           /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D           _in;                 /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D           _out;                /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D           _state;              /*!< Delay state descriptor, one row per input channel */
   void                    *_scratch;            /*!< Caller-owned scratch, at least getScratchSize bytes */
   SmoothedDelayMixerConfig _config;             /*!< Construction-time parameters */
   size_t                   _inChannels;         /*!< Input channel count N: input width if interleaved, else height */
   size_t                   _outChannels;        /*!< Output channel count M: width if interleaved, else height */
   size_t                   _numPaths;           /*!< N * M, the length of the delay and gain arrays */
   float                    _smoothingTimeDelay; /*!< Current delay cross-fade time constant in ms */
   float                    _smoothingTimeGain;  /*!< Current gain smoothing time constant in ms */
   std::array<uint32_t, kSmoothedDelayMixerMaxPaths> _delay; /*!< Target delay per path, as last accepted;
                                                                  getParams returns these */
   std::array<float, kSmoothedDelayMixerMaxPaths> _gain;     /*!< Target gain per path, as last accepted;
                                                                  getParams returns these */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_smoothedDelayMixer kernel */

   /**
    * @brief Checks @p pDelay (N * M delays in samples).
    *
    * @param [in] pDelay   : N * M uint32_t delays in samples
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an invalid delay
    * @retval true  : Every delay is at most maxDelay.
    * @retval false : A delay exceeds maxDelay.
    */
   bool validateDelays(const void *pDelay, const char *funcName, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Checks @p pGain (N * M linear gains).
    *
    * @param [in] pGain    : N * M float gains
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an invalid gain
    * @retval true  : Every gain is finite.
    * @retval false : A gain is infinite or NaN.
    */
   bool validateGains(const void *pGain, const char *funcName, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Hands checked tunable parameters to the kernel's set function, then keeps them.
    *
    * @param [in] params   : Tunable parameters to apply, already checked
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void applyTunableParams(const SmoothedDelayMixerTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates an AUDIOLIB_smoothedDelayMixer node.
    * @details Validates the configuration and buffer descriptors, initializes the AUDIOLIB_smoothedDelayMixer
    *          kernel, loads the default delays, gains and smoothing times, and clears the delay state.
    * @param [in] pInputs               : Input buffer descriptors; exactly one buffer with N channels, interleaved
    *                                     or non-interleaved. Its @c pBuf is rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with M channels, the input's
    *                                     layout and sample count, not overlapping the input.
    * @param [in] pStates               : State buffer descriptors; exactly one delay state with at least one row per
    *                                     input channel and the row pitch the mode needs (see the class description).
    * @param [in] pScratch              : Scratch buffer, 64-byte aligned; required.
    * @param [in] scratchBytes          : Size of @c pScratch in bytes; at least the kernel's
    *                                     AUDIOLIB_smoothedDelayMixer_getScratchSize.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required. A null @c pDelay starts every path at
    *                                     delay 0, a null @c pGain at gain 1.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    * @throw None
    */
   SmoothedDelayMixer(const TISP_BufDescList                   *pInputs,
                      const TISP_BufDescList                   *pOutputs,
                      const TISP_BufDescList                   *pStates,
                      void                                     *pScratch,
                      size_t                                    scratchBytes,
                      const SmoothedDelayMixerConfig           *pConfig,
                      const SmoothedDelayMixerTunableParams<T> *pDefaultTunableParams,
                      const char                               *nodeName,
                      uint32_t                                  nodeId,
                      ErrorCtxt                                &errorCtx);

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
    * A new delay starts a cross-fade from the running delays (or waits for a running fade to end); a new gain moves
    * one-pole from the running gain.
    *
    * @param [in] paramId  : Parameter ID, see @ref SmoothedDelayMixerParamId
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
    * @param [in]     paramId  : Parameter ID to query, see @ref SmoothedDelayMixerParamId
    * @param [out]    value    : Buffer receiving the value(s)
    * @param [in,out] size     : In: capacity of @p value in bytes. Out: bytes required
    * @param [in]     errorCtx : Error context for reporting errors
    * @retval true             : Parameters retrieved
    * @retval false            : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Execute the operation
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
   ~SmoothedDelayMixer() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
