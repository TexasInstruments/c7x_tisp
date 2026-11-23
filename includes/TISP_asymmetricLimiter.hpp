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
 * \class AsymmetricLimiter
 * @brief Provides node-level APIs for the AUDIOLIB_asymmetricLimiter kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details Limits every sample of the input to the range
 * [@ref AsymmetricLimiterTunableParams::lower, @ref AsymmetricLimiterTunableParams::upper] and writes the
 * output. Samples below the lower bound become the lower bound, samples above the upper bound become the upper
 * bound, other samples pass unchanged. The bounds need not be symmetric about zero and are updatable via
 * @ref setParams. They are evaluated at single precision, also for double data.
 *
 * @note Input and output must have the same dimensions and the same interleave setting; the constructor reports an
 *       error otherwise.
 *
 * @image html asymmetricLimiter_node_kernel.svg "AsymmetricLimiter node block diagram" width=800px
 *
 * <b>Example (lower = -1.0, upper = 0.5): </b>
 *
 * <b>Input</b>: No. of samples = N; No. of channels = M.
 *  | SampleChannel | Ch0  | Ch1  | ChM-1 |
 *  |--------------- |------|------|-------|
 *  |      s0        | -2.5 |  0.5 |  1.5  |
 *  |      s1        |  0.0 | -1.2 |  0.8  |
 *  |     sN-1       |  2.0 | -0.5 |  0.0  |
 *
 * <b>Output</b>: No. of samples = N; No. of channels = M.
 *  | SampleChannel | Ch0  | Ch1  | ChM-1 |
 *  |--------------- |------|------|-------|
 *  |      s0        | -1.0 |  0.5 |  0.5  |
 *  |      s1        |  0.0 | -1.0 |  0.5  |
 *  |     sN-1       |  0.5 | -0.5 |  0.0  |
 *
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The AsymmetricLimiter node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class AsymmetricLimiterParamId : uint16_t {
   kLower = 0, /**< kLower: float lower bound to set/get; must be finite (no NaN/Inf) */
   kUpper = 1, /**< kUpper: float upper bound to set/get; must be finite (no NaN/Inf) */
   kAll   = 2  /**< kAll: all tunable params as one @ref AsymmetricLimiterTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref AsymmetricLimiter node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref AsymmetricLimiterParamId::kAll payload of
 *          @ref AsymmetricLimiter::setParams / @ref AsymmetricLimiter::getParams.
 *
 * @details Both bounds must be finite (no NaN or Inf). Non-finite values are rejected with an invalid-parameter
 *          error by the constructor and by @ref AsymmetricLimiter::setParams.
 *
 * @tparam T : Node element type (float or double). The bounds are always single precision floats.
 */
template <typename T> struct AsymmetricLimiterTunableParams {
   float lower = -1.0F; /*!< Lower bound (finite); samples below it are limited to it. */
   float upper = 1.0F;  /*!< Upper bound (finite); samples above it are limited to it. */
};

template <typename T> class AsymmetricLimiter final : public VirtualOp {

   NodeInfo       _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_asymmetricLimiter kernel; holds the bounds */

 public:
   /**
    * @brief Creates an AUDIOLIB_asymmetricLimiter node.
    *
    * @details Validates the buffer descriptors, initializes the AUDIOLIB_asymmetricLimiter kernel and sets its
    *          bounds from @p pDefaultTunableParams.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one buffer. Its @c pBuf is the
    *                                    initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with the same layout as
    *                                    the input.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   AsymmetricLimiter(const TISP_BufDescList                  *pInputs,
                     const TISP_BufDescList                  *pOutputs,
                     const AsymmetricLimiterTunableParams<T> *pDefaultTunableParams,
                     const char                              *nodeName,
                     uint32_t                                 nodeId,
                     ErrorCtxt                               &errorCtx);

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

   ~AsymmetricLimiter() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
