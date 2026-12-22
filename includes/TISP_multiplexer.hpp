// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class Multiplexer
 * @brief Provides node-level APIs for the TISP_multiplexer using the DSPLIB_blkCopy2D kernel.
 * @tparam T : Supports float and double.
 *
 * @details The Multiplexer kernel routes one of up to @ref kMaxSrcAddr input buffers to the output buffer. All
 * inputs and the output have the same layout (interleaved or planar), width and height. The input to route is
 * chosen by an index that can be changed at run time through setParams() with @ref MultiplexerParamId::kSrcIndex.
 * An out-of-range index is rejected and the previously selected input stays active.
 *
 * <b>Data Format Support:</b>
 *
 *  | isInterleave | Input / Output Data Layout    |
 *  |--------------|-------------------------------|
 *  |      0       |  Planar (Channels x Samples)  |
 *  |      1       |  Interleaved (Samples x Ch)   |
 *
 * <b>Example (Planar Mode, isInterleave=0):</b> 3 inputs, 2 channels, N samples each.
 *
 *  Input 0:
 *  | Channel/Sample |  s0   |   s1   | ... |   sN-1  |
 *  |----------------|-------|--------|-----|---------|
 *  |      ch0       |  120  |   100  | ... |   145   |
 *  |      ch1       |  340  |   723  | ... |   368   |
 *
 *  Input 1:
 *  | Channel/Sample |  s0   |   s1   | ... |   sN-1  |
 *  |----------------|-------|--------|-----|---------|
 *  |      ch0       |  720  |   190  | ... |   222   |
 *  |      ch1       |  436  |   536  | ... |   890   |
 *
 *  Input 2:
 *  | Channel/Sample |  s0   |   s1   | ... |   sN-1  |
 *  |----------------|-------|--------|-----|---------|
 *  |      ch0       |  246  |   172  | ... |   195   |
 *  |      ch1       |  193  |   840  | ... |   208   |
 *
 * <b>Selected index</b> (kSrcIndex): 1 <br>
 *
 * <b>Output</b> (pY):
 *  | Channel/Sample |  s0   |   s1   | ... |   sN-1  |
 *  |----------------|-------|--------|-----|---------|
 *  |      ch0       |  720  |   190  | ... |   222   |
 *  |      ch1       |  436  |   536  | ... |   890   |
 *
 */

/**
 * <b>Runtime Control Philosophy:</b>
 * The Multiplexer node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class MultiplexerParamId : uint16_t {
   kSrcIndex = 0, /**< kSrcIndex: uint32_t index of the input routed to the output */
   kAll      = 1  /**< kAll: all tunable params as one @ref MultiplexerTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref Multiplexer node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref MultiplexerParamId::kAll payload of
 *          @ref Multiplexer::setParams / @ref Multiplexer::getParams.
 */
template <typename T> struct MultiplexerTunableParams {
   uint32_t srcIndex = 0U; /*!< Index of the input routed to the output; an out-of-range value selects input 0 at
                                construction and is rejected by setParams. */
};

template <typename T> class Multiplexer final : public VirtualOp {

   NodeInfo                                _nodeInfo;   /*!< Node name, parameters, buffer params, and ID */
   size_t                                  _numInputs;  /*!< Number of input sources. */
   std::array<TISP_BufDesc2D, kMaxSrcAddr> _in;         /*!< Input buffer descriptors; setAddr rebinds pBuf */
   TISP_BufDesc2D                          _out;        /*!< Output buffer descriptor; setAddr rebinds pBuf */
   T                                      *_pY;         /*!< Output buffer. */
   size_t                                  _inputIdx;   /*!< Index of the input routed to the output. */
   TISP::HandlePtr<char>                   _handle;     /*!< Handle to the DSPLIB_blkCopy2D kernel. */

 public:
   /**
    * @brief Creates a Multiplexer node.
    *
    * @param [in] pInputs   : 1 to @ref kMaxSrcAddr input buffers, one per source, with the same layout, width, height
    *                         and input pitch as the output layout; interleaved: [samples x channels], else [channels x samples].
    * @param [in] pOutputs  : One output buffer in the same layout.
    * @param [in] pDefaultTunableParams: Initial tunable parameters; required. An out-of-range srcIndex selects input 0.
    * @param [in] nodeName  : Name of the node
    * @param [in] nodeId    : ID of the node
    * @param [in] errorCtx  : Error context for reporting constructor errors
    *
    * @throw None
    */
   Multiplexer(const TISP_BufDescList *pInputs,
               const TISP_BufDescList *pOutputs,
               const MultiplexerTunableParams<T> *pDefaultTunableParams,
               const char             *nodeName,
               uint32_t                nodeId,
               ErrorCtxt              &errorCtx);

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0 to _numInputs-1: _in[index].pBuf (input descriptors)
    *
    * @param[in]  index : Index of the input buffer (0 to _numInputs-1)
    * @retval     void* : Pointer to the input buffer, or nullptr if the index is invalid
    */
   void *getInputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the address of an output buffer
    *
    * Buffer Address Mapping:
    * - index 0: _pY (output data matrix) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0)
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of input buffers
    *
    * @retval    size_t : The number of input buffers (_numInputs)
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (1: _pY)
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

   ~Multiplexer() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
