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
 * \class EffectBlend
 * @brief Provides node-level APIs for the AUDIOLIB_effectBlend kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details Mixes a dry and a wet multichannel buffer with two smoothly varying gains that are shared by all channels.
 *          @c mix = 0 routes only the dry input to the output and @c mix = 1 only the wet input. Parameters are
 *          updatable via @ref setParams without resetting the running gains, which move from their current values
 *          towards the new targets. Input and output are either non-interleaved (one channel per row) or interleaved
 *          (one sample frame per row), taken from the buffer descriptors.
 *
 * @par Method
 * For every channel \f$ c \f$ and sample \f$ n \f$, with \f$ f_s \f$ = samplingRate and \f$ T_s \f$ = smoothingTime
 * in seconds:
 *
 * 1. Target gains from \f$ m \f$ = mix and mixType:
 * \f[ \text{constant amplitude: } G_{1,t} = 1 - m, \; G_{2,t} = m \qquad
 *     \text{constant energy: } G_{1,t} = \sqrt{1 - m}, \; G_{2,t} = \sqrt{m} \f]
 *
 * 2. One-pole smoothing of each gain, once per sample (\f$ \alpha = 0 \f$ when smoothingTime is 0, so the targets
 *    apply at once):
 * \f[ \alpha = e^{-1 / (f_s T_s)}, \qquad G_k[n] = \alpha \, G_k[n-1] + (1 - \alpha) \, G_{k,t} \f]
 *
 * 3. Mix:
 * \f[ y_c[n] = G_1[n] \, \mathrm{dry}_c[n] + G_2[n] \, \mathrm{wet}_c[n] \f]
 *
 * The running gains start at \f$ G_1 = 1, G_2 = 0 \f$ (all dry) and are carried across calls of @ref exec; in bypass
 * they hold their values and resume from them when bypass is turned off.
 *
 * @image html effectBlend_node_kernel.svg "EffectBlend node block diagram" width=1000px
 **/

/**
 * @brief Parameter IDs of @ref EffectBlend::setParams and @ref EffectBlend::getParams.
 */
enum class EffectBlendParamId : uint16_t {
   kMix           = 0, /**< kMix: Mix level in [0, 1], `0`: all dry, `1`: all wet */
   kMixType       = 1, /**< kMixType: Gain law, `0`: constant amplitude, `1`: constant energy */
   kSmoothingTime = 2, /**< kSmoothingTime: One-pole smoothing time constant in ms, `0` applies the targets at once */
   kBypass        = 3, /**< kBypass: `0`: mix dry and wet, `1`: copy the dry input to the output, gains held */
   kAll           = 4  /**< kAll: all tunable params as one @ref EffectBlendTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref EffectBlend node.
 *
 * @details Required.
 */
struct EffectBlendConfig {
   int32_t samplingRate = 48000; /*!< Sampling rate of the input in Hz */
};

/**
 * @brief Tunable parameters of the @ref EffectBlend node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref EffectBlendParamId::kAll payload of
 *          @ref EffectBlend::setParams / @ref EffectBlend::getParams.
 *
 * @tparam T : Node element type (float or double).
 */
template <typename T> struct EffectBlendTunableParams {
   float    mix           = 0.0f;  /*!< Mix level in [0, 1], `0`: all dry, `1`: all wet */
   uint32_t mixType       = 0U;    /*!< Gain law, `0`: constant amplitude, `1`: constant energy */
   float    smoothingTime = 10.0f; /*!< One-pole smoothing time constant in ms, in [0, 1000] */
   uint32_t bypassMode    = 0U;    /*!< `0`: mix dry and wet, `1`: copy the dry input to the output (gains held) */
};

template <typename T> class EffectBlend final : public VirtualOp {

   NodeInfo                    _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D              _dry;           /*!< Dry input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D              _wet;           /*!< Wet input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D              _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   EffectBlendConfig           _config;        /*!< Construction-time parameters */
   EffectBlendTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_effectBlend kernel */

   /**
    * @brief Copies the dry input buffer described by @ref _dry to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    *
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

 public:
   /**
    * @brief Creates an AUDIOLIB_effectBlend node.
    *
    * @details Validates the buffer descriptors, initializes the AUDIOLIB_effectBlend kernel and loads the initial
    *          tunable parameters into it.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly two buffers, dry then wet, with the same
    *                                    dimensions and layout. Their @c pBuf is the initial input pointer, rebound
    *                                    later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with the dimensions and layout
    *                                    of the inputs.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   EffectBlend(const TISP_BufDescList            *pInputs,
               const TISP_BufDescList            *pOutputs,
               const EffectBlendConfig           *pConfig,
               const EffectBlendTunableParams<T> *pDefaultTunableParams,
               const char                        *nodeName,
               uint32_t                           nodeId,
               ErrorCtxt                         &errorCtx);

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0: dry input buffer (@ref _dry) - managed by setAddr()
    * - index 1: wet input buffer (@ref _wet) - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer (0 or 1)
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
    * @retval    size_t : The number of input buffers (2: dry and wet)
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
    * @c addrs.src[0] is the dry input and @c addrs.src[1] the wet input.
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
    * @brief Execute the operation
    *
    * This function performs the actual operation.
    *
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
    * @brief Destructor
    *
    * This destructor is set to default
    *
    */
   ~EffectBlend() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
