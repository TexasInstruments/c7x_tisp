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
 * \class SampleMultiplexer
 * @brief Provides node-level APIs for the AUDIOLIB_sampleMultiplexer kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 * @details For every sample, copies all channels of the signal input that the control selects, clamped to 0 .. N - 1.
 *          The last input is the control: one int32_t per sample. The inputs before it are the N signals.
 *
 * @image html sampleMultiplexer_node_kernel.svg "SampleMultiplexer node block diagram" width=900px
 */

template <typename T> class SampleMultiplexer final : public VirtualOp {

   NodeInfo                        _nodeInfo;  /*!< Node name, parameters, buffer params, and ID */
   std::array<void *, kMaxSrcAddr> _inputs;    /*!< Signal buffer pointers; @ref setAddr rebinds them */
   void                           *_ctrl;      /*!< Control buffer pointer; @ref setAddr rebinds it */
   TISP_BufDesc2D                  _out;       /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   size_t                          _numInputs; /*!< Number of signal inputs N */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_sampleMultiplexer kernel */

 public:
   /**
    * @brief Creates an AUDIOLIB_sampleMultiplexer node.
    *
    * @details Validates the buffer descriptors and initializes the AUDIOLIB_sampleMultiplexer kernel. All buffers are
    *          non-interleaved: one row per channel, one column per sample.
    *
    * @param [in] pInputs  : Input buffer descriptors; 2 to @ref kMaxSrcAddr buffers. Buffers 0 to N - 1 are the
    *                       N signals (1 to 7), of type T, all with the same width, height and pitchBytes. Buffer N is
    *                       the control, int32_t, one row of width samples: control value k selects signal k, values
    *                       below 0 select signal 0 and values above N - 1 select signal N - 1.
    * @param [in] pOutputs : Output buffer descriptors; exactly one buffer of type T with the signals' width and
    *                       height. It must not be an input buffer.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   SampleMultiplexer(const TISP_BufDescList *pInputs,
                     const TISP_BufDescList *pOutputs,
                     const char             *nodeName,
                     uint32_t                nodeId,
                     ErrorCtxt              &errorCtx);

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0 to _numInputs-1: signal buffers (@ref _inputs) - managed by setAddr()
    * - index _numInputs: control buffer (@ref _ctrl) - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer (0 to _numInputs)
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
    * @retval    size_t : The number of input buffers (_numInputs signals plus the control)
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (1: output buffer)
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Rebinds the signal, control and output buffer pointers
    *
    * @details @c addrs.src[0] to @c addrs.src[_numInputs-1] are the signals, @c addrs.src[_numInputs] the control and
    *          @c addrs.dst[0] the output.
    *
    * @param [in] addrs  : Structure containing the new buffer addresses.
    * @param [in] mode   : Which addresses to set (input, output, or both).
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Picks, for every sample, the signal the control selects and writes it to the output
    */
   void exec() noexcept override;

   /**
    * @brief Get the name of the node
    *
    * This function returns the name of the node.
    *
    * @retval const char* The name of the node.
    */
   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }

   /**
    * @brief Get the ID of the node
    *
    * This function returns the ID of the node.
    *
    * @retval uint32_t The ID of the node.
    */
   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }

   /**
    * @brief Get the parameters of the node
    *
    * This function returns a string containing the parameters of the node.
    *
    * @retval const char* The parameters of the node.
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
    * This destructor is set to default.
    */
   ~SampleMultiplexer() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP

/* ======================================================================== */
/*  End of file:  TISP_sampleMultiplexer.hpp                                */
/* ======================================================================== */
