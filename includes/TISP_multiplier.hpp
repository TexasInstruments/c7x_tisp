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
 * @struct MultiplierConfig
 * @brief Construction-time parameters of the @ref Multiplier node.
 */
struct MultiplierConfig {
   bool oneChannelOutput = false; /*!< `true`: multiply all channels of all inputs into a single output channel,
                                       `false`: channel-wise product (or AGC multiply, see @ref Multiplier). */
};

/**
 * \class Multiplier
 * @brief Provides node-level APIs for the DSPLIB_multiplier kernel from DSPLIB.
 * @tparam T : Supports float and double.
 *
 * @details Multiplies up to @ref kMaxSrcAddr input buffers together, sample by sample. All inputs have the same
 *          number of samples per channel. The layout (interleaved or non-interleaved) is taken from the descriptors
 *          and must be the same for all inputs and the output.
 *
 *          - **Non-interleaved:** width = samples, height = channels.
 *          - **Interleaved:** width = channels, height = samples.
 *
 *          The kernel mode is derived from @ref MultiplierConfig::oneChannelOutput and the channel counts of
 *          the inputs:
 *          1. `oneChannelOutput = true` : all channels of all inputs are multiplied into a single output channel.
 *          2. `oneChannelOutput = false` : channel-wise product; every input has the same channel count.
 *          3. `oneChannelOutput = false`, two inputs, first input mono : AGC multiply. The mono first input (gain)
 *             multiplies every channel of the second input.
 *
 * @note Interleaved layout with `oneChannelOutput = true` reads whole tiles of VL rows, so every input buffer must
 *       hold its height rounded up to a multiple of VL rows (see DSPLIB_multiplier.h).
 */

template <typename T> class Multiplier final : public VirtualOp {

   NodeInfo                        _nodeInfo;  /*!< Node name, parameters, buffer params, and ID */
   std::array<void *, kMaxSrcAddr> _inputs;    /*!< Input buffer pointers; @ref setAddr rebinds them */
   TISP_BufDesc2D                  _out;       /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   size_t                          _numInputs; /*!< Number of input buffers */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level DSPLIB_multiplier kernel */

 public:
   /**
    * @brief Creates a DSPLIB_multiplier node.
    *
    * @details Validates the buffer descriptors and initializes the DSPLIB_multiplier kernel.
    *
    * @param [in] pInputs      : Input buffer descriptors; 1 to @ref kMaxSrcAddr buffers, same layout as the output.
    * @param [in] pOutputs     : Output buffer descriptors; exactly one buffer.
    * @param [in] pConfig : Construction-time parameters (see @ref MultiplierConfig); required.
    * @param [in] nodeName     : Name of the node
    * @param [in] nodeId       : ID of the node
    * @param [in] errorCtx     : Error context for reporting constructor errors
    *
    * @throw None
    */
   Multiplier(const TISP_BufDescList        *pInputs,
              const TISP_BufDescList        *pOutputs,
              const MultiplierConfig   *pConfig,
              const char                    *nodeName,
              uint32_t                       nodeId,
              ErrorCtxt                     &errorCtx);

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
   ~Multiplier() = default;
};

/**@}*/

} // namespace DSPLIB

} // namespace TISP
