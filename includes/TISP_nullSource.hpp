// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <array>

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class nullSource
 * @brief Provides node-level APIs for the AWE NullSource module.
 * @tparam T : Supports float, double and int32_t.
 *
 * @details A source with no input and a variable number of output pins that performs no computation.
 *          @ref exec leaves every output buffer untouched, so the content of a pin is whatever the
 *          application put there. This mirrors AWE's NullSource, whose output pins are left unwritten.
 *          AWE's ISCOMPLEX argument has no equivalent in TISP and is left out.
 */

template <typename T> class nullSource final : public VirtualOp {

   NodeInfo                        _nodeInfo;   /*!< Node name, parameters, buffer params, and ID */
   std::array<void *, kMaxDstAddr> _outputs;    /*!< Output buffer pointers; @ref setAddr rebinds them */
   size_t                          _numOutputs; /*!< Number of output pins */

 public:
   /**
    * @brief Creates a nullSource node.
    *
    * @details Validates the buffer descriptors. No low-level kernel is involved.
    *
    * @param [in] pInputs  : Input buffer descriptors; none: `nullptr` or an empty group `{ nullptr, 0 }`.
    * @param [in] pOutputs : Output buffer descriptors; 1 to @ref kMaxDstAddr buffers (one per output pin).
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   nullSource(const TISP_BufDescList *pInputs,
              const TISP_BufDescList *pOutputs,
              const char             *nodeName,
              uint32_t                nodeId,
              ErrorCtxt              &errorCtx);

   /**
    * @brief Get the address of an output buffer
    *
    * Buffer Address Mapping:
    * - index 0 to _numOutputs-1: output buffers (@ref _outputs) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0 to _numOutputs-1)
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (_numOutputs)
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Set destination addresses for the operation
    *
    * @param [in] addrs  : Structure containing destination addresses.
    * @param [in] mode   : Mode of address setting; only the output modes have an effect.
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Execute the operation
    *
    * This node performs no computation; the output buffers are left untouched.
    */
   void exec() noexcept override;

   /**
    * @brief Get the name of the node
    *
    * @retval const char* The name of the node.
    */
   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }

   /**
    * @brief Get the ID of the node
    *
    * @retval uint32_t The ID of the node.
    */
   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }

   /**
    * @brief Get the parameters of the node
    *
    * @retval const char* The parameters of the node.
    */
   const char *getNodeParams() const noexcept override { return _nodeInfo.getNodeParams(); }

   /**
    * @brief Get the input and output buffer parameters of the node
    *
    * @retval const NodeBufParams& : A constant reference to the NodeBufParams representing node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Destructor
    *
    * This destructor is set to default.
    */
   ~nullSource() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP

/* ======================================================================== */
/*  End of file:  TISP_nullSource.hpp                                       */
/* ======================================================================== */
