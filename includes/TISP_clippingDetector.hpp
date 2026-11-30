// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <audiolib.h>

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class ClippingDetector
 * @brief Provides node-level APIs for a per-channel clipping flag built on the DSPLIB_peakAbsoluteValue kernel from
 *        DSPLIB.
 * @tparam T : Supports float only (a template like its sibling nodes, instantiated for float).
 *
 * @details Writes one flag per channel and frame: 1 while the channel clips, else 0. The largest |x| of every
 *          channel in the frame comes from DSPLIB_peakAbsoluteValue (non-interleaved input) or from the node's own
 *          streaming loop (interleaved input); the node then follows that peak with one attack/release step per
 *          frame, compares the result with @c thresholdDb and keeps the flag on for @c holdTime after the last frame
 *          that raised it. The input, the peaks and the envelope are float; the envelope carries across frames and
 *          @ref setParams keeps it. The input holds at most 64 channels; the output is one int32 per channel, as one
 *          column (`width = 1`, `pitch = 4` bytes) or one row (`height = 1`).
 *
 * @image html clippingDetector_node_kernel.svg "ClippingDetector node block diagram" width=900px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The ClippingDetector node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class ClippingDetectorParamId : uint16_t {
   kThresholdDb = 0, /**< kThresholdDb: Clipping threshold in dB full scale, -100 .. 20 */
   kAttackTime  = 1, /**< kAttackTime: Attack time constant in seconds, 0 .. 1 (0: the envelope jumps to the peak) */
   kReleaseTime = 2, /**< kReleaseTime: Release time constant in seconds, 0 .. 10 */
   kHoldTime    = 3, /**< kHoldTime: Time the flag stays on after the last clipping frame in seconds, 0 .. 10 */
   kAll         = 4  /**< kAll: all tunable params as one @ref ClippingDetectorTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref ClippingDetector node.
 *
 * @details Required.
 */
struct ClippingDetectorConfig {
   int32_t samplingRate = 48000; /*!< Sampling rate of the input in Hz */
};

/**
 * @brief Tunable parameters of the @ref ClippingDetector node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref ClippingDetectorParamId::kAll payload of
 *          @ref ClippingDetector::setParams / @ref ClippingDetector::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct ClippingDetectorTunableParams {
   float thresholdDb = 0.0f;   /*!< Clipping threshold in dB full scale */
   float attackTime  = 0.005f; /*!< Attack time constant in seconds */
   float releaseTime = 0.1f;   /*!< Release time constant in seconds */
   float holdTime    = 0.0f;   /*!< Hold time in seconds (0: no hold) */
};

template <typename T> class ClippingDetector final : public VirtualOp {

   NodeInfo                         _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                   _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                   _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   ClippingDetectorConfig           _config;        /*!< Construction-time parameters */
   ClippingDetectorTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   size_t  _numChannels;     /*!< Number of channels: input height (non-interleaved) or width (interleaved) */
   size_t  _blockSize;       /*!< Number of samples per channel per frame */
   size_t  _offsetIn1;       /*!< Interleaved input: first element of the second half of the frame */
   float   _attackCoeff;     /*!< Attack coefficient per frame */
   float   _releaseCoeff;    /*!< Release coefficient per frame */
   float   _thresholdLinear; /*!< Threshold as a linear amplitude, 10^(thresholdDb / 20) */
   int32_t _holdFrames;      /*!< Hold time in whole frames, rounded up */

   TISP::HandlePtr<char>    _handlePeakAbs;    /*!< Handle to low level DSPLIB_peakAbsoluteValue kernel */
   TISP::HandlePtr<char>    _handleInterleave; /*!< handle for the internal interleaved peak stage */
   TISP::HandlePtr<char>    _handleUpdate;     /*!< handle for the internal envelope, threshold and hold stage */
   TISP::HandlePtr<T>       _peak;             /*!< Peak of every channel in this frame */
   TISP::HandlePtr<char>    _state;            /*!< Per group of 8 channels: 8 envelopes, then 8 hold counts */

   void (ClippingDetector::*_execImpl)() noexcept; /*!< Exec dispatch: _execNonInterleaved or _execInterleaved */

   // Private functions used in the clipping detector algorithm

   void _execNonInterleaved() noexcept;
   void _execInterleaved() noexcept;

   void TISP_clippingDetector_setCoeffs() noexcept;

   static c7x::uint_vec TISP_clippingDetector_absBits(c7x::float_vec inVec) noexcept;

   int32_t TISP_clippingDetector_interleave_init(void *handle, AUDIOLIB_bufParams2D_t *bufParamsIn);
   int32_t TISP_clippingDetector_update_init(void *handle);

   void TISP_clippingDetector_interleave_exec(void *handle, T *pIn, T *pOut);
   void TISP_clippingDetector_update_exec(void *handle, float *pPeak, int32_t *pOut);

 public:
   /**
    * @brief Creates a clipping detector node.
    *
    * @details Validates the buffer descriptors and the parameters, initializes the DSPLIB_peakAbsoluteValue kernel
    *          (non-interleaved input) or the node's interleaved peak stage, and computes the coefficients.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one buffer of 1 .. 64 channels, interleaved
    *                                    or not. Its @c pBuf is the initial input pointer, rebound later by
    *                                    @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one int32 buffer of one value per channel,
    *                                    one column with a 4-byte pitch or one row.
    * @param [in] pConfig          : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   ClippingDetector(const TISP_BufDescList                 *pInputs,
                    const TISP_BufDescList                 *pOutputs,
                    const ClippingDetectorConfig           *pConfig,
                    const ClippingDetectorTunableParams<T> *pDefaultTunableParams,
                    const char                             *nodeName,
                    uint32_t                                nodeId,
                    ErrorCtxt                              &errorCtx);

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
   ~ClippingDetector() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
