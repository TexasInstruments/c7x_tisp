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
 * \class GainNChSmoothing
 * @brief Provides node-level APIs for the AUDIOLIB_gainNChSmoothing kernel from AUDIOLIB.
 * @tparam T : Supports float.
 *
 * @details Applies a separate gain to every channel and writes the output. When a gain changes, the node
 *          fades to it: a symmetric ramp (constant dB per sample) or a one-pole smoother, continued across
 *          frames. Gains come from a caller-owned array (@ref GainNChSmoothingTunableParams::pGains), updatable
 *          via @ref setParams, in the unit set by @ref GainNChSmoothingConfig::gainUnit (linear or dB); the node
 *          converts them to linear for the kernel. Input and output share one layout (interleaved or
 *          non-interleaved).
 *
 * @image html gainNChSmoothing_node_kernel.svg "GainNChSmoothing node block diagram" width=800px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The GainNChSmoothing node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class GainNChSmoothingParamId : uint16_t {
   kBypass   = 0, /**< kBypass: uint32_t bypass mode; `0` applies the gain, `1` copies input to output */
   kGains    = 1, /**< kGains: target gain to set/get for each channel, in @ref GainNChSmoothingConfig::gainUnit */
   kFadeTime = 2, /**< kFadeTime: float fade time in ms */
   kFadeType = 3, /**< kFadeType: uint32_t fade type; `0` symmetric, `1` smooth */
   kAll      = 4  /**< kAll: all tunable params as one @ref GainNChSmoothingTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref GainNChSmoothing node.
 *
 * @details Required.
 */
struct GainNChSmoothingConfig {
   float    samplingRate = 48000.0f; /*!< Sampling rate in Hz, used to convert fadeTime to samples. */
   uint32_t gainUnit     = 0U;       /*!< Unit of every gain in pGains: `0` linear, `1` dB; set at construction,
                                          cannot be changed later. */
};

/**
 * @brief Tunable parameters of the @ref GainNChSmoothing node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref GainNChSmoothingParamId::kAll payload of
 *          @ref GainNChSmoothing::setParams / @ref GainNChSmoothing::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct GainNChSmoothingTunableParams {
   uint32_t bypassMode = 0U;      /*!< `0`: apply the gain, `1`: copy input to output. */
   float   *pGains     = nullptr; /*!< Caller-owned array, one target gain per channel in the config's @c gainUnit;
                                       required, must outlive the node. Linear: the symmetric fade needs
                                       gains >= 0. dB: [-120, 60]. */
   float fadeTime = 10.0f;        /*!< Fade time in ms: the ramp duration (symmetric) or the time constant (smooth);
                                       `0` applies the target at once. */
   uint32_t fadeType = 0U;        /*!< `0`: symmetric ramp (constant dB per sample), `1`: one-pole smoother. */
};

template <typename T> class GainNChSmoothing final : public VirtualOp {

   NodeInfo                         _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                   _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                   _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   GainNChSmoothingConfig           _config;        /*!< Construction-time parameters */
   GainNChSmoothingTunableParams<T> _tunableParams; /*!< Current tunable params; pGains is the caller's array */
   size_t                           _numChannels;   /*!< Number of channels: width if interleaved, else height */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_gainNChSmoothing kernel */

   /**
    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    *
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

   /**
    * @brief Checks every tunable parameter of @p params against its range.
    *
    * @param [in] params   : Tunable parameters to check
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an out-of-range parameter
    * @retval true  : Every parameter is in range.
    * @retval false : A parameter is out of range.
    */
   bool checkTunableParams(const GainNChSmoothingTunableParams<T> &params,
                           const char                             *funcName,
                           ErrorCtxt                              &errorCtx) noexcept;

   /**
    * @brief Converts the gains of @p params to linear and passes them, with the fade, to the kernel's set function.
    *
    * @param [in] params   : Checked tunable parameters
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void setKernelParams(const GainNChSmoothingTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Hands checked tunable parameters to the kernel's set function, then keeps them.
    *
    * @param [in] params   : Tunable parameters to apply
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void applyTunableParams(const GainNChSmoothingTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a GainNChSmoothing node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node, with every channel
    *          fading to its gain in @c pGains over @c fadeTime.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly 1 buffer: [0] any.
    * @param [in] pOutputs              : Output buffer descriptors; exactly 1 buffer: [0] any.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   GainNChSmoothing(const TISP_BufDescList                 *pInputs,
                    const TISP_BufDescList                 *pOutputs,
                    const GainNChSmoothingConfig           *pConfig,
                    const GainNChSmoothingTunableParams<T> *pDefaultTunableParams,
                    const char                             *nodeName,
                    uint32_t                                nodeId,
                    ErrorCtxt                              &errorCtx);

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0: input buffer - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer
    * @retval     void* : Pointer to the input buffer, or nullptr if the index is invalid
    */
   void *getInputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the address of an output buffer
    *
    * Buffer Address Mapping:
    * - index 0: output buffer - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of input buffers
    *
    * @retval    size_t : The number of input buffers
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Set source and destination addresses for the operation
    *
    * @param [in] addrs  : Structure containing source and destination addresses
    * @param [in] mode   : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Update runtime parameters with detailed error reporting
    *
    * @param [in] paramId      : Parameter ID to update (@ref GainNChSmoothingParamId)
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
    * @param [in] paramId      : Parameter ID to query (@ref GainNChSmoothingParamId)
    * @param [out] value       : Pointer to a buffer where parameters will be stored
    * @param [in,out] size     : Input: capacity of value in bytes. Output: bytes written or required.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Execute the operation
    */
   void exec() noexcept override;

   /**
    * @brief Get the name of the node
    *
    * @retval const char* The name of the node
    */
   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }

   /**
    * @brief Get the ID of the node
    *
    * @retval uint32_t The ID of the node
    */
   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }

   /**
    * @brief Get the parameters of the node
    *
    * @retval const char* The parameters of the node
    */
   const char *getNodeParams() const noexcept override { return _nodeInfo.getNodeParams(); }

   /**
    * @brief Get the input and output buffer parameters of the node
    *
    * @retval const NodeBufParams& : The node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Destructor
    */
   ~GainNChSmoothing() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
