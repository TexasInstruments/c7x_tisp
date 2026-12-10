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
 * \class SampleAndHold
 * @brief Provides node-level APIs for the SampleAndHold node.
 * @tparam T : Supports int16_t, int32_t, float, double, int8_t, uint8_t, uint16_t, uint32_t, int64_t, uint64_t.
 * @tparam T1 : Trigger element type: a signed or unsigned integer of T's width (int32_t or uint32_t for float,
 *              int64_t or uint64_t for double).
 *
 * @details Multichannel sample and hold: a nonzero trigger takes the input sample as the channel's new held value,
 *          and the output is the held value. Held values carry across frames and start at 0.
 *
 * @note Held values are per channel, so every exec() call must pass all the channels: a supernode block may split
 *       only the samples; a block with fewer channels silently shares the held values.
 *
 * @image html sampleAndHold_node_kernel.svg "SampleAndHold node block diagram" width=800px
 *
 * @par Libraries: DSPLIB
 * @par Supported SoCs: AM62D, AM275
 */

template <typename T, typename T1> class SampleAndHold final : public VirtualOp {

   NodeInfo                       _nodeInfo;     /*!< Node name, parameters, buffer params, and ID */
   std::array<TISP_BufDesc2D, 2U> _in;           /*!< Input buffer descriptors */
   std::array<void *, 2U>         _inputs;       /*!< Input buffer pointers; @ref setAddr rebinds them */
   TISP_BufDesc2D                 _out;          /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   void                          *_scratch;      /*!< Scratch for the planar per-sample trigger path */
   size_t                         _scratchBytes; /*!< Size of the scratch buffer in bytes */

   TISP::HandlePtr<char> _handle; /*!< Handle to the low level kernel called in exec() */

 public:
   /**
    * @brief Creates a SampleAndHold node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node.
    *
    * @param [in] pInputs      : Input buffer descriptors; exactly 2 buffers: [0] the signal of @c T, [1] the trigger
    *                            of @c T1 with 1 or all channels and 1 or all samples, in the signal's layout.
    * @param [in] pOutputs     : Output buffer descriptors; exactly 1 buffer of @c T, the signal's shape and layout.
    * @param [in] pScratch     : Scratch for the planar per-sample trigger path; required whenever @ref calcScratchSize
    *                            is above 0, even if the kernel selects a path that does not use it.
    * @param [in] scratchBytes : Size of @c pScratch in bytes; at least @ref calcScratchSize.
    * @param [in] nodeName     : Name of the node
    * @param [in] nodeId       : ID of the node
    * @param [in] errorCtx     : Error context for reporting constructor errors
    *
    * @throw None
    */
   SampleAndHold(const TISP_BufDescList *pInputs,
                 const TISP_BufDescList *pOutputs,
                 void                   *pScratch,
                 size_t                  scratchBytes,
                 const char             *nodeName,
                 uint32_t                nodeId,
                 ErrorCtxt              &errorCtx);

   /**
    * @brief Upper bound on the size of the scratch buffer the kernel needs.
    *
    * @details A non-interleaved trigger with more than one sample over more than one channel may run on the
    *          kernel's transposed path (the kernel also weighs strides, type and channel count), which writes the
    *          input, and a per-channel trigger, into the scratch with both dimensions rounded up to a whole vector
    *          (lanes = __C7X_VEC_SIZE_BYTES__ / sizeof(T)):
    *          (roundup(numSamples, lanes) + (numSamples if trigChannels > 1)) x roundup(numChannels, lanes)
    *          elements. Every other shape needs none (0).
    *
    * @param [in] isInterleave : Layout of the input, trigger and output
    * @param [in] numChannels  : Number of input channels
    * @param [in] numSamples   : Number of input samples per channel
    * @param [in] trigChannels : Number of trigger channels (1 or numChannels)
    * @param [in] trigSamples  : Number of trigger samples (1 or numSamples)
    * @retval     size_t       : Scratch size in bytes
    */
   static size_t calcScratchSize(uint8_t isInterleave,
                                 size_t  numChannels,
                                 size_t  numSamples,
                                 size_t  trigChannels,
                                 size_t  trigSamples) noexcept;

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0 to 1: input buffers - managed by setAddr()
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
   ~SampleAndHold() = default;
};

/** @} */

} // namespace DSPLIB

} // namespace TISP
