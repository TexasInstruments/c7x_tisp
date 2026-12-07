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
 * \class NumericExceptionHandler
 * @brief Node that replaces every sample that is not zero or normal by a constant and counts them.
 * @tparam T : Supports float and double.
 *
 * @details Every input sample that is not zero or normal (subnormal, NaN, +Inf or -Inf)
 * is written to the output as @ref NumericExceptionHandlerTunableParams::replaceValue; zero and normal samples pass
 * unchanged. One counter keeps the number of replaced samples seen since construction or the last
 * @ref NumericExceptionHandlerParamId::kResetCounts; it wraps around at 2^32. The node runs entirely in TISP: the
 * samples are classified with the C7x __classify intrinsic, no AUDIOLIB kernel is called.
 *
 * @note Input and output must have the same dimensions and the same interleave setting.
 *
 * @image html numericExceptionHandler_node_kernel.svg "NumericExceptionHandler node block diagram" width=900px
 */

/**
 * <b>Runtime Control Philosophy:</b>
 * The replacement value can be updated with @ref setParams; the counter is read with @ref getParams and cleared
 * with @ref NumericExceptionHandlerParamId::kResetCounts.
 */
enum class NumericExceptionHandlerParamId : uint16_t {
   kReplaceValue  = 0, /**< kReplaceValue: value of type T to set/get; must be finite */
   kReplacedCount = 1, /**< kReplacedCount: uint32_t number of replaced samples; get only */
   kResetCounts   = 2, /**< kResetCounts: set only; clears the counter, the value is ignored but must not be null */
   kAll           = 3  /**< kAll: all tunable params as one @ref NumericExceptionHandlerTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref NumericExceptionHandler node, with their default values.
 *
 * @details The replacement value must be finite (no NaN or Inf); a non-finite value is rejected with an
 *          invalid-parameter error by the constructor and by @ref NumericExceptionHandler::setParams.
 *
 * @tparam T : Node element type (float or double).
 */
template <typename T> struct NumericExceptionHandlerTunableParams {
   T replaceValue = static_cast<T>(0); /*!< Value written in place of subnormal, NaN, +Inf and -Inf samples (finite). */
};

template <typename T> class NumericExceptionHandler final : public VirtualOp {

   NodeInfo       _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */

   T        _replaceValue; /*!< Current replacement value */
   uint32_t _replacedCount; /*!< Replaced (not zero or normal) samples seen so far */

   TISP::HandlePtr<char> _handle; /*!< SE0 and SA0 templates of the 2D input and output streams */

 public:
   /**
    * @brief Creates a numericExceptionHandler node.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one buffer.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with the same layout as
    *                                    the input.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   NumericExceptionHandler(const TISP_BufDescList                      *pInputs,
                           const TISP_BufDescList                      *pOutputs,
                           const NumericExceptionHandlerTunableParams<T> *pDefaultTunableParams,
                           const char                                  *nodeName,
                           uint32_t                                     nodeId,
                           ErrorCtxt                                   &errorCtx);

   /** @brief Address of input buffer @p index (0), or nullptr if the index is invalid */
   void *getInputAddr(size_t index) const noexcept override;

   /** @brief Address of output buffer @p index (0), or nullptr if the index is invalid */
   void *getOutputAddr(size_t index) const noexcept override;

   /** @brief Number of input buffers (1) */
   size_t getNumInputs() const noexcept override;

   /** @brief Number of output buffers (1) */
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
    * @param [in] paramId      : @ref NumericExceptionHandlerParamId to update (kReplaceValue, kResetCounts, kAll)
    * @param [in] value        : Pointer to the new value
    * @param [in] size         : The size in bytes of the payload
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true         : Parameters updated successfully
    * @retval false        : Failed to update parameters
    */
   bool setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Retrieve current parameters or counters with detailed error reporting
    *
    * @param [in] paramId      : @ref NumericExceptionHandlerParamId to query (kReplaceValue, kReplacedCount,
    *                            kAll)
    * @param [out] value       : Pointer to a buffer where the value will be stored
    * @param [in,out] size     : Input: Capacity of value buffer in bytes. Output: Actual bytes written or required.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Replaces every non-zero, non-normal sample of the input by the replacement value and adds to the counter
    */
   void exec() noexcept override;

   /** @brief The name of the node */
   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }

   /** @brief The ID of the node */
   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }

   /** @brief The parameters of the node as a string */
   const char *getNodeParams() const noexcept override { return _nodeInfo.getNodeParams(); }

   /** @brief The node's i/o buffer properties */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   ~NumericExceptionHandler() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
