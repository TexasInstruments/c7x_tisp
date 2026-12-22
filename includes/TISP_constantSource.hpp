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
 * \class ConstantSource
 * @brief Fills the output with a constant value, built on the DSPLIB_blkCopyConst2D kernel from DSPLIB.
 * @tparam T : Supports float.
 *
 * @details Writes `value` to every output sample, or `value * control[0]` when `hasControl` is 1.
 *          `control[0]` is read on every @ref exec.
 */

/**
 * @struct ConstantSourceConfig
 * @brief Construction-time parameters of the @ref ConstantSource node.
 */
struct ConstantSourceConfig {
   float   value      = 0.0F; /*!< DC value written to the output */
   uint8_t hasControl = 0U;   /*!< 1: one control input scales the value, 0: no input */
};

template <typename T> class ConstantSource final : public VirtualOp {

   NodeInfo              _nodeInfo;   /*!< Node name, parameters, buffer params, and ID */
   T                    *_control;    /*!< Control input (element 0 is read), nullptr when hasControl is 0 */
   TISP_BufDesc2D        _out;        /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   uint8_t               _hasControl; /*!< 1: control input present, 0: no input */
   T                     _value;      /*!< Configured DC value */
   T                     _constant;   /*!< Value filled by exec(): _value, or _value * control[0] */
   TISP::HandlePtr<char> _handle;     /*!< Handle to the DSPLIB_blkCopyConst2D kernel */

 public:
   /**
    * @brief Creates a ConstantSource node.
    *
    * @details Validates the buffer descriptors and initializes the DSPLIB_blkCopyConst2D kernel.
    *
    * @param [in] pInputs  : Input buffer descriptors; one control buffer if `pConfig->hasControl` is 1,
    *                        otherwise none (`nullptr` or `{ nullptr, 0 }`).
    * @param [in] pOutputs : Output buffer descriptors; exactly one buffer. Its @c pBuf is the initial output
    *                        pointer, rebound later by @ref setAddr.
    * @param [in] pConfig  : Construction-time parameters (see @ref ConstantSourceConfig); required.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   ConstantSource(const TISP_BufDescList     *pInputs,
                  const TISP_BufDescList     *pOutputs,
                  const ConstantSourceConfig *pConfig,
                  const char                 *nodeName,
                  uint32_t                    nodeId,
                  ErrorCtxt                  &errorCtx);

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0: control buffer (only if the control pin is used) - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer (0)
    * @retval     void* : Pointer to the control buffer, or nullptr if the index is invalid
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
    * @retval    size_t : The number of input buffers (0 without control pin, 1 with control pin)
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
    * @param [in] addrs : Structure containing source (control) and destination addresses
    * @param [in] mode  : Mode of address setting (input, output, or both)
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
   ~ConstantSource() = default;
};

/**@}*/

} // namespace AUDIOLIB

} // namespace TISP
