// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"

namespace TISP {

namespace misc {

/**
 *  @ingroup miscNode
 */

/**@{*/

/**
 * \class MemoryBandwidthTest
 * @brief Provides a memory bandwidth test node, a port of the Audio Weaver MemoryLoading module.
 *
 * @details Each exec call writes the block counter into every word of the memory array, blockWriteCount times,
 * then increments the counter. The node has no input or output buffers; the caller places the state buffers.
 *
 * @image html memoryBandwidthTest_node_kernel.svg "MemoryBandwidthTest node block diagram" width=900px
 */
enum class MemoryBandwidthTestParamId : uint16_t {
   kBlockWriteCount = 0, /**< kBlockWriteCount: uint32_t number of passes over the memory array per exec call */
   kAll             = 1  /**< kAll: all tunable params as one @ref MemoryBandwidthTestTunableParams payload */
};

/**
 * @brief Maximum number of passes over the memory array per exec call accepted by the @ref MemoryBandwidthTest node.
 */
constexpr uint32_t kMemoryBandwidthTestMaxBlockWriteCount = 1000U;

/**
 * @brief Construction-time (non-tunable) parameters of the @ref MemoryBandwidthTest node.
 *
 * @details Fixed for the lifetime of the node; required.
 */
struct MemoryBandwidthTestConfig {
   uint32_t memSize = 1000U; /*!< Number of 32-bit words in the memory array; at least 1, at most the width of state
                                  buffer 0. */
};

/**
 * @brief Tunable parameters of the @ref MemoryBandwidthTest node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref MemoryBandwidthTestParamId::kAll payload of
 *          @ref MemoryBandwidthTest::setParams / @ref MemoryBandwidthTest::getParams.
 */
struct MemoryBandwidthTestTunableParams {
   uint32_t blockWriteCount = 1U; /*!< Passes over the memory array per exec call; 1 to
                                       @ref kMemoryBandwidthTestMaxBlockWriteCount. */
};

class MemoryBandwidthTest final : public VirtualOp {

   NodeInfo                         _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                   _memArray;      /*!< State buffer 0: the memory array, memSize words in row 0 */
   TISP_BufDesc2D                   _blockCounter;  /*!< State buffer 1: the block counter, one word */
   MemoryBandwidthTestConfig        _config;        /*!< Construction-time parameters */
   MemoryBandwidthTestTunableParams _tunableParams; /*!< Current tunable parameters */

 public:
   /**
    * @brief Creates a MemoryBandwidthTest node.
    *
    * @details Validates the state buffer descriptors and clears both state buffers. The node allocates no memory.
    *
    * @param [in] pInputs               : Unused, the node has no input buffers; pass nullptr.
    * @param [in] pOutputs              : Unused, the node has no output buffers; pass nullptr.
    * @param [in] pStates               : State buffer descriptors; exactly two uint32_t buffers: the memory array
    *                                     (row 0 at least memSize words wide) and the block counter (one word).
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   MemoryBandwidthTest(const TISP_BufDescList                 *pInputs,
                       const TISP_BufDescList                 *pOutputs,
                       const TISP_BufDescList                 *pStates,
                       const MemoryBandwidthTestConfig        *pConfig,
                       const MemoryBandwidthTestTunableParams *pDefaultTunableParams,
                       const char                             *nodeName,
                       uint32_t                                nodeId,
                       ErrorCtxt                              &errorCtx);

   /**
    * @brief Set source and destination addresses for the operation
    *
    * The node has no input or output buffers, so there is nothing to rebind.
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
    * Writes the block counter into the memory array blockWriteCount times, then increments the counter.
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
    * @brief Clean and reset all internal state buffers to zero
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

   ~MemoryBandwidthTest() = default;
};

/** @} */

} // namespace misc

} // namespace TISP
