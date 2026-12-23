// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace TISP {

namespace AUDIOLIB {

/**
 *  @ingroup audiolibNode
 */

/**@{*/

/**
 * \class MultiplexerSmooth
 * @brief Provides node-level APIs for the AUDIOLIB_multiplexerSmooth kernel from AUDIOLIB.
 * @tparam T : Supports float, double.
 *
 * @details This kernel routes selected channels from one of the multiple input sources
 * to the output buffer, applying a smooth crossfade transition when switching between sources.
 *
 * <b>Processing Pipeline Overview:</b>
 * @code
 * ┌─────────────────────────────────────────────────────────────────────────────────────────┐
 * │                     MULTIPLEXER SMOOTH PROCESSING FLOW                                  │
 * └─────────────────────────────────────────────────────────────────────────────────────────┘
 *
 *    ┌──────────────────────┐
 *    │  Input Sources (pX0) │
 *    │  [Multiple sources]  │
 *    └──────────┬───────────┘
 *               │
 *               ▼
 *    ┌──────────────────────┐
 *    │   Input Selection    │
 *    │   (Based on srcIdx)  │
 *    └──────────┬───────────┘
 *               │
 *               ▼
 *    ┌──────────────────────┐     ┌──────────────────────┐
 *    │   Current Input      │◄────│ Previous Input State │
 *    │   (Selected Source)  │     │ (SmoothedSampleBuff) │
 *    └──────────┬───────────┘     └──────────┬───────────┘
 *               │                            │
 *               ▼                            ▼
 *    ┌──────────────────────┐     ┌──────────────────────┐
 *    │   Fade In Gains      │     │   Fade Out Gains     │
 *    │   (Sine Table)       │     │   (Cosine Table)     │
 *    └──────────┬───────────┘     └──────────┬───────────┘
 *               │                            │
 *               ▼                            ▼
 *    ┌──────────────────────────────────────────────────┐
 *    │              Crossfade / Smoothing               │
 *    │                                                  │
 *    │   Output = (PrevInput * Cos) + (CurrInput * Sin) │
 *    │   (Applied only for 'fadeTime' duration)         │
 *    └────────────────────────┬─────────────────────────┘
 *                             │
 *                             ▼
 *                  ┌──────────────────────┐
 *                  │    Output (pY)       │
 *                  └──────────────────────┘
 * @endcode
 *
 * <b>Data Format Support:</b>
 *
 *  | isInterleave | Input Data Layout (pX)        | Description                                    |
 *  |--------------|-------------------------------|------------------------------------------------|
 *  |      0       |  Planar (Channels x Samples)  |  Each row is a channel, each column a sample.  |
 *  |      1       |  Interleaved (Samples x Ch)   |  Each row is a sample time, across channels.   |
 *
 * <b>Key Dimensions & Memory:</b>
 *
 *  | Parameter       | Value / Constraint                                                          |
 *  |-----------------|-----------------------------------------------------------------------------|
 *  | numInputs       | 1 to @ref kMaxSrcAddr input descriptors, all with the output's layout/size  |
 *  | SmoothedSamples | `min((sampleRate * fadeTime) / 1000, numSamples)`, see @ref calcSmoothedSamples |
 *  | Gain tables     | `pGainFadeIn` / `pGainFadeOut`, `SmoothedSamples` elements each, caller-owned |
 *  | Scratch         | see @ref calcScratchBytes                                                   |
 *
 * <b>Scratch layout</b> (one region, see @ref calcScratchBytes): three dense blocks of
 * `numChannels * SmoothedSamples * sizeof(T)` bytes, each starting on a 64-byte boundary: the history of the
 * previously routed samples, the crossfade input workspace and the crossfade output workspace.
 *
 * <b>Crossfade Logic:</b>
 * When the source index (`srcIdx`) changes, the kernel performs a crossfade between the
 * previously selected input source and the newly selected source.
 *
 * - **Unchanged Source:** If `srcIdx` remains the same, a direct block copy is performed.
 * - **Changed Source:**
 *   - The first `SmoothedSamples` (determined by `fadeTime`) are computed as a weighted sum:
 *     `Output[i] = (PreviousInput[i] * CosGain[i]) + (CurrentInput[i] * SinGain[i])`
 *   - The remaining samples in the block are copied directly from the Current Input.
 *   - The `PreviousInput` state is updated for the next frame.
 *
 * <b>Configuration & Parameters:</b>
 *
 * | Parameter      | Configuration Time | Description |
 * |----------------|--------------------|------------------------------------------------------------------------------|
 * | fadeTime       | Instance Creation  | Duration of the crossfade in ms. <b>FIXED</b> at creation time.          |
 * | srcIdx         | Runtime            | Index of the input source to route. <b>ONLY</b> runtime changeable parameter. |
 * | sampleRate     | Instance Creation  | Sample rate of the audio stream.                                             |
 *
 */

/**
 * <b>Runtime Control Philosophy:</b>
 * The MultiplexerSmooth node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class MultiplexerSmoothParamId : uint16_t {
   kSrcIndex = 0, /**< kSrcIndex: uint32_t index of the input routed to the output */
   kAll      = 1  /**< kAll: all tunable params as one @ref MultiplexerSmoothTunableParams payload */
};

