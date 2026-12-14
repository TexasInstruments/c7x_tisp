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
 * \class LinkwitzRileyFilter
 * @brief Provides node-level APIs for the LinkwitzRileyFilter node.
 * @tparam T : Supports float.
 *
 * @details Linkwitz-Riley low-pass, high-pass or all-pass filter of order 2, 4, 6, 8 or 10, float, interleaved.
 *
 * @par Method
 *          Low-pass and high-pass run the Butterworth filter of half the order twice. The all-pass runs the
 *          Butterworth all-pass once, then identity stages, so all three types have the same stage count.
 *
 * @par Crossover polarity
 *          For order 4 and 8, low-pass + high-pass equals the all-pass. For order 2, 6 and 10 the high-pass is in
 *          antiphase with the low-pass at the cutoff: subtract it (low-pass - high-pass) to get the all-pass, or the
 *          sum has a notch at the cutoff. The node does not invert the high-pass.
 *
 * @par Memory Requirements
 * | Descriptor | Content                                          | Size                                       |
 * |------------|--------------------------------------------------|--------------------------------------------|
 * | [0]        | Filter state                                     | numChannels x stages x (4 for DF1, else 2) |
 * | [1]        | Coefficients                                     | @ref calcCoeffsSize                        |
 * | [2]        | Ramp state, direct forms with smoothingTime > 0  | @ref calcRampStateSize                     |
 *
 * @par Preconditions
 *          - Input and output have the same dimensions and must not overlap.
 *
 * @image html linkwitzRileyFilter_node_kernel.svg "LinkwitzRileyFilter node block diagram" width=900px
 */

/** @brief Highest number of biquad stages (LR10) */
constexpr uint32_t kLinkwitzRileyMaxStages = 6U;
/** @brief Lowest cutoff in Hz */
constexpr double kLinkwitzRileyMinCutoffHz = 1.0;
/** @brief Highest cutoff as a ratio of the sample rate */
constexpr double kLinkwitzRileyMaxCutoffRatio = 0.49;

/** @brief biquadForm value of the high precision filter, the default */
constexpr uint32_t kLinkwitzRileyFormHighPrecision = 4U;

/**
 * @brief Runtime parameter IDs of the @ref LinkwitzRileyFilter node for setParams / getParams.
 */
enum class LinkwitzRileyFilterParamId : uint16_t {
   kBypass     = 0, /**< kBypass: uint32_t bypass mode; `0` filters, `1` copies input to output */
   kCutoff     = 1, /**< kCutoff: float cutoff frequency in Hz (-6 dB point) */
   kFilterType = 2, /**< kFilterType: uint32_t filter type, see @ref LinkwitzRileyFilterType */
   kAll        = 3  /**< kAll: all tunable params as one @ref LinkwitzRileyFilterTunableParams payload */
};

/**
 * @brief Filter type of the @ref LinkwitzRileyFilter node.
 */
enum class LinkwitzRileyFilterType : uint32_t {
   kLowPass  = 0U, /**< Low-pass */
   kHighPass = 1U, /**< High-pass */
   kAllPass  = 2U  /**< All-pass: low-pass + high-pass for order 4 and 8, low-pass - high-pass for 2, 6 and 10 */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref LinkwitzRileyFilter node.
 *
 * @details Fixed for the node's lifetime.
 */
struct LinkwitzRileyFilterConfig {
   uint32_t order         = 4U;                              /*!< Filter order: `2`, `4`, `6`, `8` or `10`. */
   uint32_t biquadForm    = kLinkwitzRileyFormHighPrecision; /*!< `1` DF1, `2` DF2, `3` TDF2, `4` high precision. */
   float    sampleRate    = 48000.0F;                        /*!< Sample rate in Hz, finite, at least 1 / 0.49. */
   float    smoothingTime = 10.0F;                           /*!< Ramp time in ms; `0` applies changes at once. */
};

/**
 * @brief Tunable parameters of the @ref LinkwitzRileyFilter node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref LinkwitzRileyFilterParamId::kAll payload of
 *          @ref LinkwitzRileyFilter::setParams / @ref LinkwitzRileyFilter::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct LinkwitzRileyFilterTunableParams {
   uint32_t bypassMode = 0U;      /*!< `0`: apply the filter, `1`: copy input to output. */
   float    cutoff     = 1000.0F; /*!< Cutoff frequency in Hz (-6 dB point), 1 Hz to 0.49 x sampleRate. */
   uint32_t filterType = static_cast<uint32_t>(LinkwitzRileyFilterType::kLowPass); /*!< Filter type. */
};

