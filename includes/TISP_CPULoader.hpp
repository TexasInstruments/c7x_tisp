// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <cstdint>

namespace TISP {

namespace misc {

/**
 *  @ingroup miscNode
 */

/**@{*/

/**
 *  \class CPULoader
 *  @brief CPU load generator node; busy-waits a configurable number of clock ticks per exec call.
 *
 *  @details A configurable CPU load generator for stress testing and worst-case timing analysis. Each @ref exec call
 *           busy-waits until at least @ref CPULoaderTunableParams::numCyclesPerBlock clock ticks have elapsed. The
 *           node has no input or output buffers and does not touch any data, so it can be placed anywhere in a
 *           signal chain to reserve processing time.
 *
 *           The unit of a tick is the C7x time stamp counter, the same counter the profiling of the test
 *           infrastructure reads. On the host emulation build there is no hardware counter, so the node performs
 *           one software tick per counter read and the time spent is not meaningful.
 *
 *           A warm exec call takes N ticks plus the exec call overhead and up to one polling iteration (about
 *           13 ticks).
 *
 * @image html CPULoader_node_kernel.svg "CPULoader node block diagram" width=1000px
 */

/**
 * <b>Runtime Control Philosophy:</b>
 * The CPULoader node supports dynamic parameter updates via a runtime API. The number of ticks can be changed
 * between exec calls without reconstructing the node.
 *
 */
enum class CPULoaderParamId : uint16_t {
   kNumCyclesPerBlock = 0, /**< kNumCyclesPerBlock: uint32_t number of ticks consumed per exec call */
   kAll               = 1  /**< kAll: all tunable params as one @ref CPULoaderTunableParams payload */
};

/**
 * @brief Maximum number of ticks per exec call accepted by the @ref CPULoader node.
 */
constexpr uint32_t kCPULoaderMaxCyclesPerBlock = 1000000U;

/**
 * @brief Tunable parameters of the @ref CPULoader node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref CPULoaderParamId::kAll payload of
 *          @ref CPULoader::setParams / @ref CPULoader::getParams.
 */
struct CPULoaderTunableParams {
   uint32_t numCyclesPerBlock = 0U; /*!< Clock ticks consumed per exec call, 0 to @ref kCPULoaderMaxCyclesPerBlock;
                                         `0` makes exec return at once. */
};

class CPULoader final : public VirtualOp {

   NodeInfo _nodeInfo;          /*!< Node name, parameters, buffer params, and ID */
   uint32_t _numCyclesPerBlock; /*!< Clock ticks consumed per exec call */

   /**
    * @brief Validates a tick count and stores it.
    *
    * @param [in]     numCyclesPerBlock : Clock ticks to consume per exec call
    * @param [in]     funcName          : Caller identification used in the error message
    * @param [in,out] errorCtx          : Error context for reporting errors
    *
    * @retval true  : Tick count accepted and loaded
    * @retval false : Tick count out of range; the node is unchanged
    */
   bool loadCycles(uint32_t numCyclesPerBlock, const char *funcName, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a CPULoader node.
    *
    * @param [in] pInputs               : Unused, the node has no input buffers; pass nullptr.
    * @param [in] pOutputs              : Unused, the node has no output buffers; pass nullptr.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in,out] errorCtx          : Error context for reporting constructor errors
    *
    * @throw None
    */
   CPULoader(const TISP_BufDescList       *pInputs,
             const TISP_BufDescList       *pOutputs,
             const CPULoaderTunableParams *pDefaultTunableParams,
             const char                   *nodeName,
             uint32_t                      nodeId,
             ErrorCtxt                    &errorCtx);

   /**
    * @brief Set source and destination addresses for the operation
    *
    * @details The node has no buffers, so this function does nothing.
    *
    * @param [in] addrs : Structure containing source and destination addresses
    * @param [in] mode  : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Execute the operation
    *
    * @details Busy-waits until the configured number of ticks has elapsed.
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
    * @retval const NodeBufParams& : A constant reference to the NodeBufParams representing node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Update runtime parameters with detailed error reporting
    *
    * @details A tick count above @ref kCPULoaderMaxCyclesPerBlock is rejected and leaves the node unchanged. The
    *          new tick count applies from the next exec call.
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
    * @param [in] paramId      : Parameter ID to query
    * @param [in,out] value    : Pointer to a buffer where parameters will be stored
    * @param [in,out] size     : Input: Capacity of value buffer in bytes. Output: Actual bytes written or required.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Destructor
    *
    * This destructor is set to default.
    */
   ~CPULoader() = default;
};

/** @} */

} // namespace misc

} // namespace TISP
