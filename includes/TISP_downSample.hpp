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
 * \class DownSample
 * @brief Provides node-level APIs for the AUDIOLIB_downSample kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details Lowers the sample rate by an integer factor by decimation (MATLAB @c downsample(x, n, phase)):
 *          output sample @c k of every channel is input sample <tt>phase + k * downSampleRatio</tt>.
 *          No anti-aliasing filter is applied; use @ref Ssrc for filtered rate conversion.
 *          Every channel is downsampled independently with the same @c downSampleRatio and @c phase.
 *
 *          @code
 *          downSampleRatio = 3, phase = 0 : [1 2 3 4 5 6 7 8 9] -> [1 4 7]
 *          downSampleRatio = 3, phase = 1 : [1 2 3 4 5 6 7 8 9] -> [2 5 8]
 *          @endcode
 *
 *          Input and output share one layout. With
 *          <tt>outSamples = ceil((numSamples - phase) / downSampleRatio)</tt>:
 *
 *          | Layout                    | Input (width x height)       | Output (width x height)       |
 *          |---------------------------|------------------------------|-------------------------------|
 *          | Non-interleaved (planar)  | numSamples x numChannels     | outSamples x numChannels      |
 *          | Interleaved               | numChannels x numSamples     | numChannels x outSamples      |
 *
 *          Input and output must be different, non-overlapping buffers.
 *
 * @image html downSample_node_kernel.svg "DownSample node block diagram" width=800px
 *
 * @note    The optimized kernel can read past the end of the input buffer, so allocate the input as
 *          <tt>height * pitchBytes + @ref downSampleInputPadBytes</tt>. The extra bytes are read but never
 *          affect the output. The node cannot check this: a buffer descriptor does not record how much memory
 *          is allocated behind it.
 **/

/**
 * @brief Construction-time (non-tunable) parameters of the @ref DownSample node.
 *
 * @details Required. The kernel takes these only at init and has no set API.
 */
struct DownSampleConfig {
   uint32_t downSampleRatio = 1U; /*!< Decimation factor; must be >= 1. */
   uint32_t phase           = 0U; /*!< Input index of the first kept sample; must satisfy
                                       0 <= phase < downSampleRatio and phase < numSamples. */
};

/**
 * @brief Extra bytes the @ref DownSample input allocation needs after <tt>height * pitchBytes</tt>.
 *
 * @details The kernel reads whole vectors (at most 64 bytes) of kept samples, so its last read can reach less
 *          than <tt>64 * downSampleRatio</tt> bytes past the end of the input. This covers both layouts.
 *
 * @param [in] downSampleRatio : Decimation factor, as in @ref DownSampleConfig
 * @retval     size_t          : <tt>64 * downSampleRatio</tt>
 */
constexpr size_t downSampleInputPadBytes(uint32_t downSampleRatio) noexcept
{
   return static_cast<size_t>(64U) * static_cast<size_t>(downSampleRatio);
}

template <typename T> class DownSample final : public VirtualOp {

   NodeInfo       _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_downSample kernel */

 public:
   /**
    * @brief Creates an AUDIOLIB_downSample node.
    *
    * @details Validates the configuration and buffer descriptors and initializes the AUDIOLIB_downSample kernel
    *          with the decimation factor and phase from @p pConfig.
    *
    * @param [in] pInputs  : Input buffer descriptors; exactly one buffer. Its @c pBuf is the
    *                        initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs : Output buffer descriptors; exactly one buffer with the same layout and
    *                        channel count as the input and <tt>ceil((numSamples - phase) / downSampleRatio)</tt>
    *                        samples.
    * @param [in] pConfig  : Construction-time parameters; required.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   DownSample(const TISP_BufDescList *pInputs,
              const TISP_BufDescList *pOutputs,
              const DownSampleConfig *pConfig,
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
    * @param [in] addrs : Structure containing source and destination addresses
    * @param [in] mode  : Mode of address setting (input, output, or both)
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
    * @brief Destructor
    *
    * This destructor is set to default
    *
    */
   ~DownSample() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
