// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <cstdint>

namespace TISP {

namespace DSPLIB {

/**
 *  @ingroup dsplibNode
 */

/**@{*/

/**
 *  \class ButterworthFilter
 *  @brief Provides node-level APIs for a Butterworth low-pass, high-pass or all-pass filter over the
 *         DSPLIB_cascadeBiquadHighPrecision kernel from DSPLIB, or over the DSPLIB_cascadeBiquad kernel in a direct
 *         form.
 *  @tparam T        : Supports float
 *
 *  @details Applies an N-th order (1 to 8) Butterworth filter, designed from a cutoff and a filter type, to each
 *           channel of an interleaved input block; the state buffer carries the filter across blocks.
 *
 *  @par Method
 *           The node designs ceil(N/2) biquad stages [b0 b1 b2 a1 a2] in double precision: bilinear transform with a
 *           pre-warped cutoff, one stage per pole pair s^2 + c s + 1 with c = 2 sin(pi (2k + 1) / 2N), and for odd N a
 *           last first-order stage (b2 = a2 = 0). The numerators are built from the float-rounded denominators, so the
 *           gain at DC (low-pass) and at Nyquist (high-pass) stays 1. All channels get the same design, handed to the
 *           kernel of @ref ButterworthFilterConfig::biquadForm. With smoothingTime > 0 a cutoff or filter type change
 *           is ramped linearly over smoothingTime, one step per block, by DSPLIB_cascadeBiquadCoeffSmoothing (inside
 *           DSPLIB_cascadeBiquadHighPrecision for high precision).
 *
 *  @par Biquad forms
 *  | biquadForm  | Kernel                            | Structure                            | State rows per stage |
 *  |-------------|-----------------------------------|--------------------------------------|----------------------|
 *  | 1           | DSPLIB_cascadeBiquad              | DSPLIB_BIQUAD_DF1, direct form I     | 4                    |
 *  | 2           | DSPLIB_cascadeBiquad              | DSPLIB_BIQUAD_DF2, direct form II    | 2                    |
 *  | 3           | DSPLIB_cascadeBiquad              | DSPLIB_BIQUAD_TDF2, transposed DF II | 2                    |
 *  | 4 (default) | DSPLIB_cascadeBiquadHighPrecision | low noise state space                | 2                    |
 *
 *           The direct forms filter with float coefficients and lose precision at a low cutoff (poles close to
 *           z = 1), which the high precision state-space structure avoids. DSPLIB_BIQUAD_TIF (0) is not supported:
 *           DSPLIB_cascadeBiquadCoeffSmoothing has no output for it.
 *
 *  @par Memory Requirements
 *           State buffers in @p pStates, S = ceil(order / 2):
 *  | Descriptor | Content                                          | Floats                           |
 *  |------------|--------------------------------------------------|----------------------------------|
 *  | [0]        | Filter state                                     | numChannels x S x rows per stage |
 *  | [1]        | Coefficients (high precision: + its ramp state)  | @ref calcCoeffsSize              |
 *  | [2]        | Ramp state, direct forms with smoothingTime > 0  | @ref calcRampStateSize           |
 *
 *           calcCoeffsSize is 5 S, or 20 S for high precision with smoothingTime > 0; calcRampStateSize is 15 S.
 *
 *  @par Preconditions
 *           - Input and output are interleaved, float, with the same dimensions and the same row pitch, and must not
 *             overlap (no in-place).
 *           - The state buffer [0] has one column per channel and S x (state rows per stage) rows, see the biquadForm
 *             table; [1] and [2] are 64-byte aligned.
 *           - The cutoff lies in [@ref kButterworthMinCutoffHz, @ref kButterworthMaxCutoffRatio x sampleRate]. A design
 *             whose float coefficients put a pole on or outside the unit circle is rejected, e.g. a cutoff of a few Hz
 *             at a high order and sample rate; for high precision also after the conversion to the state-space form.
 *
 * @image html butterworthFilter_node_kernel.svg "ButterworthFilter node block diagram" width=900px
 */

/** @brief Lowest filter order */
constexpr uint32_t kButterworthMinOrder = 1U;
/** @brief Highest filter order */
constexpr uint32_t kButterworthMaxOrder = 8U;
/** @brief Highest number of biquad stages, ceil(kButterworthMaxOrder / 2) */
constexpr uint32_t kButterworthMaxStages = 4U;
/** @brief Number of coefficients per biquad stage: b0, b1, b2, a1, a2 */
constexpr uint32_t kButterworthNumCoeffsPerStage = 5U;
/** @brief Lowest cutoff in Hz */
constexpr double kButterworthMinCutoffHz = 1.0;
/** @brief Highest cutoff as a ratio of the sample rate */
constexpr double kButterworthMaxCutoffRatio = 0.49;

/**
 * @brief @ref ButterworthFilterConfig::biquadForm value of the high precision state-space filter
 *        (DSPLIB_cascadeBiquadHighPrecision), the default. Values 1 to 3 are DSPLIB_BIQUAD_DF1, DSPLIB_BIQUAD_DF2 and
 *        DSPLIB_BIQUAD_TDF2 of DSPLIB_cascadeBiquad.
 */
constexpr uint32_t kButterworthFormHighPrecision = 4U;

/**
 * @brief Runtime parameter IDs of the @ref ButterworthFilter node (@ref ButterworthFilter::setParams /
 *        @ref ButterworthFilter::getParams).
 */
enum class ButterworthFilterParamId : uint16_t {
   kBypass     = 0, /**< kBypass: uint32_t bypass mode; `0` filters, `1` copies input to output (on: clears state) */
   kCutoff     = 1, /**< kCutoff: float cutoff frequency in Hz */
   kFilterType = 2, /**< kFilterType: uint32_t filter type, see @ref ButterworthFilterType */
   kAll        = 3  /**< kAll: all tunable params as one @ref ButterworthFilterTunableParams payload */
};

/**
 * @brief Filter type of the @ref ButterworthFilter node.
 */
enum class ButterworthFilterType : uint32_t {
   kLowPass  = 0U, /**< Low-pass */
   kHighPass = 1U, /**< High-pass */
   kAllPass  = 2U  /**< All-pass, odd orders only */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref ButterworthFilter node.
 */
struct ButterworthFilterConfig {
   uint32_t order         = 0U;   /*!< Filter order, @ref kButterworthMinOrder to @ref kButterworthMaxOrder. */
   float    sampleRate    = 0.0F; /*!< Sample rate in Hz, finite, at least 1 / @ref kButterworthMaxCutoffRatio. */
   uint32_t biquadForm    = kButterworthFormHighPrecision; /*!< Biquad form, see the Biquad forms table. */
   float    smoothingTime = 10.0F; /*!< Ramp time in ms of a cutoff or filter type change; `0` applies it at once. */
};

/**
 * @brief Tunable parameters of the @ref ButterworthFilter node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref ButterworthFilterParamId::kAll payload of
 *          @ref ButterworthFilter::setParams / @ref ButterworthFilter::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct ButterworthFilterTunableParams {
   float cutoff = 1000.0F; /*!< Cutoff frequency in Hz, @ref kButterworthMinCutoffHz to
                                @ref kButterworthMaxCutoffRatio x sampleRate. */
   uint32_t filterType = static_cast<uint32_t>(ButterworthFilterType::kLowPass); /*!< Filter type. */
   uint32_t bypassMode = 0U; /*!< `0`: apply the filter, `1`: copy input to output and clear the state. */
};

template <typename T> class ButterworthFilter final : public VirtualOp {

   NodeInfo                          _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                    _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                    _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                    _state;         /*!< State buffer descriptor (filter variables) */
   ButterworthFilterConfig           _config;        /*!< Construction-time parameters */
   ButterworthFilterTunableParams<T> _tunableParams; /*!< Current tunable params */

   TISP::HandlePtr<char> _handle;       /*!< Handle to the filter kernel of biquadForm */
   TISP::HandlePtr<char> _smoothHandle; /*!< Handle to DSPLIB_cascadeBiquadCoeffSmoothing (direct forms, ramp) */
   float                *_coeffs;       /*!< Coefficient buffer the filter kernel reads (high precision: + ramp) */
   float                *_smoothState;  /*!< State of DSPLIB_cascadeBiquadCoeffSmoothing (direct forms, ramp) */

   void (ButterworthFilter::*_setImpl)(const float *pDesign, ErrorCtxt &errorCtx) noexcept; /*!< Set dispatch */
   void (ButterworthFilter::*_execImpl)() noexcept;                                         /*!< Exec dispatch */

   /**
    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    *
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

   /**
    * @brief Checks every tunable parameter of @p params against its range: the bypass mode, a known filter type, an
    *        odd order for the all-pass, and a cutoff in [@ref kButterworthMinCutoffHz,
    *        @ref kButterworthMaxCutoffRatio x sampleRate].
    *
    * @param [in] params   : Tunable parameters to check
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an out-of-range parameter
    * @retval true  : Every parameter is in range.
    * @retval false : A parameter is out of range.
    */
   bool checkTunableParams(const ButterworthFilterTunableParams<T> &params,
                           const char                              *funcName,
                           ErrorCtxt                               &errorCtx) const noexcept;

   /**
    * @brief Initializes DSPLIB_cascadeBiquadHighPrecision (biquadForm 4), with its embedded ramp when
    *        smoothingTime > 0, and binds the high precision set and exec paths.
    *
    * @param [in] smoothingCoeff : Ramp step per block, from DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff
    * @param [in] errorCtx       : Error context for reporting a kernel or allocation error
    */
   void initHighPrecision(float smoothingCoeff, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Initializes DSPLIB_cascadeBiquad in the direct form of biquadForm (1 to 3), and
    *        DSPLIB_cascadeBiquadCoeffSmoothing with the direct-form output when smoothingTime > 0, and binds the
    *        direct-form set and exec paths.
    *
    * @param [in] smoothingCoeff : Ramp step per block, from DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff
    * @param [in] errorCtx       : Error context for reporting a kernel or allocation error
    */
   void initDirectForm(float smoothingCoeff, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief High precision set path: hands the design to DSPLIB_cascadeBiquadHighPrecision_set.
    *
    * @param [in] pDesign  : Designed coefficients, [b0 b1 b2 a1 a2] per stage
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void setHighPrecision(const float *pDesign, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Direct-form set path with a ramp: hands the design to DSPLIB_cascadeBiquadCoeffSmoothing_set, which loads
    *        the first design at once and ramps towards later ones.
    *
    * @param [in] pDesign  : Designed coefficients, [b0 b1 b2 a1 a2] per stage
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void setDirectFormRamp(const float *pDesign, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Direct-form set path without a ramp: copies the design into the coefficient buffer.
    *
    * @param [in] pDesign  : Designed coefficients, [b0 b1 b2 a1 a2] per stage
    * @param [in] errorCtx : Unused, no step can fail
    */
   void setDirectForm(const float *pDesign, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief High precision exec path: one ramp step (when a ramp runs) and the filter, in
    *        DSPLIB_cascadeBiquadHighPrecision_exec.
    */
   void execHighPrecision() noexcept;

   /**
    * @brief Direct-form exec path with a ramp: one DSPLIB_cascadeBiquadCoeffSmoothing_exec step (it returns at once
    *        when no ramp runs), then DSPLIB_cascadeBiquad_exec.
    */
   void execDirectFormRamp() noexcept;

   /**
    * @brief Direct-form exec path without a ramp: DSPLIB_cascadeBiquad_exec.
    */
   void execDirectForm() noexcept;

   /**
    * @brief Checks a design as the kernels require it: finite float coefficients with the poles of every stage
    *        strictly inside the unit circle and, for high precision, the same after the conversion to the state-space
    *        form.
    *
    * @param [in] pDesign : Designed coefficients, [b0 b1 b2 a1 a2] per stage
    * @retval true  : The design is valid.
    * @retval false : A stage is not finite or not stable.
    */
   bool isDesignStable(const float *pDesign) const noexcept;

   /**
    * @brief Designs the filter of checked tunable parameters, checks the design and hands it to the set path of the
    *        biquad form, then keeps the parameters. The first call loads the design at once; later calls ramp towards
    *        it when smoothingTime > 0. A rejected design leaves the coefficients and the parameters unchanged.
    *
    * @param [in] params   : Tunable parameters to apply
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an unstable design or a kernel error
    */
   void applyTunableParams(const ButterworthFilterTunableParams<T> &params,
                           const char                              *funcName,
                           ErrorCtxt                               &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a ButterworthFilter node over DSPLIB_cascadeBiquadHighPrecision or DSPLIB_cascadeBiquad.
    *
    * @details Validates the buffer descriptors and parameters, initializes the kernels of the biquad form and loads
    *          the default design without smoothing. Rows are samples and columns are channels; the state buffer is
    *          cleared.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one interleaved buffer. Its @c pBuf is the
    *                                    initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one interleaved buffer.
    * @param [in] pStates               : State buffer descriptors: [0] the filter state, one column per channel and
    *                                    ceil(order / 2) x 2 rows (x 4 for DSPLIB_BIQUAD_DF1); [1] at least
    *                                    @ref calcCoeffsSize floats, 64-byte aligned; [2] (a direct form with
    *                                    smoothingTime > 0 only) at least @ref calcRampStateSize floats, 64-byte
    *                                    aligned. Two or three descriptors; the node never uses the ones its config
    *                                    does not need.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   ButterworthFilter(const TISP_BufDescList                  *pInputs,
                     const TISP_BufDescList                  *pOutputs,
                     const TISP_BufDescList                  *pStates,
                     const ButterworthFilterConfig           *pConfig,
                     const ButterworthFilterTunableParams<T> *pDefaultTunableParams,
                     const char                              *nodeName,
                     uint32_t                                 nodeId,
                     ErrorCtxt                               &errorCtx);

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
    * @param [in] addrs  : Structure containing source and destination addresses
    * @param [in] mode   : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Execute the operation
    *
    * @details Copies the input in bypass; otherwise runs the exec path bound to the biquad form: one ramp step of a
    *          pending design change, then the filter.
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
    * @brief Update runtime parameters with detailed error reporting
    *
    * @details A new cutoff or filter type is checked, designed and handed to the kernel, which ramps towards it from
    *          the coefficients in use; the filter state is kept. A rejected update leaves the node's design unchanged.
    *          Switching kBypass on clears the state, as @ref cleanInternalBuffers does.
    *
    * @param [in] paramId      : Parameter ID to update (@ref ButterworthFilterParamId)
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
    * @param [in] paramId      : Parameter ID to query (@ref ButterworthFilterParamId)
    * @param [out] value       : Pointer to a buffer where parameters will be stored
    * @param [in,out] size     : Input: capacity of value in bytes. Output: bytes written or required.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Clean and reset all internal state buffers to zero
    *
    * @retval None
    * @throw None
    */
   void cleanInternalBuffers() noexcept override;

   /**
    * @brief Compute the size of the kernel coefficient buffer, state descriptor [1], before constructing the node.
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 for an invalid config.
    */
   static size_t calcCoeffsSize(size_t numChannels, const ButterworthFilterConfig &config) noexcept;

   /**
    * @brief Compute the size of the ramp state buffer, state descriptor [2], before constructing the node.
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 when the node takes no descriptor [2] (high precision or smoothingTime = 0).
    */
   static size_t calcRampStateSize(size_t numChannels, const ButterworthFilterConfig &config) noexcept;

   /**
    * @brief Destructor
    */
   ~ButterworthFilter() = default;
};

/**@}*/

} // namespace DSPLIB

} // namespace TISP
