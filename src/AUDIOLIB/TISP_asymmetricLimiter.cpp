// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_asymmetricLimiter.hpp>
#include <cmath>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

//! [TISP::AsymmetricLimiter constructor]

template <typename T>
AsymmetricLimiter<T>::AsymmetricLimiter(const TISP_BufDescList                  *pInputs,
                                        const TISP_BufDescList                  *pOutputs,
                                        const AsymmetricLimiterTunableParams<T> *pDefaultTunableParams,
                                        const char                              *nodeName,
                                        uint32_t                                 nodeId,
                                        ErrorCtxt                               &errorCtx)
    : _in{}, _out{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("AsymmetricLimiter constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (!std::isfinite(pDefaultTunableParams->lower) || !std::isfinite(pDefaultTunableParams->upper)) {
      errorCtx.setInvalidParameterError("AsymmetricLimiter constructor", "lower and upper bounds must be finite");
   }
   else {
      /* Nothing to do here */
   }

   // Buffer checks (skipped once an error is set): one input, one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "AsymmetricLimiter constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "AsymmetricLimiter constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("AsymmetricLimiter constructor", "input and output interleave must match");
      }
      else if ((_in.width != _out.width) || (_in.height != _out.height)) {
         errorCtx.setInvalidParameterError("AsymmetricLimiter constructor", "input and output dimensions must match");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {

      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu, height=%zu", _in.width,
                      _in.height);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*********************************************************************************/
      /* Initialize data structures required by AUDIOLIB_asymmetricLimiter from AUDIOLIB */
      /*********************************************************************************/

      AUDIOLIB_asymmetricLimiter_InitArgs kerInitArgs;
      kerInitArgs.funcStyle = AUDIOLIB_FUNCTION_OPTIMIZED;

      _handle = make_unique_handle<char>(AUDIOLIB_asymmetricLimiter_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("AsymmetricLimiter constructor", "failed to allocate asymmetricLimiter handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         AUDIOLIB_STATUS status =
             AUDIOLIB_asymmetricLimiter_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for asymmetricLimiter to set SE/SA params */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_init_checkParams")) {
            status = AUDIOLIB_asymmetricLimiter_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);

            if (errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_init")) {
               // init does not set the bounds, so they must be set before the first exec
               AUDIOLIB_asymmetricLimiter_SetArgs kerSetArgs;
               kerSetArgs.asymmetricLimiterLower = pDefaultTunableParams->lower;
               kerSetArgs.asymmetricLimiterUpper = pDefaultTunableParams->upper;

               status = AUDIOLIB_asymmetricLimiter_set(_handle.get(), &kerSetArgs);
               (void) errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_set");
            }
         }
      }
   }
}

template <typename T> void *AsymmetricLimiter<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *AsymmetricLimiter<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t AsymmetricLimiter<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t AsymmetricLimiter<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::AsymmetricLimiter setAddr]
template <typename T> void AsymmetricLimiter<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if (mode == kAddrModeIn) {
      _in.pBuf = addr.src[0];
   }
   if (mode == kAddrModeOut) {
      _out.pBuf = addr.dst[0];
   }

   if (mode == kAddrModeInOut) {
      _in.pBuf  = addr.src[0];
      _out.pBuf = addr.dst[0];
   }
}

template <typename T> void AsymmetricLimiter<T>::exec() noexcept
{
   (void) AUDIOLIB_asymmetricLimiter_exec(_handle.get(), _in.pBuf, _out.pBuf);
}

