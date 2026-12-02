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
 * \class Delay
 * @brief Provides node-level APIs for the AUDIOLIB_delay kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details This kernel copies each channel from the input buffer pX
 * (interleaved or non-interleaved) to the output buffer pY based on a
 * given delay size. <br>For each channel, delay size elements of zeros are stored in the output and then
 * the corresponding input channel is stored in the output.
 *
 * <b>Example (Non-interleaved data): </b>
 *
 * <b>Input</b> (pX): No. of samples = N; No. of channels = M.
 *  | Channel/Sample | s0  | s1  | ... | sN-2  | sN-1  | sN  |
 *  |--------------- |-----|-----|-----|-------|-------|-----|
 *  |      ch0       | 100 | 320 | ... |  430  |  520  | 701 |
 *  |      ch1       | 120 | 220 | ... |  630  |  840  | 620 |
 *  |      .         |  .  |  .  | ... |   .   |   .   |  .  |
 *  |      .         |  .  |  .  | ... |   .   |   .   |  .  |
 *  |      .         |  .  |  .  | ... |   .   |   .   |  .  |
 *  |      chM       | 980 |1050 | ... | 1024  |  240  | 156 |
 *
 * <b>mode</b> (mode): 0 <br>
 * <b>delaySize</b> (delaySize): 2 <br>
 *
 * <b>Output</b> (pY): No. of samples = N; No. of channels = M.
 *  | Channel/Sample | s0  | s1  |  s2 |  s3 | ... | sN  |
 *  |--------------- |-----|-----|-----|-----|-----|-----|
 *  |      ch0       |  0  |  0  | 100 | 320 | ... | 430 |
 *  |      ch1       |  0  |  0  | 120 | 220 | ... | 630 |
 *  |      .         |  .  |  .  | ... |  .  | ... |  .  |
 *  |      .         |  .  |  .  | ... |  .  | ... |  .  |
 *  |      .         |  .  |  .  | ... |  .  | ... |  .  |
 *  |      chM       |  0  |  0  | 980 |1050 | ... |1024 |
 *
 * @image html delay_node_kernel.svg "Delay node block diagram" width=1000px
 *
 */

/**
 * @brief Construction-time parameters of the @ref Delay node.
 *
 * @details Required; fixed for the node's lifetime (the node has no runtime tunable parameters).
 */
struct DelayConfig {
   uint32_t mode      = 0U; /*!< `0`: linear delay, `1`: circular delay. */
   uint32_t delayMode = 0U; /*!< `0`: delaySamples, delay as given by mode and delaySize;
                                 `1`: delayFrames, blockDelay (the delay is delaySize *
                               numSamples, delaySize in frames). */
   size_t delaySize = 0U;   /*!< Delay applied to every channel, in samples (in frames if delayMode = 1). */
};

template <typename T> class Delay final : public VirtualOp {

   NodeInfo       _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _state;    /*!< Delay line descriptor, one row per channel */
   T             *_scratch;  /*!< Scratch matrix, same shape as the input */
   uint32_t       _mode;     /*!< `0`: linear delay, `1`: circular delay */
   uint32_t _delayMode; /*!< `0`: delaySamples (plain delay), `1`: delayFrames (blockDelay, delay size in frames) */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_delay kernel. */

 public:
   /**
    * @brief Creates an AUDIOLIB_delay node.
    *
    * @details Validates the buffer descriptors and parameters, initializes the AUDIOLIB_delay kernel, then clears
    *          the delay line.
    *
    * @param [in] pInputs              : Input buffer descriptors; exactly one buffer, interleaved or non-interleaved.
    *                                    Its @c pBuf is the initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs             : Output buffer descriptors; exactly one buffer with the input's layout, width
    *                                    and height.
    * @param [in] pStates              : State buffer descriptors; exactly one delay line with one row per channel.
    *                                    Its @c width must hold the delay (linear) or the delay plus one frame
    *                                    (circular, or delayMode = 1), in samples; the kernel takes the circular buffer
    *                                    length from @c pitchBytes. Its @c isInterleave is not used.
    * @param [in] pScratch             : Scratch buffer; required.
    * @param [in] scratchBytes         : Size of @c pScratch in bytes; at least channels x samples elements.
    * @param [in] pConfig              : Construction-time parameters; required.
    * @param [in] nodeName             : Name of the node
    * @param [in] nodeId               : ID of the node
    * @param [in] errorCtx             : Error context for reporting constructor errors
    *
    * @throw None
    */
   Delay(const TISP_BufDescList *pInputs,
         const TISP_BufDescList *pOutputs,
         const TISP_BufDescList *pStates,
         void                   *pScratch,
         size_t                  scratchBytes,
         const DelayConfig      *pConfig,
         const char             *nodeName,
         uint32_t                nodeId,
         ErrorCtxt              &errorCtx);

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
    * - index 0: output buffer (@ref _out) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0)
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
    * @retval    size_t : The number of output buffers (1: output buffer)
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
    * @brief Clean and reset all internal state and history buffers to zero
    *
    * @retval None
    * @throw None
    */
   void cleanInternalBuffers() noexcept override;

   /**
    * @brief Destructor
    *
    * This destructor is set to default
    *
    */

   ~Delay() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
