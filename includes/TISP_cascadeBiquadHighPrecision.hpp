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
 *  \class CascadeBiquadHighPrecision
 *  @brief Provides node-level APIs for the DSPLIB_cascadeBiquadHighPrecision kernel from DSPLIB.
 *  @tparam T        : Supports float
 *
 *  @details Applies a cascade of high precision biquad stages to each channel of an interleaved input block. Every
 *           stage is realized with the low noise state-space structure (D. McGrath, AES 127th Convention, 2009),
 *           whose coefficients the kernel derives in double precision from the direct-form coefficients
 *           [b0, b1, b2, a1, a2] (a0 = 1 is implied). This keeps the poles in place for filters with poles close to
 *           z = 1, such as low frequency high-pass filters at high sample rates. For a stage with input x and state
 *           variables Sa, Sb every sample is computed as
 *
 *           @code
 *           y   = K x + Sa
 *           Sa' = Fa x + Gaa Sa + Sb
 *           Sb' = Fb x + Gab Sa + Gaa Sb
 *           @endcode
 *
 *           Every stage runs on every block, in every channel. A stage that should not filter takes the identity
 *           coefficients [1, 0, 0, 0, 0].
 *
 *           With @ref CascadeBiquadHighPrecisionConfig::smoothingTimeMs greater than 0, coefficient updates after
 *           the default coefficients are smoothed by the kernel (DSPLIB_cascadeBiquadCoeffSmoothing inside
 *           DSPLIB_cascadeBiquadHighPrecision): each exec call moves the filters one step of a linear ramp, in
 *           parameters that keep every intermediate filter stable, towards the new target. A ramp lasts
 *
 *           @code
 *           N = max(1, ceil(smoothingTimeMs / 1000 * sampleRate / blockSize))
 *           @endcode
 *
 *           blocks, whatever the size of the change, and ends exactly on the filters an update without smoothing
 *           would have loaded. An update during a ramp starts a new ramp from the filters in use. The default
 *           coefficients are always applied at once. With smoothingTimeMs = 0 every update is applied at once.
 *
 *           The coefficients are not checked. Each stage must be finite and stable, |a2| < 1 and |a1| < 1 + a2,
 *           and its poles must stay strictly inside the unit circle once its high precision coefficients are
 *           rounded to single precision (this fails for a real pole within about 3e-8 of z = 1). An invalid stage
 *           gives an unstable or NaN output, and a ramp towards it unstable or NaN intermediate filters.
 *
 *           | Buffer    | Layout (width x height)       | Notes                                          |
 *           |-----------|-------------------------------|------------------------------------------------|
 *           | Input     | numChannels x blockSize       | Interleaved, one row per sample                |
 *           | Output    | numChannels x blockSize       | Interleaved, same pitch as the input           |
 *           | State [0] | numChannels x (2 * numStages) | Row 2 * stage holds Sa, row 2 * stage + 1 Sb   |
 *           | State [1] | @ref calcCoeffsSize elements  | Coefficients in kernel layout, 64-byte aligned |
 *
 *           Input and output must be different, non-overlapping buffers; the kernel does not support in-place
 *           operation. State [1] is written by the node only: callers supply its memory, keep it for the lifetime of
 *           the node, and pass direct-form coefficients.
 *
 * @image html cascadeBiquadHighPrecision_node_kernel.svg "CascadeBiquadHighPrecision node block diagram" width=1000px
 */

/**
 * @brief Runtime parameter IDs of the @ref CascadeBiquadHighPrecision node for setParams / getParams.
 */
enum class CascadeBiquadHighPrecisionParamId : uint16_t {
   kBypass       = 0, /**< kBypass: uint32_t bypass mode; `0` applies the filter, `1` copies input to output */
   kFilterCoeffs = 1, /**< kFilterCoeffs: direct-form coefficients, laid out as [numSets][numStages][5] floats with
                           [b0, b1, b2, a1, a2] per stage; smoothed when the smoothing time is more than 0 */
   kAll = 3           /**< kAll: all tunable params as one @ref CascadeBiquadHighPrecisionTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref CascadeBiquadHighPrecision node.
 *
 * @details Required. The smoothing time, the sample rate and the number of samples per block of the input buffer
 *          fix the length of a ramp, see DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff. A smoothing time
 *          of more than 1e9 blocks is rejected.
 */
struct CascadeBiquadHighPrecisionConfig {
   size_t numStages       = 0U;       /*!< Number of biquad stages. */
   bool   enableNChCoeffs = false;    /*!< `true`: one coefficient set per channel, `false`: one set for all. */
   float  smoothingTimeMs = 0.0F;     /*!< Ramp time of a coefficient update in ms; `0` applies updates at once. */
   float  sampleRate      = 48000.0F; /*!< Sample rate in Hz, used to convert the smoothing time. */
};

/**
 * @brief Tunable parameters of the @ref CascadeBiquadHighPrecision node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref CascadeBiquadHighPrecisionParamId::kAll payload
 *          of @ref CascadeBiquadHighPrecision::setParams / @ref CascadeBiquadHighPrecision::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct CascadeBiquadHighPrecisionTunableParams {
   uint32_t bypassMode = 0U;      /*!< `0`: apply the filter, `1`: copy input to output. */
   T       *pRawCoeffs = nullptr; /*!< Direct-form coefficients [numSets][numStages][5]; the node copies them, the
                                       caller keeps ownership. Required as constructor default and for setParams(kAll).
                                       For getParams(kAll) it is the caller buffer that receives the target
                                       coefficients (skipped if `nullptr`). */
};

