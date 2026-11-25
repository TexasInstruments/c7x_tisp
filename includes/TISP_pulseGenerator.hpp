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
 * \class PulseGenerator
 * @brief Provides node-level APIs for the AUDIOLIB_pulseGenerator kernel from AUDIOLIB.
 * @tparam T : Supports float.
 *
 * @details Generates a periodic rectangular pulse: 1.0 for the first onTime ms of every period ms, 0.0 for the
 *          rest. The node is a source: it has no input and writes one channel of num_samples samples. The sample
 *          counter is carried across frames, so the pulse stays in phase when the parameters change via
 *          @ref setParams.
 *
 * @image html pulseGenerator_node_kernel.svg "PulseGenerator node block diagram" width=800px
 **/

/**
 * <b>Runtime Control Philosophy:</b>
 * The PulseGenerator node supports dynamic parameter updates via a robust runtime API. Users can modify
 * specific algorithmic parameters without needing to reconstruct the node.
 *
 */
enum class PulseGeneratorParamId : uint16_t {
   kPeriod = 0, /**< kPeriod: float period in ms */
   kOnTime = 1, /**< kOnTime: float on-time in ms */
   kIsOn   = 2, /**< kIsOn: int32_t run flag; `1` runs the pulse, `0` stops it after the current period */
   kAll    = 3  /**< kAll: all tunable params as one @ref PulseGeneratorTunableParams payload */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref PulseGenerator node.
 *
 * @details Required.
 */
struct PulseGeneratorConfig {
   int32_t samplingRate = 48000; /*!< Sampling rate in Hz, used to convert period and onTime to samples. */
};

/**
 * @brief Tunable parameters of the @ref PulseGenerator node, with their default values.
 *
 * @details Initial values of the runtime parameters, and the @ref PulseGeneratorParamId::kAll payload of
 *          @ref PulseGenerator::setParams / @ref PulseGenerator::getParams.
 *
 * @tparam T : Node element type (float).
 */
template <typename T> struct PulseGeneratorTunableParams {
   float   period = 10.0f; /*!< Total period of the pulse in ms, rounded to the nearest sample (at least 1). */
   float   onTime = 5.0f;  /*!< Duration of the 1.0 part of each period in ms; `onTime >= period` gives 1.0. */
   int32_t isOn   = 1;     /*!< `1`: run the pulse, `0`: finish the current period, then output 0.0. */
};

template <typename T> class PulseGenerator final : public VirtualOp {

   NodeInfo                       _nodeInfo;      /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D                 _out;           /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */
   PulseGeneratorConfig           _config;        /*!< Construction-time parameters */
   PulseGeneratorTunableParams<T> _tunableParams; /*!< Current tunable parameters */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_pulseGenerator kernel */

   /**
    * @brief Checks every tunable parameter of @p params against its range.
    *
    * @param [in] params   : Tunable parameters to check
    * @param [in] funcName : Function name for the error report
    * @param [in] errorCtx : Error context for reporting an out-of-range parameter
    * @retval true  : Every parameter is in range.
    * @retval false : A parameter is out of range.
    */
   bool
   checkTunableParams(const PulseGeneratorTunableParams<T> &params, const char *funcName, ErrorCtxt &errorCtx) noexcept;

   /**
    * @brief Hands checked tunable parameters to the kernel's set function, then keeps them.
    *
    * @param [in] params   : Tunable parameters to apply
    * @param [in] errorCtx : Error context for reporting a kernel error
    */
   void applyTunableParams(const PulseGeneratorTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept;

 public:
   /**
    * @brief Creates a PulseGenerator node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the node.
    *
    * @param [in] pInputs               : Input buffer descriptors; none: `nullptr` or an empty group `{ nullptr, 0 }`.
    * @param [in] pOutputs              : Output buffer descriptors; exactly 1 buffer: [0] one channel of
    *                                     num_samples samples.
    * @param [in] pConfig               : Construction-time parameters; required.
    * @param [in] pDefaultTunableParams : Initial tunable parameters; required.
    * @param [in] nodeName              : Name of the node
    * @param [in] nodeId                : ID of the node
    * @param [in] errorCtx              : Error context for reporting constructor errors
    *
    * @throw None
    */
   PulseGenerator(const TISP_BufDescList               *pInputs,
                  const TISP_BufDescList               *pOutputs,
                  const PulseGeneratorConfig           *pConfig,
                  const PulseGeneratorTunableParams<T> *pDefaultTunableParams,
                  const char                           *nodeName,
                  uint32_t                              nodeId,
                  ErrorCtxt                            &errorCtx);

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
    * @brief Get the number of output buffers
    *
    * @retval    size_t : The number of output buffers (1: output buffer)
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Set the output address for the operation
    *
    * @param [in] addrs  : Structure containing the destination address
    * @param [in] mode   : Mode of address setting; the node has no input, so only the output is set
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Update runtime parameters with detailed error reporting
    *
    * @param [in] paramId      : Parameter ID to update (@ref PulseGeneratorParamId)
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
    * @param [in] paramId      : Parameter ID to query (@ref PulseGeneratorParamId)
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
   ~PulseGenerator() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
