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
 * \class Router
 * @brief Provides node-level APIs for the AUDIOLIB_router kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details Routes the input channels selected by a channel index array (@ref RouterTunableParams::pChannelIndices)
 *          to the output channels; @ref kRouterMuteChannel (-1) gives a zero-filled output channel.
 *
 * <b>Example (Interleaved data): </b>
 *
 * <b>Input</b>: No. of samples = N; No. of channels = M.
 *  | SampleChannel | Ch0 | Ch1 | ... | ChM-1 |
 *  |--------------- |-----|-----|-----|-------|
 *  |      s0        | 100 | 320 | ... |  430  |
 *  |      s1        | 120 | 220 | ... |  630  |
 *  |      .         |  .  |  .  | ... |   .   |
 *  |      .         |  .  |  .  | ... |   .   |
 *  |      .         |  .  |  .  | ... |   .   |
 *  |    sN-1        | 980 |1050 | ... |  1024 |
 *
 * <b>Channel indices</b> (@ref RouterTunableParams::pChannelIndices): `{1, -1, 0}` <br>
 *
 * <b>Output</b>: No. of samples = N; No. of channels = 3.
 *  | SampleChannel | Ch0 | Ch1 | Ch2 |
 *  |--------------- |-----|-----|-----|
 *  |      s0        | 320 |  0  | 100 |
 *  |      s1        | 220 |  0  | 120 |
 *  |      .         |  .  |  .  |  .  |
 *  |      .         |  .  |  .  |  .  |
 *  |      .         |  .  |  .  |  .  |
 *  |     sN-1       |1050 |  0  | 980 |
 *
 * @image html router_node_kernel.svg "Router node block diagram" width=900px
 */

/**
 * @brief Channel index that mutes an output channel (-1); any other index must be an existing input channel.
 */
constexpr uint32_t kRouterMuteChannel = 0xFFFFFFFFU;

/**
 * @brief Largest number of output channels accepted by the constructor.
 */
constexpr size_t kRouterMaxOutChannels = 16U;

/**
 * @brief Runtime parameter IDs of the @ref Router node.
 */
enum class RouterParamId : uint16_t {
   kChannelIndices = 0, /**< kChannelIndices: Channel routing indices to set/get for the node */
   kAll            = 1  /**< kAll: all tunable params as one @ref RouterTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref Router node.
 *
 * @details Initial values of the runtime parameters, and the @ref RouterParamId::kAll payload of
 *          @ref Router::setParams / @ref Router::getParams.
 *
 * @tparam T : Node element type (float or double).
 */
template <typename T> struct RouterTunableParams {
   uint32_t *pChannelIndices = nullptr; /*!< Caller-owned array, one input channel index per output channel:
                                             0 to input channels - 1, or @ref kRouterMuteChannel; required, must
                                             outlive the node. */
};

template <typename T> class Router final : public VirtualOp {

   NodeInfo       _nodeInfo;       /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;             /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;            /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   size_t         _numInChannels;  /*!< Number of input channels (input width if interleaved, else height) */
   size_t         _numOutChannels; /*!< Number of output channels (output width if interleaved, else height) */
   uint32_t      *_channelIndices; /*!< Caller-owned channel index array (numOutChannels), updated by setParams */
   void          *_scratch;        /*!< Caller-owned scratch buffer used by the kernel during exec */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_router kernel */

   /**
    * @brief Checks that every channel index is an input channel or @ref kRouterMuteChannel.
    *
    * @param [in]     pChannelIndices : Channel index array holding @ref _numOutChannels entries.
    * @param [in]     funcName        : Caller identification used in the error message.
    * @param [in,out] errorCtx        : Error context for reporting errors
    *
    * @retval true  : Every channel index is valid
    * @retval false : At least one channel index is out of range
    * @throw None
    */
   bool checkChannelIndices(const uint32_t *pChannelIndices, const char *funcName, ErrorCtxt &errorCtx) const noexcept;

   /**
    * @brief Programs the kernel routing from a channel index array and copies it into @ref _channelIndices.
    *
    * @details An array with an invalid index is refused; the kernel and @ref _channelIndices keep their values.
    *
    * @param [in]     pChannelIndices : Channel index array holding @ref _numOutChannels entries.
    * @param [in]     funcName        : Caller identification used in the error message.
    * @param [in,out] errorCtx        : Error context for reporting errors
    *
    * @retval None
    * @throw None
    */
   void applyChannelIndices(uint32_t *pChannelIndices, const char *funcName, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates an AUDIOLIB_router node.
    *
    * @details Validates the buffer descriptors and initializes the AUDIOLIB_router kernel. The output channel
    *          count is the output @c width when interleaved, otherwise its @c height.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one buffer. Its @c pBuf is the
    *                                    initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one buffer with the same layout and
    *                                    sample count as the input, and at most @ref kRouterMaxOutChannels channels.
    * @param [in] pScratch              : Scratch buffer used by the kernel during exec; required.
    * @param [in] scratchBytes          : Size of @c pScratch in bytes; when interleaved, at least output channels x
    *                                    samples x sizeof(T).
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required, with a non-null @c pChannelIndices
    *                                    whose entries are input channels or @ref kRouterMuteChannel.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   Router(const TISP_BufDescList       *pInputs,
          const TISP_BufDescList       *pOutputs,
          void                         *pScratch,
          size_t                        scratchBytes,
          const RouterTunableParams<T> *pDefaultTunableParams,
          const char                   *nodeName,
          uint32_t                      nodeId,
          ErrorCtxt                    &errorCtx);

   /**
    * @brief Execute the operation
    *
    * Routes one frame from the input buffer to the output buffer with the current channel indices.
    *
    */
   void exec() noexcept override;

   /**
    * @brief Set source and destination addresses for the operation
    *
    * Rebinds only the input and output buffer pointers; the channel indices and the scratch buffer stay.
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
    * This destructor is set to default.
    */
   ~Router() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
