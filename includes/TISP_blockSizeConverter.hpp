// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"

namespace TISP {

namespace DSPLIB {

/**
 *  @ingroup dsplibNode
 */

/**@{*/

/**
 * @brief Construction-time (non-tunable) parameters of the @ref BlockSizeConverter node.
 *
 * @details Fixed for the node's lifetime; `nullptr` selects the defaults.
 */
struct BlockSizeConverterConfig {
   int32_t outBlockSize = -2; /*!< Output samples per channel (M), at least the input block size N; -k is k * N */
};

/**
 * \class BlockSizeConverter
 * @brief Provides node-level APIs for the BlockSizeConverter node.
 * @tparam T : Supports int16_t, int32_t, float, double, int8_t, uint8_t, uint16_t, uint32_t, int64_t, uint64_t.
 *
 * @details Converts a multichannel stream from an input block of N samples to a longer output block of M samples. Every
 *          exec() outputs, per channel, the last M samples of the stream: the M - N samples kept from the earlier
 *          frames, which start at 0, then the N new ones. With M equal to N the output is a copy of the input.
 *
 * @par State buffer
 *          The kept samples live in the caller's state buffer, which a successful constructor clears. Its size and
 *          alignment come from @c DSPLIB_blockSizeConverter_getStateBufferDesc, described as packed rows. With
 *          M > 2N it is a circular buffer, which must be aligned to its own power of 2 size. With M equal to N it is
 *          not used, but a descriptor of at least one element is still needed.
 *
 * @note The kept samples are per channel, so every exec() call must pass all the channels: a supernode block may split
 *       only the samples.
 *
 * @image html blockSizeConverter_node_kernel.svg "BlockSizeConverter node block diagram" width=800px
 *
 * @par Libraries: DSPLIB
 * @par Supported SoCs: AM62D, AM275
 */

template <typename T> class BlockSizeConverter final : public VirtualOp {

   NodeInfo                 _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D           _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D           _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D           _state;    /*!< Samples kept across frames */
   BlockSizeConverterConfig _config;   /*!< Construction-time parameters */

   TISP::HandlePtr<char> _handle; /*!< Handle to the low level kernel called in exec() */

 public:
   /**
    * @brief Creates a BlockSizeConverter node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node.
    *
    * @param [in] pInputs  : Input buffer descriptors; exactly 1 buffer of N samples per channel.
    * @param [in] pOutputs : Output buffer descriptors; exactly 1 buffer of M samples per channel, the input's layout.
    * @param [in] pStates  : State buffer descriptors; exactly 1 buffer, see @ref BlockSizeConverter.
    * @param [in] pConfig  : Construction-time parameters; required.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   BlockSizeConverter(const TISP_BufDescList         *pInputs,
                      const TISP_BufDescList         *pOutputs,
                      const TISP_BufDescList         *pStates,
                      const BlockSizeConverterConfig *pConfig,
                      const char                     *nodeName,
                      uint32_t                        nodeId,
                      ErrorCtxt                      &errorCtx);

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
    * @brief Execute the operation
    */
   void exec() noexcept override;

   /**
    * @brief Clear the state buffers, so processing restarts from a cold start
    */
   void cleanInternalBuffers() noexcept override;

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
   ~BlockSizeConverter() = default;
};

/** @} */

} // namespace DSPLIB

} // namespace TISP