template <typename T> class LinkwitzRileyFilter final : public VirtualOp {

   NodeInfo                            _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                      _in;            /*!< Input buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                      _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D                      _state;         /*!< State [0]: filter state */
   LinkwitzRileyFilterConfig           _config;        /*!< Construction-time parameters */
   LinkwitzRileyFilterTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   TISP::HandlePtr<char> _handle;       /*!< Handle to the filter kernel of biquadForm */
   TISP::HandlePtr<char> _smoothHandle; /*!< Handle to DSPLIB_cascadeBiquadCoeffSmoothing (direct forms, ramp) */
   float                *_coeffs;       /*!< Coefficient buffer the filter kernel reads (high precision: + ramp) */
   float                *_smoothState;  /*!< State of DSPLIB_cascadeBiquadCoeffSmoothing (direct forms, ramp) */

   /**
    * @brief Copies input to output (bypass).
    *
    * @retval None
    * @throw None
    */
   void bypassCopy() noexcept;

   /**
    * @brief Checks the tunable parameters.
    *
    * @param [in] params   : Tunable parameters to check
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an out-of-range parameter
    * @retval true  : Every parameter is in range.
    * @retval false : A parameter is out of range.
    */
   bool checkTunableParams(const LinkwitzRileyFilterTunableParams<T> &params,
                           const char                                *funcName,
                           ErrorCtxt                                 &errorCtx) const noexcept;

   /**
    * @brief Designs the filter for @p params and loads it into the kernel.
    *
    * @param [in] params   : Tunable parameters to apply
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an unstable design or a kernel error
    */
   void applyTunableParams(const LinkwitzRileyFilterTunableParams<T> &params,
                           const char                                *funcName,
                           ErrorCtxt                                 &errorCtx) noexcept;

   /**
    * @brief Checks that every stage of a design is finite and stable.
    *
    * @param [in] pDesign : Designed coefficients, [b0 b1 b2 a1 a2] per stage
    * @retval true  : The design is valid.
    * @retval false : A stage is not finite or not stable.
    */
   bool isDesignStable(const float *pDesign) const noexcept;

   /**
    * @brief Initializes DSPLIB_cascadeBiquadHighPrecision.
    *
    * @param [in] numStages      : Number of biquad stages
    * @param [in] smoothingCoeff : Ramp step per block
    * @param [in] errorCtx       : Error context for reporting a kernel or allocation error
    */
   void initHighPrecision(uint32_t numStages, float smoothingCoeff, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Initializes DSPLIB_cascadeBiquad and, with smoothing, DSPLIB_cascadeBiquadCoeffSmoothing.
    *
    * @param [in] numStages      : Number of biquad stages
    * @param [in] smoothingCoeff : Ramp step per block
    * @param [in] errorCtx       : Error context for reporting a kernel or allocation error
    */
   void initDirectForm(uint32_t numStages, float smoothingCoeff, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a LinkwitzRileyFilter node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node.
    *
    * @param [in] pInputs               : Input buffer descriptors; exactly 1 buffer: [0] interleaved.
    * @param [in] pOutputs              : Output buffer descriptors; exactly 1 buffer: [0] interleaved.
    * @param [in] pStates               : State buffer descriptors; 2 or 3: state, coefficients, and the ramp state
    *                                    for a direct form with smoothingTime > 0.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   LinkwitzRileyFilter(const TISP_BufDescList                    *pInputs,
                       const TISP_BufDescList                    *pOutputs,
                       const TISP_BufDescList                    *pStates,
                       const LinkwitzRileyFilterConfig           *pConfig,
                       const LinkwitzRileyFilterTunableParams<T> *pDefaultTunableParams,
                       const char                                *nodeName,
                       uint32_t                                   nodeId,
                       ErrorCtxt                                 &errorCtx);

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
    * @brief Update runtime parameters with detailed error reporting
    *
    * @param [in] paramId      : Parameter ID to update (@ref LinkwitzRileyFilterParamId)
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
    * @param [in] paramId      : Parameter ID to query (@ref LinkwitzRileyFilterParamId)
    * @param [out] value       : Pointer to a buffer where parameters will be stored
    * @param [in,out] size     : Input: capacity of value in bytes. Output: bytes written or required.
    * @param [in,out] errorCtx : Error context for reporting errors
    *
    * @retval true          : Parameters retrieved successfully
    * @retval false         : Failed to retrieve parameters
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Execute the operation
    */
   void exec() noexcept override;

   /**
    * @brief Clean and reset all internal state buffers to zero
    *
    * @retval None
    * @throw None
    */
   void cleanInternalBuffers() noexcept override;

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
    * @brief Compute the size of state buffer [1].
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 for an invalid config.
    */
   static size_t calcCoeffsSize(size_t numChannels, const LinkwitzRileyFilterConfig &config) noexcept;

   /**
    * @brief Compute the size of state buffer [2].
    * @param [in] numChannels : Number of channels.
    * @param [in] config      : Construction-time parameters.
    * @retval size_t Number of floats; 0 when buffer [2] is not used.
    */
   static size_t calcRampStateSize(size_t numChannels, const LinkwitzRileyFilterConfig &config) noexcept;

   /**
    * @brief Destructor
    */
   ~LinkwitzRileyFilter() = default;
};

/** @} */

} // namespace DSPLIB

} // namespace TISP
