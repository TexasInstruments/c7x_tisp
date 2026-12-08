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
 * \class Sinusoidgenerator
 * @brief Provides node-level APIs for the AUDIOLIB_sinusoidGenerator kernel from AUDIOLIB.
 * @tparam T : Supports float.
 *
 * @details This kernel generates an output signal \f$y[n]\f$ by calculating the sine
 * of a phase \f$\phi[n]\f$:
 * \f[y[n] = \sin(\phi[n])\f]
 *
 * The phase \f$\phi[n]\f$ is accumulated at each sample by a phase increment value,
 * \f$\Delta\phi[n]\f$, which determines the instantaneous frequency \f$f[n]\f$.
 * The phase wraps around \f$2\pi\f$ to remain in range.
 * \f[\phi[n] = (\phi[n-1] + \Delta\phi[n]) \pmod{2\pi}\f]
 *
 * The phase increment \f$\Delta\phi[n]\f$ is calculated from the frequency \f$f[n]\f$
 * and the sampling rate \f$f_s\f$:
 * \f[\Delta\phi[n] = \frac{2 \pi f[n]}{f_s}\f]
 *
 * The kernel supports smooth transitions between a `startFrequency` and a
 * `targetFrequency` over a specified `smoothingTime`.
 *
 * @image html sinusoidGenerator_node_kernel.svg "Sinusoidgenerator node block diagram" width=800px
 */

/**
 * @brief Construction-time (non-tunable) parameters of the @ref Sinusoidgenerator node.
 *
 * @details Required; sets the start phase and the frequency glide of the generated sine.
 */
struct SinusoidgeneratorConfig {
   float startPhase    = 0.0f;         /*!< The phase at which the signal starts (in degrees). Any value is valid. */
   float smoothingTime = 0.0f;         /*!< The time to transition from start to target frequency (in milliseconds);
                                          must not be negative. 0 for an instant change. */
   int32_t  samplingRate    = 48000;   /*!< The audio sampling rate in Hz (e.g., 48000); must be greater than zero. */
   uint32_t executionMode   = 1U;      /*!< Execution mode: 0 for scalar, 1 for vector. */
   float    startFrequency  = 1000.0f; /*!< The frequency of the signal at the start (in Hz); must not be zero. */
   float    targetFrequency = 1000.0f; /*!< The target frequency for the signal to transition to (in Hz); must not be
                                          zero. */
};

template <typename T> class Sinusoidgenerator final : public VirtualOp {

   NodeInfo       _nodeInfo; /*!< Node name, parameters, buffer params, and ID */
   TISP_BufDesc2D _out;      /*!< Output buffer descriptor; @ref setAddr rebinds its pBuf */

   TISP::HandlePtr<char> _handle; /*!< Handle to low level AUDIOLIB_sinusoidGenerator kernel. */

 public:
   /**
    * @brief Creates an AUDIOLIB_sinusoidGenerator node.
    *
    * @details Validates the buffer descriptors and parameters, then initializes the AUDIOLIB_sinusoidGenerator
    *          kernel for one channel of @c width samples.
    *
    * @param [in] pInputs  : Input buffer descriptors; none: `nullptr` or an empty group `{ nullptr, 0 }`.
    * @param [in] pOutputs : Output buffer descriptors; exactly one buffer with a single channel. Its @c pBuf is the
    *                        initial output pointer, rebound later by @ref setAddr.
    * @param [in] pConfig  : Construction-time parameters; required.
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   Sinusoidgenerator(const TISP_BufDescList        *pInputs,
                     const TISP_BufDescList        *pOutputs,
                     const SinusoidgeneratorConfig *pConfig,
                     const char                    *nodeName,
                     uint32_t                       nodeId,
                     ErrorCtxt                     &errorCtx);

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
    * @brief Set the destination address for the operation
    *
    * This function sets the output (destination) address for the operation.
    * This kernel has no inputs; only the output buffer address is relevant.
    *
    * @param [in] addrs : Structure containing the destination address
    * @param [in] mode  : Mode of address setting (output)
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
    * @brief Destructor
    *
    * This destructor is set to default
    *
    */

   ~Sinusoidgenerator() = default;
};

/** @} */

} // namespace AUDIOLIB

} // namespace TISP
