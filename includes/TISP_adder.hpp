// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <array>

namespace TISP {

namespace DSPLIB {

/**
 *  @ingroup dsplibNode
 */

/**@{*/

/**
 * \class Adder
 * @brief Provides node-level APIs for the DSPLIB_adder kernel from DSPLIB.
 * @tparam T : Supports int8_t, uint8_t, int16_t, uint16_t, int32_t, uint32_t, int64_t, uint64_t, float and double.
 *
 * @details Sums up to @ref kMaxSrcAddr input buffers. All inputs have the same number of samples per channel. The
 *          layout (interleaved or non-interleaved) is taken from the descriptors and must be the same for all inputs
 *          and the output.
 *
 *          - **Non-interleaved:** width = samples, height = channels.
 *          - **Interleaved:** width = channels, height = samples.
 *
 *          The kernel mode is selected by @ref AdderConfig:
 *          1. `oneChannelOutput = false`, `oneValueOutput = false` : element-wise sum; every input has the same
 *             channel count, which is also the channel count of the output.
 *          2. `oneChannelOutput = true` : a single output channel holding the sum over all channels of all inputs.
 *             The inputs may have different channel counts.
 *          3. `oneValueOutput = true` : a 1x1 output holding the sum of every element of every input. With
 *             `oneChannelOutput = false` the inputs still need the same channel count.
 *
 * @image html adder_node_kernel.svg "Adder node block diagram" width=900px
 *
 * @note Integer types wrap around on overflow. The output must not overlap any input.
 */

/**
 * @struct AdderConfig
 * @brief Construction-time parameters of the @ref Adder node.
 */
struct AdderConfig {
   bool oneChannelOutput = false; /*!< `true`: sum all channels of all inputs into a single output channel. */
   bool oneValueOutput   = false; /*!< `true`: 1x1 output holding the sum of every element of every input. */
};

template <typename T> class Adder final : public VirtualOp {

   NodeInfo                        _nodeInfo;  /*!< Node name, parameters, buffer params, and ID */
   std::array<void *, kMaxSrcAddr> _inputs;    /*!< Input buffer pointers; @ref setAddr rebinds them */
   TISP_BufDesc2D                  _out;       /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   size_t                          _numInputs; /*!< Number of input buffers */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level DSPLIB_adder kernel */

 public:
   /**
    * @brief Creates a DSPLIB_adder node.
    *
    * @details Validates the buffer descriptors and initializes the DSPLIB_adder kernel.
    *
    * @param [in] pInputs      : Input buffer descriptors; 1 to @ref kMaxSrcAddr buffers, same layout as the output.
    * @param [in] pOutputs     : Output buffer descriptors; exactly one buffer.
    * @param [in] pConfig      : Construction-time parameters (see @ref AdderConfig); required.
    * @param [in] nodeName     : Name of the node
    * @param [in] nodeId       : ID of the node
    * @param [in] errorCtx     : Error context for reporting constructor errors
    *
    * @throw None
    */
   Adder(const TISP_BufDescList *pInputs,
         const TISP_BufDescList *pOutputs,
         const AdderConfig      *pConfig,
         const char             *nodeName,
         uint32_t                nodeId,
         ErrorCtxt              &errorCtx);

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0 .. numInputs-1: input buffers - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer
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
    * @retval    size_t : The number of input buffers
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (1)
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Set source and destination addresses for the operation
    *
    * @param[in] addrs Structure containing source and destination addresses
    * @param[in] mode Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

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
    * @retval const NodeBufParams& : A constant reference to the node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Destructor
    */
   ~Adder() = default;
};

/**@}*/

} // namespace DSPLIB

} // namespace TISP
