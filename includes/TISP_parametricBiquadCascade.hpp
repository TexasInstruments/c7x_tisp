// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_common.hpp"
#include <cstdint>
#include <dsplib.h>

namespace TISP {

namespace DSPLIB {

/**
 *  @ingroup dsplibNode
 */

/**@{*/

/**
 *  \class ParametricBiquadCascade
 *  @brief Provides node-level APIs for the DSPLIB_cascadeBiquadHighPrecision kernel from DSPLIB, or for the
 *         DSPLIB_cascadeBiquad kernel in a direct form, with the coefficients of every stage designed from a filter
 *         type, frequency, gain and Q.
 *  @tparam T        : Supports float
 *
 *  @details Applies a cascade of biquad stages, each designed from a @ref ParametricBiquadFilterType, freq, gain and
 *           Q, to each channel of an interleaved input block; the state buffer carries the filter across blocks.
 *
 *  @par Method
 *           The node designs the direct-form coefficients [b0 b1 b2 a1 a2] of every stage in double precision (RBJ
 *           Audio EQ Cookbook for the 2nd order types, prewarped bilinear transform for the 1st order types), rounds
 *           them to float and hands them to the kernel of @ref ParametricBiquadCascadeConfig::biquadForm. With
 *           smoothingTime > 0 every change of the design is ramped linearly over smoothingTime, one step per block, by
 *           DSPLIB_cascadeBiquadCoeffSmoothing (inside DSPLIB_cascadeBiquadHighPrecision for high precision).
 *
 *  @par Biquad forms
 *  | biquadForm  | Kernel                            | Structure                            | State rows per stage |
 *  |-------------|-----------------------------------|--------------------------------------|----------------------|
 *  | 1           | DSPLIB_cascadeBiquad              | DSPLIB_BIQUAD_DF1, direct form I     | 4                    |
 *  | 2           | DSPLIB_cascadeBiquad              | DSPLIB_BIQUAD_DF2, direct form II    | 2                    |
 *  | 3           | DSPLIB_cascadeBiquad              | DSPLIB_BIQUAD_TDF2, transposed DF II | 2                    |
 *  | 4 (default) | DSPLIB_cascadeBiquadHighPrecision | low noise state space                | 2                    |
 *
 *           The direct forms filter with float coefficients and lose precision on bass and high-Q designs (poles
 *           close to z = 1), which the high precision state-space structure avoids. DSPLIB_BIQUAD_TIF (0) is not
 *           supported: DSPLIB_cascadeBiquadCoeffSmoothing has no output for it.
 *
 *  @par Memory Requirements
 *           Taken from the handle arena besides the kernel handles (S = numStages, numSets = numChannels for
 *           per-channel designs and 1 otherwise, P = numChannels rounded up to a vector of floats for per-channel
 *           designs and 1 otherwise):
 *  | biquadForm, smoothingTime | Coefficient buffer (floats)       | Ramp state (floats) | Designs (floats) |
 *  |---------------------------|-----------------------------------|---------------------|------------------|
 *  | 4, 0                      | 5 S P                             | 0                   | 5 S numSets      |
 *  | 4, > 0                    | 4 x 5 S P, last 3 x 5 S P = ramp  | in the coefficients | 5 S numSets      |
 *  | 1 to 3, 0                 | 5 S P                             | 0                   | 5 S numSets      |
 *  | 1 to 3, > 0               | 5 S P                             | 3 x 5 S P           | 5 S numSets      |
 *
 *  @par Preconditions
 *           - Input and output are interleaved, float, with the same dimensions and the same row pitch, and must not
 *             overlap (no in-place).
 *           - The state buffer has one column per channel and numStages x (state rows per stage) rows, see the
 *             biquadForm table.
 *           - A design whose float coefficients put a pole on or outside the unit circle is rejected by the node,
 *             e.g. very low corner frequencies at a high Q; for high precision also after the conversion to the
 *             state-space form. The kernels do not check the coefficients.
 *
 * @image html parametricBiquadCascade_node_kernel.svg "ParametricBiquadCascade node block diagram" width=900px
 */

/**
 * @brief @ref ParametricBiquadCascadeConfig::biquadForm value of the high precision state-space filter
 *        (DSPLIB_cascadeBiquadHighPrecision), the default. Values 1 to 3 are DSPLIB_BIQUAD_DF1, DSPLIB_BIQUAD_DF2 and
 *        DSPLIB_BIQUAD_TDF2 of DSPLIB_cascadeBiquad.
 */
constexpr uint32_t kParametricBiquadFormHighPrecision = 4U;

/**
 * @brief Filter type of a stage of the @ref ParametricBiquadCascade node, with the knobs it reads.
 */
enum class ParametricBiquadFilterType : int32_t {
   kBypass           = 0,  /**< kBypass: passes the input unchanged */
   kGain             = 1,  /**< kGain: gain only (gain) */
   kButter1stLpf     = 2,  /**< kButter1stLpf: 1st order Butterworth low-pass (freq) */
   kButter2ndLpf     = 3,  /**< kButter2ndLpf: 2nd order Butterworth low-pass (freq) */
   kButter1stHpf     = 4,  /**< kButter1stHpf: 1st order Butterworth high-pass (freq) */
   kButter2ndHpf     = 5,  /**< kButter2ndHpf: 2nd order Butterworth high-pass (freq) */
   kAllpass1st       = 6,  /**< kAllpass1st: 1st order allpass (freq) */
   kAllpass2nd       = 7,  /**< kAllpass2nd: 2nd order allpass (freq, Q) */
   kShelf2ndLow      = 8,  /**< kShelf2ndLow: 2nd order low shelf (freq, gain) */
   kShelf2ndLowQ     = 9,  /**< kShelf2ndLowQ: 2nd order low shelf (freq, gain, Q) */
   kShelf2ndHigh     = 10, /**< kShelf2ndHigh: 2nd order high shelf (freq, gain) */
   kShelf2ndHighQ    = 11, /**< kShelf2ndHighQ: 2nd order high shelf (freq, gain, Q) */
   kPeakEq           = 12, /**< kPeakEq: peaking EQ (freq, gain, Q) */
   kNotch            = 13, /**< kNotch: notch (freq, Q) */
   kBandpass         = 14, /**< kBandpass: bandpass, 0 dB at freq (freq, Q) */
   kBessel1stLpf     = 15, /**< kBessel1stLpf: 1st order Bessel low-pass (freq) */
   kBessel1stHpf     = 16, /**< kBessel1stHpf: 1st order Bessel high-pass (freq) */
   kAsymShelf1stLow  = 17, /**< kAsymShelf1stLow: 1st order low shelf, pole at freq (freq, gain) */
   kAsymShelf1stHigh = 18, /**< kAsymShelf1stHigh: 1st order high shelf, pole at freq (freq, gain) */
   kSymShelf1stLow   = 19, /**< kSymShelf1stLow: 1st order low shelf, symmetric (freq, gain) */
   kSymShelf1stHigh  = 20, /**< kSymShelf1stHigh: 1st order high shelf, symmetric (freq, gain) */
   kVariableQLpf     = 21, /**< kVariableQLpf: 2nd order low-pass (freq, Q) */
   kVariableQHpf     = 22, /**< kVariableQHpf: 2nd order high-pass (freq, Q) */
   kNumTypes         = 23  /**< kNumTypes: number of filter types */
};

/**
 * @brief Runtime parameter IDs of the @ref ParametricBiquadCascade node (@ref ParametricBiquadCascade::setParams /
 *        @ref ParametricBiquadCascade::getParams).
 */
enum class ParametricBiquadCascadeParamId : uint16_t {
   kBypass     = 0, /**< kBypass: uint32_t bypass mode; `0` filters, `1` copies input to output (on: clears state) */
   kFilterType = 1, /**< kFilterType: int32_t filter type per stage, [numSets][numStages] */
   kFreq       = 2, /**< kFreq: float frequency per stage in Hz, [numSets][numStages] */
   kGain       = 3, /**< kGain: float gain per stage in dB, [numSets][numStages] */
   kQ          = 4, /**< kQ: float quality factor per stage, [numSets][numStages] */
   kAll        = 5  /**< kAll: all tunable params as one @ref ParametricBiquadCascadeTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref ParametricBiquadCascade node.
 *
 * @details Required. numSets, the number of designs per stage, is numChannels when enableNChCoeffs is `true` and 1
 *          otherwise.
 */
struct ParametricBiquadCascadeConfig {
   size_t   numStages       = 0U;                                 /*!< Number of biquad stages. */
   uint32_t biquadForm      = kParametricBiquadFormHighPrecision; /*!< Biquad form, see the Biquad forms table. */
   bool     enableNChCoeffs = false;    /*!< `true`: one design per channel, `false`: one design for all channels. */
   float    sampleRate      = 48000.0f; /*!< Sample rate in Hz, used by the filter design and the smoothing. */
   float    smoothingTime   = 10.0f;    /*!< Ramp time in ms of a design change; `0` applies a new design at once. */
};

/**
 * @brief Tunable parameters of the @ref ParametricBiquadCascade node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref ParametricBiquadCascadeParamId::kAll payload of
 *          @ref ParametricBiquadCascade::setParams / @ref ParametricBiquadCascade::getParams. Every array holds
 *          numSets x numStages values, [set][stage]. freq, gain and Q are read only by the filter types that use
 *          them (see @ref ParametricBiquadFilterType).
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct ParametricBiquadCascadeTunableParams {
   uint32_t bypassMode  = 0U;      /*!< `0`: apply the filter, `1`: copy input to output and clear the state. */
   int32_t *pFilterType = nullptr; /*!< Caller-owned array of @ref ParametricBiquadFilterType values; required, must
                                        outlive the node. */
   float *pFreq = nullptr;         /*!< Caller-owned array, frequency in Hz, 0 < freq < sampleRate / 2; required,
                                        must outlive the node. */
   float *pGain = nullptr;         /*!< Caller-owned array, boost (+) or cut (-) in dB; required, must outlive the
                                        node. */
   float *pQ = nullptr;            /*!< Caller-owned array, quality factor, > 0; required, must outlive the node. */
};

template <typename T> class ParametricBiquadCascade final : public VirtualOp {

   NodeInfo                                _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                          _in;       /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                          _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                          _state;    /*!< State buffer descriptor (filter variables) */
   ParametricBiquadCascadeConfig           _config;   /*!< Construction-time parameters */
   ParametricBiquadCascadeTunableParams<T> _tunableParams; /*!< Current tunable params; the arrays are the caller's */
   size_t                                  _numSets;       /*!< Designs per stage: numChannels or 1 */

   TISP::HandlePtr<char> _handle;       /*!< Handle to the filter kernel of biquadForm */
   float                *_coeffs;       /*!< Coefficient buffer the filter kernel reads (high precision: + ramp) */
   float                *_rawCoeffs;    /*!< Designed [b0 b1 b2 a1 a2], [numStages * 5][numSets], passed to set;
                                             nullptr for the direct forms without a ramp */
   TISP::HandlePtr<char> _smoothHandle; /*!< Handle to DSPLIB_cascadeBiquadCoeffSmoothing (direct forms, ramp) */
   float                *_smoothState;  /*!< State of DSPLIB_cascadeBiquadCoeffSmoothing (direct forms, ramp) */
   size_t                _coeffPitch;   /*!< Floats between two rows of @ref _coeffs (direct forms) */

   void (ParametricBiquadCascade::*_setImpl)(ErrorCtxt &errorCtx) noexcept; /*!< Set dispatch, per biquadForm */
   void (ParametricBiquadCascade::*_execImpl)() noexcept;                   /*!< Exec dispatch, per biquadForm */

   /**
    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,
    *        row by row, honouring both row pitches.
    *
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

   /**
    * @brief Checks every tunable parameter of @p params against its range: the bypass mode, the array pointers,
    *        and for every stage a known filter type, 0 < freq < sampleRate / 2 and Q > 0 where the type reads them,
    *        and a finite gain.
    *
    * @param [in] params   : Tunable parameters to check
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an out-of-range parameter
    * @retval true  : Every parameter is in range.
    * @retval false : A parameter is out of range.
    */
   bool checkTunableParams(const ParametricBiquadCascadeTunableParams<T> &params,
                           const char                                    *funcName,
                           ErrorCtxt                                     &errorCtx) noexcept;

   /**
    * @brief Designs one stage in double precision as [b0 b1 b2 a1 a2], a0 = 1.
    *
    * @param [in]  filterType : @ref ParametricBiquadFilterType of the stage, already checked
    * @param [in]  freq       : Frequency in Hz
    * @param [in]  gain       : Gain in dB
    * @param [in]  qFactor    : Quality factor
    * @param [out] pStageBa   : The 5 direct-form coefficients
    */
   void designStage(int32_t filterType, double freq, double gain, double qFactor, double *pStageBa) const noexcept;

   /**
    * @brief Initializes DSPLIB_cascadeBiquadHighPrecision (biquadForm 4), with its embedded ramp when
    *        smoothingTime > 0, allocates its coefficient buffer and binds the high precision set and exec paths.
    *
    * @param [in] pBufParamsIn        : Input buffer descriptor
    * @param [in] pBufParamsFilterVar : State buffer descriptor
    * @param [in] pBufParamsOut       : Output buffer descriptor
    * @param [in] smoothingCoeff      : Ramp step per block, from DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff
    * @param [in] errorCtx            : Error context for reporting a kernel or allocation error
    */
   void initHighPrecision(DSPLIB_bufParams2D_t *pBufParamsIn,
                          DSPLIB_bufParams2D_t *pBufParamsFilterVar,
                          DSPLIB_bufParams2D_t *pBufParamsOut,
                          float                 smoothingCoeff,
                          ErrorCtxt            &errorCtx) noexcept;

   /**
    * @brief Initializes DSPLIB_cascadeBiquad in the direct form of biquadForm (1 to 3), and
    *        DSPLIB_cascadeBiquadCoeffSmoothing with the direct-form output when smoothingTime > 0, allocates their
    *        buffers and binds the direct-form set and exec paths.
    *
    * @param [in] pBufParamsIn        : Input buffer descriptor
    * @param [in] pBufParamsFilterVar : State buffer descriptor
    * @param [in] pBufParamsOut       : Output buffer descriptor
    * @param [in] smoothingCoeff      : Ramp step per block, from DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff
    * @param [in] errorCtx            : Error context for reporting a kernel or allocation error
    */
   void initDirectForm(DSPLIB_bufParams2D_t *pBufParamsIn,
                       DSPLIB_bufParams2D_t *pBufParamsFilterVar,
                       DSPLIB_bufParams2D_t *pBufParamsOut,
                       float                 smoothingCoeff,
                       ErrorCtxt            &errorCtx) noexcept;

   /**
    * @brief High precision set path: hands the designed coefficients to DSPLIB_cascadeBiquadHighPrecision_set.
    *
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void setHighPrecision(ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Direct-form set path with a ramp: hands the designed coefficients to
    *        DSPLIB_cascadeBiquadCoeffSmoothing_set, which loads the first design at once and ramps towards later ones.
    *
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void setDirectFormRamp(ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Direct-form set path without a ramp: nothing to hand over, the design is written straight into the
    *        coefficient buffer.
    *
    * @param [in] errorCtx : Unused, no step can fail
    */
   void setDirectForm(ErrorCtxt &errorCtx) noexcept;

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
    * @brief Checks one designed stage as the kernels require it: finite float coefficients with both poles strictly
    *        inside the unit circle and, for high precision, the same after the conversion to the state-space form.
    *
    * @param [in] pStageBa : The 5 float direct-form coefficients [b0 b1 b2 a1 a2]
    * @retval true  : The stage is valid.
    * @retval false : The stage is not finite or not stable.
    */
   bool isStageStable(const float *pStageBa) const noexcept;

   /**
    * @brief Designs every stage of checked tunable parameters, checks every designed stage and hands the
    *        coefficients to the set path of the biquad form, then keeps the parameters. The first call loads the design
    *        at once; later calls ramp towards it when smoothingTime > 0.
    *
    * @param [in] params   : Tunable parameters to apply
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an unstable design or a kernel error
    */
   void applyTunableParams(const ParametricBiquadCascadeTunableParams<T> &params,
                           const char                                    *funcName,
                           ErrorCtxt                                     &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a ParametricBiquadCascade node over DSPLIB_cascadeBiquadHighPrecision or DSPLIB_cascadeBiquad.
    *
    * @details Validates the buffer descriptors and parameters, initializes the kernels of the biquad form and loads
    *          the default design without smoothing. Rows are samples and columns are channels;
    *          the state buffer is cleared.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly one interleaved buffer. Its @c pBuf is the
    *                                    initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs              : Output buffer descriptors; exactly one interleaved buffer.
    * @param [in] pStates               : State buffer descriptors, 64-byte aligned: [0] the filter state, one column
    *                                    per channel and `numStages` x 2 rows (x 4 for DSPLIB_BIQUAD_DF1); [1] at
    *                                    least @ref calcCoeffsSize floats; [2] (high precision, or a direct form with
    *                                    smoothingTime > 0) at least @ref calcRawCoeffsSize floats; [3] (a direct form
    *                                    with smoothingTime > 0 only) at least @ref calcRampStateSize floats. Two to
    *                                    four descriptors; the node never uses the ones its config does not need.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required, with non-null arrays.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   ParametricBiquadCascade(const TISP_BufDescList                        *pInputs,
                           const TISP_BufDescList                        *pOutputs,
                           const TISP_BufDescList                        *pStates,
                           const ParametricBiquadCascadeConfig           *pConfig,
                           const ParametricBiquadCascadeTunableParams<T> *pDefaultTunableParams,
                           const char                                    *nodeName,
                           uint32_t                                       nodeId,
                           ErrorCtxt                                     &errorCtx);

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
    * @details A new design is checked, designed and handed to the kernel, which ramps towards it from the
    *          coefficients in use. A rejected update leaves the node's design unchanged. Switching kBypass on clears
    *          the state, as @ref cleanInternalBuffers does.
    *
    * @param [in] paramId      : Parameter ID to update (@ref ParametricBiquadCascadeParamId)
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
    * @param [in] paramId      : Parameter ID to query (@ref ParametricBiquadCascadeParamId)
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
    * @brief Compute the size of the designed coefficient buffer, state descriptor [2], before constructing the node.
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 when the node takes no descriptor [2] (a direct form with smoothingTime = 0).
    */
   static size_t calcRawCoeffsSize(size_t numChannels, const ParametricBiquadCascadeConfig &config) noexcept;

   /**
    * @brief Compute the size of the kernel coefficient buffer, state descriptor [1], before constructing the node.
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 for an invalid config.
    */
   static size_t calcCoeffsSize(size_t numChannels, const ParametricBiquadCascadeConfig &config) noexcept;

   /**
    * @brief Compute the size of the ramp state buffer, state descriptor [3], before constructing the node.
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 when the node takes no descriptor [3] (high precision or smoothingTime = 0).
    */
   static size_t calcRampStateSize(size_t numChannels, const ParametricBiquadCascadeConfig &config) noexcept;

   /**
    * @brief Destructor
    */
   ~ParametricBiquadCascade() = default;
};

/** @} */

} // namespace DSPLIB

} // namespace TISP
