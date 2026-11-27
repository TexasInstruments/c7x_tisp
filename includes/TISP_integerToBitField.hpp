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
 * \class IntegerToBitField
 * @brief Provides node-level APIs for the DSPLIB_integerToBitField kernel from DSPLIB.
 * @tparam Tin  : Supports int8_t, uint8_t, int16_t, uint16_t, int32_t, uint32_t, int64_t and uint64_t.
 * @tparam Tout : int8_t for signed @c Tin, uint8_t for unsigned @c Tin (see the table below).
 *
 * @details Expands every integer of the input into its numBits least
 *          significant bits (a constructor argument). The bits of the integers of one row are written
 *          consecutively into the same row of the output, so an input of width W and height H produces
 *          W * numBits bits per row and H rows. Every output element is 0 or 1. Signed integers are converted using
 *          their two's complement representation; the application is expected to provide values representable in
 *          numBits bits, higher bits are ignored.
 *
 *          Only planar (non-interleaved) buffers are supported.
 *
 *          The output buffer descriptor must have the same height as the input and a width of at least
 *          (input width) * numBits; values that do not fit are rejected by
 *          the constructor. numBits and bitOrder are constructor arguments and cannot be changed afterwards.
 *
 * @image html integerToBitField_node_kernel.svg "IntegerToBitField node block diagram" width=900px
 *
 *  <b>Type Combinations: </b>
 *
 *  |         Input data type (Tin)         |   Output data type (Tout)  |
 *  |---------------------------------------|----------------------------|
 *  | uint8_t, uint16_t, uint32_t, uint64_t |          uint8_t           |
 *  | int8_t, int16_t, int32_t, int64_t     |          int8_t            |
 *
 *  <b>Bit order (bitOrder): </b>
 *
 *  | bitOrder | Bit order of every integer |
 *  |----------|----------------------------|
 *  |    0     | most significant bit first |
 *  |    1     | least significant bit first|
 *
 * <b>Example: </b>
 *
 * <b>Input</b>: width = 3; height = 1; Tin = int8_t, Tout = int8_t.
 *  | Row/Column | c0 | c1 | c2 |
 *  |------------|----|----|----|
 *  |     r0     | 5  | -1 | -8 |
 *
 * <b>numBits</b>: 4, <b>bitOrder</b>: 0 (MSB first) <br>
 *
 * <b>Output</b>: width = 12; height = 1.
 *  | Row/Column | c0 | c1 | c2 | c3 | c4 | c5 | c6 | c7 | c8 | c9 | c10 | c11 |
 *  |------------|----|----|----|----|----|----|----|----|----|----|-----|-----|
 *  |     r0     | 0  | 1  | 0  | 1  | 1  | 1  | 1  | 1  | 1  | 0  |  0  |  0  |
 *
 * <b>Configuration & Parameters:</b>
 *
 * | Parameter | Configuration Time | Description                                                             |
 * |-----------|--------------------|-------------------------------------------------------------------------|
 * | numBits   | Init               | Bits generated per integer, `1` to the bit width of Tin.                |
 * | bitOrder  | Init               | `0`: MSB first, `1`: LSB first.                                         |
 *
 **/

/**
 * @brief Construction-time (non-tunable) parameters of the @ref IntegerToBitField node.
 *
 * @details Fixed for the node's lifetime; `nullptr` selects the defaults.
 */
struct IntegerToBitFieldConfig {
   uint32_t numBits  = 1U; /*!< Number of Bits */
   uint32_t bitOrder = 0U; /*!< Order of bits (0 = MSB, 1 = LSB) */
};

template <typename Tin, typename Tout> class IntegerToBitField final : public VirtualOp {

   NodeInfo                _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D          _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D          _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   IntegerToBitFieldConfig _config;   /*!< Construction-time parameters */

   TISP::HandlePtr<char> _handle; /*!< Handle to the low level kernel called in exec() */

 public:
   /**
    * @brief Creates an IntegerToBitField node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node.
    *
    * @param [in] pInputs  : Input buffer descriptors; exactly 1 buffer: [0] planar.
    * @param [in] pOutputs : Output buffer descriptors; exactly 1 buffer: [0] planar.
    * @param [in] pConfig  : Construction-time parameters, or `nullptr` for the defaults.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   IntegerToBitField(const TISP_BufDescList        *pInputs,
                     const TISP_BufDescList        *pOutputs,
                     const IntegerToBitFieldConfig *pConfig,
                     const char                    *nodeName,
                     uint32_t                       nodeId,
                     ErrorCtxt                     &errorCtx);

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
   ~IntegerToBitField() = default;
};

/** @} */

} // namespace DSPLIB

} // namespace TISP
