// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_subBlockStatistics.hpp>

namespace TISP {
namespace AUDIOLIB {

//! [TISP::SubBlockStatistics constructor]

template <typename T>
SubBlockStatistics<T>::SubBlockStatistics(const TISP_BufDescList         *pInputs,
                                          const TISP_BufDescList         *pOutputs,
                                          const SubBlockStatisticsConfig *pConfig,
                                          const char                     *nodeName,
                                          uint32_t                        nodeId,
                                          ErrorCtxt                      &errorCtx)
    : _in{}, _out{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("SubBlockStatistics constructor", "build params pointer pConfig is null");
   }
   else if (pConfig->flagPerChanStats > 1U) {
      errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                        "flagPerChanStats must be either zero or one");
   }
   else if (pConfig->statisticsType > 9U) {
      errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                        "statisticsType must be between zero and nine");
   }
   else if (pConfig->streamMode > 1U) {
      errorCtx.setInvalidParameterError("SubBlockStatistics constructor", "streamMode must be either zero or one");
   }
   else if (pConfig->subBlockSize == 0U) {
      errorCtx.setInvalidParameterError("SubBlockStatistics constructor", "subBlockSize must be greater than zero");
   }
   else {
      /* Nothing to do here */
   }

   // Buffer checks (skipped once an error is set): one input, one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "SubBlockStatistics constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "SubBlockStatistics constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      if (_in.isInterleave != 0U) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor", "input 0 must be planar");
      }
      else if (_out.isInterleave != 0U) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor", "output 0 must be planar");
      }
      else if ((_in.width % pConfig->subBlockSize) != 0U) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                           "input 0 width must be a multiple of subBlockSize");
      }
      else if ((pConfig->streamMode == 1U) && (pConfig->subBlockSize != _in.width)) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                           "subBlockSize must equal the input width when streamMode is one");
      }
      else if ((pConfig->streamMode == 1U) && (pConfig->flagPerChanStats == 1U) && (_in.height > 1U)) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                           "flagPerChanStats must be zero when streamMode is one (one running "
                                           "statistic of all channels)");
      }
      else if (_out.width != (_in.width / pConfig->subBlockSize)) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                           "output 0 width must be the input width divided by subBlockSize");
      }
      else if (_out.height != ((pConfig->flagPerChanStats == 1U) ? _in.height : 1U)) {
         errorCtx.setInvalidParameterError("SubBlockStatistics constructor",
                                           "output 0 height must be the input height (per channel) or 1");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,subBlockSize=%u,flagPerChanStats=%u,statisticsType=%u,streamMode=%u",
                      _in.width, _in.height, pConfig->subBlockSize, pConfig->flagPerChanStats, pConfig->statisticsType,
                      pConfig->streamMode);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by AUDIOLIB_subBlockStatistics from AUDIOLIB */
      /***********************************************************************/
      AUDIOLIB_subBlockStatistics_InitArgs kerInitArgs;
      kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.subBlockSize = pConfig->subBlockSize;
      kerInitArgs.streamMode   = static_cast<uint8_t>(pConfig->streamMode);

      _handle = make_unique_handle<char>(AUDIOLIB_subBlockStatistics_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("SubBlockStatistics constructor", "failed to allocate subBlockStatistics handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status =
             AUDIOLIB_subBlockStatistics_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for subBlockStatistics to set SE/SA params */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_init_checkParams")) {
            status = AUDIOLIB_subBlockStatistics_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_init")) {
            AUDIOLIB_subBlockStatistics_SetArgs kerSetArgs;
            kerSetArgs.flagPerChanStats = static_cast<uint8_t>(pConfig->flagPerChanStats);
            kerSetArgs.statisticsType   = static_cast<uint8_t>(pConfig->statisticsType);
            kerSetArgs.funcStyle        = AUDIOLIB_FUNCTION_OPTIMIZED;
            status                      = AUDIOLIB_subBlockStatistics_set(_handle.get(), &kerSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_set");
         }
      }
   }
}

template <typename T> void *SubBlockStatistics<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *SubBlockStatistics<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t SubBlockStatistics<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t SubBlockStatistics<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::SubBlockStatistics setAddr]
template <typename T> void SubBlockStatistics<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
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

template <typename T> void SubBlockStatistics<T>::exec() noexcept
{
   AUDIOLIB_subBlockStatistics_exec(_handle.get(), _in.pBuf, _out.pBuf);
}

template class SubBlockStatistics<float>;
template class SubBlockStatistics<double>;

} // namespace AUDIOLIB
} // namespace TISP