template <typename T> class CascadeBiquadHighPrecision final : public VirtualOp {

   NodeInfo       _nodeInfo;   /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _in;         /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;        /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _state;      /*!< State buffer descriptor [0] (Sa and Sb of every stage) */
   T             *_coeffs;     /*!< State buffer [1]: coefficients in kernel layout, caller-owned */
   size_t         _numStages;  /*!< Number of biquad stages */
   size_t         _numSets;    /*!< Number of coefficient sets: numChannels or 1 */
   uint32_t       _bypassMode; /*!< Bypass mode: `0` applies the filter, `1` copies input to output */

   std::unique_ptr<T[]> _rawReorder; /*!< Per channel direct-form coefficients reordered to [numStages * 5][numSets]
                                          for the kernel; not allocated for shared coefficients */
   std::unique_ptr<T[]> _rawTarget;  /*!< Last coefficients passed to the kernel, [numSets][numStages][5], returned
                                          by @ref getParams */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level DSPLIB_cascadeBiquadHighPrecision kernel */

   /**
    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    *
    * @throw None
    */
   void bypassCopy() noexcept;

   /**
    * @brief Hands direct-form coefficients to the kernel.
    *
    * @details Reorders the coefficients into the layout of the kernel, calls DSPLIB_cascadeBiquadHighPrecision_set
    *          and keeps a copy for @ref getParams. The coefficients are not checked.
    *
    * @param [in]     pRawCoeffs : Coefficients laid out as [numSets][numStages][5]
    * @param [in,out] errorCtx   : Error context for reporting errors
    *
    * @retval true  : Coefficients accepted
    * @retval false : The kernel rejected them
    */
   bool loadCoeffs(const T *pRawCoeffs, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a DSPLIB_cascadeBiquadHighPrecision node.
    *
    * @details Validates the buffer descriptors and initializes the DSPLIB_cascadeBiquadHighPrecision kernel. Rows
    *          are samples and columns are channels. The filter state is cleared and the default coefficients are
    *          applied at once.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one interleaved buffer. Its @c pBuf is the
    *                                    initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one interleaved buffer with the shape and
    *                                    pitch of the input, not overlapping it.
    * @param [in] pStates               : State buffer descriptors; exactly two buffers: [0] the filter state, one
    *                                    column per channel and `2 * numStages` rows; [1] the coefficients, at least
    *                                    @ref calcCoeffsSize elements, 64-byte aligned.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required, with a non-null @c pRawCoeffs.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in,out] errorCtx          : Error context for reporting constructor errors
    *
    * @throw None
    */
   CascadeBiquadHighPrecision(const TISP_BufDescList                           *pInputs,
                              const TISP_BufDescList                           *pOutputs,
                              const TISP_BufDescList                           *pStates,
                              const CascadeBiquadHighPrecisionConfig           *pConfig,
                              const CascadeBiquadHighPrecisionTunableParams<T> *pDefaultTunableParams,
                              const char                                       *nodeName,
                              uint32_t                                          nodeId,
                              ErrorCtxt                                        &errorCtx);

   /**
    * @brief Execute the operation
    *
    * Filters one block, or copies the input to the output in bypass. During a ramp each call first moves the
    * coefficients one step towards their targets.
    *
    */
   void exec() noexcept override;

   /**
    * @brief Set source and destination addresses for the operation
    *
    * Rebinds only the input and output buffer pointers; state, coefficients and geometry stay. The input and output
    * buffers must not overlap while the filter is applied.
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
    * expected byte size for the given parameter.
    *
    * Coefficients are not checked, see the requirements in the class description. For
    * @ref CascadeBiquadHighPrecisionParamId::kAll the bypass mode only changes once the coefficients are accepted.
    *
    * New coefficients do not clear the filter state: with smoothing the kernel ramps from the current filters to
    * the new ones. Leaving node bypass clears the state.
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
    * For @c kFilterCoeffs the target direct-form coefficients are
    * returned in the [numSets][numStages][5] layout: the last ones passed to the node. For
    * @c kAll the @c pRawCoeffs member of the payload must point to a
    * writable buffer of numSets x numStages x 5 elements, or be `nullptr` to skip the coefficients.
    *
    * If the buffer is too small, the call fails (returns `false`) and the exact required byte capacity is
    * written to `*size`.
    *
    * @param [in] paramId      : Parameter ID to query
    * @param [in,out] value    : Pointer to a buffer where parameters will be stored; for @c kAll its @c pRawCoeffs
    *                           member is read to find the coefficient destination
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
    * @retval const NodeBufParams& : A constant reference to the NodeBufParams representing node's i/o buffer properties
    */
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Compute the size of state buffer [1], the coefficients in kernel layout.
    *
    * @details The size depends on the config: a smoothing time above 0 adds the state of the ramp.
    *
    * @param [in] numChannels : Number of channels
    * @param [in] config      : Construction-time parameters
    *
    * @retval size_t : Number of elements of type T; 0 for an invalid config
    */
   static size_t calcCoeffsSize(size_t numChannels, const CascadeBiquadHighPrecisionConfig &config) noexcept;

   /**
    * @brief Clean and reset all internal state buffers to zero
    *
    * Clears the filter state. The coefficients and a running ramp stay.
    *
    * @throw None
    */
   void cleanInternalBuffers() noexcept override;

   /**
    * @brief Destructor
    *
    * This destructor is set to default.
    */
   ~CascadeBiquadHighPrecision() = default;
};

/** @} */

} // namespace DSPLIB

} // namespace TISP
