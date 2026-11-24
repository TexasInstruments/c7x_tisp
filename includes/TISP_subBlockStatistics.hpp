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
 * \class SubBlockStatistics
 * @brief Provides node-level APIs for the AUDIOLIB_subBlockStatistics kernel from AUDIOLIB.
 * @tparam T : Supports float and double.
 *
 * @details This kernel performs a specified statistical operation on the sub blocks of the input buffer pX across each
 * channel and writes the resulting values to the output buffer pY based on a given statisticsType parameter and
 * flagPerChanStats. <br><br>If flagPerChanStats = 0, then output size = number of sub blocks per channel. <br>If
 * flagPerChanStats = 1, then output size = heightIn * number of sub blocks per channel. <br>Number of sub blocks per
 * channel is calculated by dividing the widthIn by subBlockSize.
 *
 * <b>Stream mode</b> (build-time, @ref SubBlockStatisticsConfig::streamMode = 1): the node keeps one running statistic
 * of all channels over every block executed since construction, instead of one statistic
 * per sub-block. Each exec() merges the whole block (subBlockSize must equal the input width, flagPerChanStats must be
 * 0 unless there is one channel) and writes the running value, one value. Max, min and maxAbs hold the running
 * extreme; sum and sum of squares accumulate; mean, RMS and average energy divide the running sums by the samples
 * seen; variance and standard deviation merge each block into a running float64 mean and sum of squared deviations
 * (Chan et al.).
 *
 * <b>StatisticsType: </b>
 *
 *  | StatisticsType |         Operation        |
 *  |----------------|--------------------------|
 *  |       0        |          Maximum         |
 *  |       1        |          Minimum         |
 *  |       2        |  Maximum Absolute Value  |
 *  |       3        |           Mean           |
 *  |       4        |           RMS            |
 *  |       5        |    Standard Deviation    |
 *  |       6        |         Variance         |
 *  |       7        |      Average Energy      |
 *  |       8        |           Sum            |
 *  |       9        |      Sum of squares      |
 *
 * <b>Example: </b>
 *
 * <b>Input</b> (pX): No. of samples = 3; No. of channels = M; subBlockSize = 1; flagPerChanStats = 0.
 *  | Channel/Sample | s0  | s1  | s2  |
 *  |--------------- |-----|-----|-----|
 *  |      ch0       | 100 | 320 | 430 |
 *  |      ch1       | 630 | 220 | 120 |
 *  |      .         |  .  |  .  |  .  |
 *  |      .         |  .  |  .  |  .  |
 *  |      .         |  .  |  .  |  .  |
 *  |      chM-1     | 980 |1050 |1024 |
 *
 * <b>statisticsType</b>: 0 <br>
 * Number of sub blocks per channel = widthIn / subBlockSize = 3 / 1 = 3.<br>
 *
 * <b>Output</b> (pY): No. of samples = 3; No. of channels = 1.
 *  | Channel/Sample | s0  |  s1  |  s2  |
 *  |--------------- |-----|------|------|
 *  |      ch0       | 980 | 1050 | 1024 |
 *
 * @image html subBlockStatistics_node_kernel.svg "SubBlockStatistics node block diagram" width=900px
 */

/**
 * @brief Construction-time (non-tunable) parameters of the @ref SubBlockStatistics node.
 *
 * @details Required; selects the statistic, the channel mode and the build-time stream mode.
 */
struct SubBlockStatisticsConfig {
   uint32_t subBlockSize = 1U;     /*!< Samples per sub-block per channel; must divide the input width, and equal it
                                        when streamMode is 1 */
   uint32_t flagPerChanStats = 1U; /*!< 0 = one statistic over all channels, 1 = one statistic per channel */
   uint32_t statisticsType   = 0U; /*!< Statistic, 0 to 9 (see the table above) */
   uint32_t streamMode       = 0U; /*!< 0 = one statistic per sub-block of each block, no state; 1 = one running
                                        statistic of all channels over all blocks since construction
                                        (flagPerChanStats 0, or one channel) */
};

template <typename T> class SubBlockStatistics final : public VirtualOp {

   NodeInfo       _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_subBlockStatistics kernel */

 public:
   /**
    * @brief Creates an AUDIOLIB_subBlockStatistics node.
    *
    * @details Validates the buffer descriptors and the configuration, and initializes the
    *          AUDIOLIB_subBlockStatistics kernel. Input and output are planar; the output is
    *          (input width / subBlockSize) wide and has one row per channel (flagPerChanStats = 1) or one row.
    *
    * @param [in] pInputs  : Input buffer descriptors; exactly one planar buffer. Its @c pBuf is the
    *                        initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs : Output buffer descriptors; exactly one planar buffer.
    * @param [in] pConfig  : Construction-time parameters; required.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   SubBlockStatistics(const TISP_BufDescList         *pInputs,
                      const TISP_BufDescList         *pOutputs,
                      const SubBlockStatisticsConfig *pConfig,
                      const char                     *nodeName,
                      uint32_t                        nodeId,
                      ErrorCtxt                      &errorCtx);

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
    * @brief Destructor
    *
    * This destructor is set to default
    *
    */

   ~SubBlockStatistics() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