template <typename T>
bool AsymmetricLimiter<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("AsymmetricLimiter::setParams", "value pointer is null");
   }
   else {
      AUDIOLIB_asymmetricLimiter_SetArgs kerSetArgs;

      switch (static_cast<AsymmetricLimiterParamId>(paramId)) {
      case AsymmetricLimiterParamId::kLower:
      case AsymmetricLimiterParamId::kUpper: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("AsymmetricLimiter::setParams",
                                              "Value size smaller than expected for kLower/kUpper");
         }
         else {
            // The kernel sets both bounds at once: read the current pair, replace one, write it back
            AUDIOLIB_STATUS status = AUDIOLIB_asymmetricLimiter_get(_handle.get(), &kerSetArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_get")) {
               float *pBound = (static_cast<AsymmetricLimiterParamId>(paramId) == AsymmetricLimiterParamId::kLower)
                                   ? &kerSetArgs.asymmetricLimiterLower
                                   : &kerSetArgs.asymmetricLimiterUpper;
               memcpy(pBound, value, sizeof(float));

               if (!std::isfinite(*pBound)) {
                  errorCtx.setInvalidParameterError("AsymmetricLimiter::setParams", "bound must be finite");
               }
               else {
                  status = AUDIOLIB_asymmetricLimiter_set(_handle.get(), &kerSetArgs);
                  (void) errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_set");
               }
            }
         }
         break;
      }
      case AsymmetricLimiterParamId::kAll: {
         const AsymmetricLimiterTunableParams<T> *pParams =
             static_cast<const AsymmetricLimiterTunableParams<T> *>(value);
         if (size < sizeof(AsymmetricLimiterTunableParams<T>)) {
            errorCtx.setInvalidParameterError("AsymmetricLimiter::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            if (!std::isfinite(pParams->lower) || !std::isfinite(pParams->upper)) {
               errorCtx.setInvalidParameterError("AsymmetricLimiter::setParams",
                                                 "lower and upper bounds must be finite");
            }
            else {
               kerSetArgs.asymmetricLimiterLower = pParams->lower;
               kerSetArgs.asymmetricLimiterUpper = pParams->upper;

               AUDIOLIB_STATUS status = AUDIOLIB_asymmetricLimiter_set(_handle.get(), &kerSetArgs);
               (void) errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_set");
            }
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("AsymmetricLimiter::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool AsymmetricLimiter<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (size == nullptr) {
      errorCtx.setNullPointerError("AsymmetricLimiter::getParams", "size pointer is null");
   }
   else {
      AUDIOLIB_asymmetricLimiter_SetArgs kerSetArgs;

      switch (static_cast<AsymmetricLimiterParamId>(paramId)) {
      case AsymmetricLimiterParamId::kLower:
      case AsymmetricLimiterParamId::kUpper: {
         if (value == nullptr) {
            errorCtx.setNullPointerError("AsymmetricLimiter::getParams", "value pointer is null");
         }
         else if (*size < sizeof(float)) {
            errorCtx.setInvalidParameterError("AsymmetricLimiter::getParams", "Value size smaller than expected");
         }
         else {
            AUDIOLIB_STATUS status = AUDIOLIB_asymmetricLimiter_get(_handle.get(), &kerSetArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_get")) {
               const float bound = (static_cast<AsymmetricLimiterParamId>(paramId) == AsymmetricLimiterParamId::kLower)
                                       ? kerSetArgs.asymmetricLimiterLower
                                       : kerSetArgs.asymmetricLimiterUpper;
               memcpy(value, &bound, sizeof(float));
            }
         }
         *size = sizeof(float);
         break;
      }
      case AsymmetricLimiterParamId::kAll: {
         AsymmetricLimiterTunableParams<T> *pParams = static_cast<AsymmetricLimiterTunableParams<T> *>(value);
         if (pParams == nullptr) {
            errorCtx.setNullPointerError("AsymmetricLimiter::getParams", "value pointer is null");
         }
         else if (*size < sizeof(AsymmetricLimiterTunableParams<T>)) {
            errorCtx.setInvalidParameterError("AsymmetricLimiter::getParams", "Value size smaller than expected");
         }
         else {
            AUDIOLIB_STATUS status = AUDIOLIB_asymmetricLimiter_get(_handle.get(), &kerSetArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_asymmetricLimiter_get")) {
               pParams->lower = kerSetArgs.asymmetricLimiterLower;
               pParams->upper = kerSetArgs.asymmetricLimiterUpper;
            }
         }
         *size = sizeof(AsymmetricLimiterTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("AsymmetricLimiter::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template class AsymmetricLimiter<float>;
template class AsymmetricLimiter<double>;

} // namespace AUDIOLIB
} // namespace TISP
