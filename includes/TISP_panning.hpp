// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class Panning
 * @brief Provides node-level APIs for the AUDIOLIB_panning kernel from AUDIOLIB.
 * @tparam T : Supports float.
 *
 * @details Positions a mono signal across a horizontal speaker layout with 2D Vector Base Amplitude Panning
 *          (VBAP), so that it is perceived to come from @ref PanningTunableParams::sourceAzimuth degrees
 *          (0 is front-center, negative is to the listener's left).
 *
 *          The speaker layout is given at construction by @ref PanningConfig::pChannelConfig, one
 *          @c AUDIOLIB_CHANNEL_TYPE per output channel; each type's nominal angle comes from AUDIOLIB's
 *          @c gChannelPositionMap. The LFE channel is excluded from panning and always receives a gain of
 *          zero. Channels that share an angle (e.g. @c FRONT_LEFT and @c FRONT_LEFT_WOOFER) are treated as one
 *          direction and each receives that direction's full gain. At least two distinct directions are
 *          required.
 *
 *          The two speakers bracketing the source receive power-normalised gains (g1^2 + g2^2 = 1); every
 *          other channel receives zero. Each channel's applied gain approaches its target with first-order
 *          exponential smoothing, time constant @ref PanningTunableParams::smoothingTime, continued across
 *          frames:
 *
 *          @code
 *          alpha = exp(-1 / (samplingRate * smoothingTime / 1000))
 *          G[n]  = alpha * G[n-1] + (1 - alpha) * G_target
 *          y_c[n] = x[n] * G_c[n]
 *          @endcode
 *
 *          A @c smoothingTime of 0 applies the target gains at once. The running gains start at zero when the
 *          node is created, so with smoothing enabled the first frames fade in from silence.
 *
 *          | Layout                    | Input (width x height) | Output (width x height)    |
 *          |---------------------------|------------------------|----------------------------|
 *          | Non-interleaved (planar)  | numSamples x 1         | numSamples x numChannels   |
 *          | Interleaved               | 1 x numSamples         | numChannels x numSamples   |
 *
 *          Input and output must be different, non-overlapping buffers.
 *
 * @image html panning_node_kernel.svg "Panning node block diagram" width=1000px
 *
 * <b>Runtime Control Philosophy:</b>
 * The source direction and smoothing time can be changed between @ref exec calls via @ref setParams without
 * reconstructing the node; the running gains continue from where the previous frame left off, so a change of
 * direction is traversed smoothly.
 **/

enum class PanningParamId : uint16_t {
   kSourceAzimuth = 0, /**< kSourceAzimuth: float source direction in degrees */
   kSmoothingTime = 1, /**< kSmoothingTime: float gain smoothing time constant in ms */
   kAll           = 2  /**< kAll: all tunable params as one @ref PanningTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref Panning node.
 *
 * @details Required. The speaker layout is copied into the kernel handle during construction.
 */
struct PanningConfig {
   int32_t *pChannelConfig = nullptr; /*!< Caller-owned array of numChannels @c AUDIOLIB_CHANNEL_TYPE values, one
                                           per output channel; required. Only read, and only during construction. */
   int32_t samplingRate = 48000;      /*!< Sampling rate in Hz, used to derive the smoothing coefficient;
                                           must be greater than zero. */
};

/**
 * @brief Tunable parameters of the @ref Panning node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref PanningParamId::kAll payload of
 *          @ref Panning::setParams / @ref Panning::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct PanningTunableParams {
   float sourceAzimuth = 0.0F; /*!< Source direction in degrees; any finite value, wrapped into [-180, 180]. */
   float smoothingTime = 0.0F; /*!< Gain smoothing time constant in ms; finite and >= 0, `0` bypasses smoothing. */
};

template <typename T> class Panning final : public VirtualOp {

   NodeInfo                _nodeInfo;     /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D          _in;           /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D          _out;          /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   size_t                  _numChannels;  /*!< Number of output channels */
   int32_t                 _samplingRate; /*!< Sampling rate in Hz, from @ref PanningConfig */
   PanningTunableParams<T> _params;       /*!< Current tunable params */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_panning kernel */
   TISP::HandlePtr<char> _gains;  /*!< Per-channel target gains, written by the kernel set; 64-byte aligned and
                                       padded to a whole number of vectors as AUDIOLIB_panning_exec requires */

   /**
    * @brief Range-checks a set of tunable parameters.
    *
    * @param [in]     params   : Tunable parameters to check.
    * @param [in]     funcName : Caller identification used in the error message.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true  : All parameters are valid.
    * @retval false : A parameter is out of range or not finite.
    * @throw None
    */
   static bool
   checkTunableParams(const PanningTunableParams<T> &params, const char *funcName, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Recomputes the target gains from @c params and, on success, makes them the current params.
    *
    * @param [in]     params   : Tunable parameters to apply.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval None
    * @throw None
    */
   void applyTunableParams(const PanningTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates an AUDIOLIB_panning node.
    *
    * @details Validates the configuration and buffer descriptors, initializes the AUDIOLIB_panning kernel with the
    *          speaker layout and computes the initial target gains from @p pDefaultTunableParams. The channel
    *          count is the output @c width when interleaved, otherwise its @c height.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one mono buffer (height 1 when planar,
    *                                    width 1 when interleaved). Its @c pBuf is the initial input pointer,
    *                                    rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with the same layout and
    *                                    sample count as the input and one channel per @c pChannelConfig entry.
    * @param [in] pConfig               : Construction-time parameters; required, with a non-null
    *                                    @c pChannelConfig.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   Panning(const TISP_BufDescList        *pInputs,
           const TISP_BufDescList        *pOutputs,
           const PanningConfig           *pConfig,
           const PanningTunableParams<T> *pDefaultTunableParams,
           const char                    *nodeName,
           uint32_t                       nodeId,
           ErrorCtxt                     &errorCtx);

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
    * @brief Set source and destination addresses for the operation
    *
    * This function sets the source and destination addresses for the operation.
    *
    * @param [in] addrs : Structure containing source and destination addresses
    * @param [in] mode  : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Execute the operation
    *
    * This function performs the actual operation.
    *
    */
   void exec() noexcept override;

   /**
    * @brief Update runtime parameters with detailed error reporting
    *
    * Updates the specified runtime parameter by ID with the data provided in the value buffer and recomputes the
    * target gains. The node validates that @p size is at least the byte size of the parameter. On failure the
    * previous parameters stay in effect.
    *
    * @param [in] paramId      : Parameter ID to update (@ref PanningParamId)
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
    * Writes the current value of the specified parameter into @p value. If @p value is @c nullptr or the buffer
    * is too small, it fails (returns `false`); on success @c *size is set to the bytes written.
    *
    * @param [in] paramId      : Parameter ID to query (@ref PanningParamId)
    * @param [out] value       : Pointer to a buffer where parameters will be stored
    * @param [in,out] size     : Input: Capacity of value buffer in bytes. Output: Actual bytes written.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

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
    * @brief Destructor
    *
    * This destructor is set to default.
    */
   ~Panning() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
