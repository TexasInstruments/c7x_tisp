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
 * \class OverwriteControl
 * @brief Provides node-level APIs for the AUDIOLIB_overwriteControl kernel from AUDIOLIB.
 * @tparam T : Supports float and int32_t.
 *
 * @details Copies the input to the output channel by channel. Every channel has an overwrite flag and a
 *          constant: a channel whose flag is non-zero is replaced by its constant, any other channel is copied.
 *          The node is stateless and does no smoothing, so a change made with @ref setParams is heard from the
 *          next @ref exec. After construction with all flags `0` the node is a plain copy. The constants are
 *          always float; for int32 data the kernel rounds them to the nearest integer (ties to even) and
 *          saturates, and NaN or Inf become `0`. Input and output share one layout (interleaved or
 *          non-interleaved), type and size. This is the AudioWeaver OverwriteControl module.
 *
 * @image html overwriteControl_node_kernel.svg "OverwriteControl node block diagram" width=800px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The OverwriteControl node supports dynamic parameter updates via a robust runtime API. Users can modify
 * the overwrite flags and constants without needing to reconstruct the node.
 *
 */
enum class OverwriteControlParamId : uint16_t {
   kOverwrite = 0, /**< kOverwrite: int32_t flag per channel; non-zero overwrites the channel */
   kValue     = 1, /**< kValue: float constant per channel, written to the overwritten channels */
   kAll       = 2  /**< kAll: all tunable params as one @ref OverwriteControlTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref OverwriteControl node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref OverwriteControlParamId::kAll payload of
 *          @ref OverwriteControl::setParams / @ref OverwriteControl::getParams.
 *
 * @tparam T : Node element type (float or int32_t).
 */
template <typename T> struct OverwriteControlTunableParams {
   int32_t *pOverwrite = nullptr; /*!< Caller-owned array, one flag per channel; required, must outlive the node.
                                       Non-zero overwrites the channel, `0` copies it. */
   float *pValue = nullptr;       /*!< Caller-owned array, one constant per channel; required, must outlive the
                                       node; for int32 data rounded and saturated by the kernel. */
};

template <typename T> class OverwriteControl final : public VirtualOp {

   NodeInfo                          _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                    _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                    _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   OverwriteControlTunableParams<T>  _tunableParams; /*!< Current tunable params; the arrays are the caller's */
   size_t                            _numChannels;   /*!< Number of channels: width if interleaved, else height */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_overwriteControl kernel */

   /**
    * @brief Checks every tunable parameter of @p params against its range.
    *
    * @param [in] params   : Tunable parameters to check
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an out-of-range parameter
    * @retval true  : Every parameter is in range.
    * @retval false : A parameter is out of range.
    */
   bool checkTunableParams(const OverwriteControlTunableParams<T> &params,
                           const char                              *funcName,
                           ErrorCtxt                               &errorCtx) noexcept;

   /**
    * @brief Hands checked tunable parameters to the kernel's set function, then keeps them.
    *
    * @param [in] params   : Tunable parameters to apply
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void applyTunableParams(const OverwriteControlTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates an OverwriteControl node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node with the given
    *          overwrite flags and constants.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly 1 buffer: [0] any.
    * @param [in] pOutputs              : Output buffer descriptors; exactly 1 buffer: [0] same layout, type and
    *                                     size as the input.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   OverwriteControl(const TISP_BufDescList                  *pInputs,
                    const TISP_BufDescList                  *pOutputs,
                    const OverwriteControlTunableParams<T>  *pDefaultTunableParams,
                    const char                              *nodeName,
                    uint32_t                                 nodeId,
                    ErrorCtxt                               &errorCtx);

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
    * @param [in] paramId      : Parameter ID to update (@ref OverwriteControlParamId)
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
    * @param [in] paramId      : Parameter ID to query (@ref OverwriteControlParamId)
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
   ~OverwriteControl() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
