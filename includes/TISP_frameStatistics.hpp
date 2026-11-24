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
 * \class FrameStatistics
 * @brief Provides node-level APIs for the AUDIOLIB_frameStatistics kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details Computes one statistic across the channels at every sample time: for every column t of the
 *          non-interleaved input (one channel per row) the node writes the statistic of the values of all channels
 *          at t to column t of its one-row output. The statistic is selected with
 *          @ref FrameStatisticsTunableParams::statisticsType and is updatable via @ref setParams. The node is
 *          stateless.
 *
 *          An optional second output of type int32_t (one row of the input width) receives, at every sample time,
 *          the channel the maximum or minimum came from (statistics 0 to 3; ties keep the lowest channel, and when
 *          every channel is NaN the index is 0). For statistics 4 to 10 it receives 0. The node writes the index
 *          output only when it was given two output buffers; with one output buffer it is not computed.
 *
 *  <b>Statistics (@ref FrameStatisticsTunableParams::statisticsType): </b>
 *
 *  | statisticsType | Output 0 at sample time t, over the C channels | Output 1 (optional) at sample time t |
 *  |----------------|------------------------------------------------|--------------------------------------|
 *  |   0            | maximum                                        | first channel holding the maximum    |
 *  |   1            | minimum                                        | first channel holding the minimum    |
 *  |   2            | maximum absolute value                         | first channel holding the maximum    |
 *  |   3            | minimum absolute value                         | first channel holding the minimum    |
 *  |   4            | mean                                           | 0                                    |
 *  |   5            | root mean square                               | 0                                    |
 *  |   6            | standard deviation (population)                | 0                                    |
 *  |   7            | variance (population)                          | 0                                    |
 *  |   8            | mean of the squares (average energy)           | 0                                    |
 *  |   9            | sum                                            | 0                                    |
 *  |   10           | sum of the squares                             | 0                                    |
 *
 * @image html frameStatistics_node_kernel.svg "FrameStatistics node block diagram" width=900px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The FrameStatistics node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class FrameStatisticsParamId : uint16_t {
   kStatisticsType = 0, /**< kStatisticsType: Statistic computed at every sample time (0 to 10) */
   kAll            = 1  /**< kAll: all tunable params as one @ref FrameStatisticsTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref FrameStatistics node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref FrameStatisticsParamId::kAll payload of
 *          @ref FrameStatistics::setParams / @ref FrameStatistics::getParams.
 *
 * @tparam T : Node element type (float or double).
 */
template <typename T> struct FrameStatisticsTunableParams {
   uint32_t statisticsType = 0U; /*!< Statistic computed at every sample time (0 to 10, see the table above) */
};

template <typename T> class FrameStatistics final : public VirtualOp {

   NodeInfo                        _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                  _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                  _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                  _outIndex;      /*!< Index output buffer descriptor (pBuf is nullptr when absent) */
   size_t                          _numOutputs;    /*!< Number of output buffers (1, or 2 with the index output) */
   FrameStatisticsTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_frameStatistics kernel */

 public:
   /**
    * @brief Creates an AUDIOLIB_frameStatistics node.
    *
    * @details Validates the buffer descriptors, initializes the AUDIOLIB_frameStatistics kernel and loads the
    *          initial statistic into it.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one non-interleaved buffer. Its @c pBuf is
    *                                    the initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; one or two non-interleaved buffers of one row
    *                                    of the input width. Buffer 0 (type T) receives the statistic of every
    *                                    sample time; the optional buffer 1 (type int32_t) receives the channel
    *                                    index of every sample time.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   FrameStatistics(const TISP_BufDescList                *pInputs,
                   const TISP_BufDescList                *pOutputs,
                   const FrameStatisticsTunableParams<T> *pDefaultTunableParams,
                   const char                            *nodeName,
                   uint32_t                               nodeId,
                   ErrorCtxt                             &errorCtx);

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
    * - index 0: statistic of every sample time (@ref _out) - managed by setAddr()
    * - index 1: channel index of every sample time (@ref _outIndex), when the node has two outputs - managed by
    *   setAddr()
    *
    * @param[in]  index : Index of the output buffer (0, or 0 to 1 with the index output)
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
    * @retval    size_t : The number of output buffers (1: statistic of every sample time; 2: also the channel index)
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
   ~FrameStatistics() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