/**
 * @brief Tunable parameters of the @ref MultiplexerSmooth node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref MultiplexerSmoothParamId::kAll payload of
 *          @ref MultiplexerSmooth::setParams / @ref MultiplexerSmooth::getParams.
 */
template <typename T> struct MultiplexerSmoothTunableParams {
   uint32_t srcIndex = 0U; /*!< Index of the input routed to the output; an out-of-range value selects input 0 at
                                construction and is rejected by setParams. */
};

template <typename T> class MultiplexerSmooth final : public VirtualOp {

   NodeInfo                                _nodeInfo;       /*!< Node name, parameters, buffer params, and ID */
   size_t                                  _numInputs;      /*!< Number of input sources. */
   std::array<TISP_BufDesc2D, kMaxSrcAddr> _in;             /*!< Input buffer descriptors; setAddr rebinds pBuf */
   TISP_BufDesc2D                          _out;            /*!< Output buffer descriptor; setAddr rebinds pBuf */
   T                                      *_pY;             /*!< Output buffer. */
   const T                                *_pGainFadeIn;    /*!< Fade-in (sin) gains, caller-owned. */
   const T                                *_pGainFadeOut;   /*!< Fade-out (cos) gains, caller-owned. */
   T                                      *_pHistory;       /*!< Previously routed samples, start of the scratch. */
   T                                      *_pWsIn;          /*!< Crossfade input workspace, inside the scratch. */
   T                                      *_pWsOut;         /*!< Crossfade output workspace, inside the scratch. */
   size_t                                  _width;          /*!< Width of the buffers, in elements. */
   size_t                                  _height;         /*!< Height of the buffers, in rows. */
   size_t                                  _inPitch;        /*!< Pitch of every input, in elements. */
   size_t                                  _outPitch;       /*!< Pitch of the output, in elements. */
   size_t                                  _blkRows;        /*!< Rows of the faded region (and of the history). */
   size_t                                  _blkCols;        /*!< Columns of the faded region (and of the history). */
   size_t                                  _smoothedSamples; /*!< Number of samples faded after a source change. */
   size_t                                  _curentIdx;      /*!< Currently selected source. */
   size_t                                  _prevIdx;        /*!< Source routed by the previous exec. */
   bool                                    _isInterleave;   /*!< True when the buffers are interleaved. */
   bool                                    _directFade;     /*!< True when the whole frame is faded in place. */

   TISP::HandlePtr<char> _handleCrossFader; /*!< Handle to low level AUDIOLIB_crossfade kernel. */
   TISP::HandlePtr<char> _handleBlkCopy;    /*!< Handle to low level DSPLIB_blkCopy2D kernel. */

 public:
   /**
    * @brief Creates a MultiplexerSmooth node.
    *
    * @param [in] pInputs       : 1 to @ref kMaxSrcAddr input buffers, one per source, with the same layout,
    *                             dimensions and pitch as the output; interleaved: [samples x channels], else
    *                             [channels x samples].
    * @param [in] pOutputs      : One output buffer.
    * @param [in] pScratch      : Scratch buffer, 64-byte aligned (see @ref calcScratchBytes); may be null only when
    *                             calcScratchBytes() is zero (no samples to fade).
    * @param [in] scratchBytes  : Size of @c pScratch in bytes; at least calcScratchBytes().
    * @param [in] pGainFadeIn   : Caller-owned fade-in (sin) gains, @ref calcSmoothedSamples elements; must outlive
    *                             the node.
    * @param [in] pGainFadeOut  : Caller-owned fade-out (cos) gains, @ref calcSmoothedSamples elements; must outlive
    *                             the node.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required. An out-of-range srcIndex selects input 0.
    * @param [in] sampleRate    : Sample rate of the input signal.
    * @param [in] fadeTime      : Crossfade time in ms; clamped to the block length.
    * @param [in] nodeName      : Name of the node
    * @param [in] nodeId        : ID of the node
    * @param [in] errorCtx      : Error context for reporting constructor errors
    *
    * @throw None
    */
   MultiplexerSmooth(const TISP_BufDescList *pInputs,
                     const TISP_BufDescList *pOutputs,
                     void                   *pScratch,
                     size_t                  scratchBytes,
                     const T                *pGainFadeIn,
                     const T                *pGainFadeOut,
                     const MultiplexerSmoothTunableParams<T> *pDefaultTunableParams,
                     size_t                  sampleRate,
                     float                   fadeTime,
                     const char             *nodeName,
                     uint32_t                nodeId,
                     ErrorCtxt              &errorCtx);

   /**
    * @brief Number of samples faded after a source change.
    *
    * @details `min(sampleRate * fadeTime / 1000, numSamples)`; the size of each gain table.
    *
    * @param [in] numSamples : Samples per channel of one block.
    * @param [in] sampleRate : Sample rate of the input signal.
    * @param [in] fadeTime   : Crossfade time in ms.
    *
    * @retval size_t : Number of faded samples.
    */
   static size_t calcSmoothedSamples(size_t numSamples, size_t sampleRate, float fadeTime) noexcept;

   /**
    * @brief Scratch size in bytes a MultiplexerSmooth node needs.
    *
    * @details `3 * alignUp(numChannels * calcSmoothedSamples() * sizeof(T), 64)`.
    *
    * @param [in] numChannels : Channels per buffer.
    * @param [in] numSamples  : Samples per channel of one block.
    * @param [in] sampleRate  : Sample rate of the input signal.
    * @param [in] fadeTime    : Crossfade time in ms.
    *
    * @retval size_t : Scratch size in bytes.
    */
   static size_t calcScratchBytes(size_t numChannels, size_t numSamples, size_t sampleRate, float fadeTime) noexcept;

   /**
    * @brief Get the address of an input buffer
    *
    * Buffer Address Mapping:
    * - index 0 to _numInputs-1: _in[index].pBuf (input descriptors)
    *
    * @param[in]  index : Index of the input buffer (0 to _numInputs-1)
    * @retval     void* : Pointer to the input buffer, or nullptr if the index is invalid
    */
   void *getInputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the address of an output buffer
    *
    * Buffer Address Mapping:
    * - index 0: _pY (output data matrix) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0)
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of input buffers
    *
    * @retval    size_t : The number of input buffers (_numInputs)
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (1: _pY)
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
    * @brief Clean and reset all internal history buffers to zero when smoothedSamples are not equal to zero.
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

   ~MultiplexerSmooth() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
