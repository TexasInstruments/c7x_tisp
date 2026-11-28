// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_superNode_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_util.hpp>
#include <c7x.h>
#include <cstddef>
#include <cstdint>
#if !defined(HOST_EMULATION) && (defined(SOC_AM62DX) || defined(SOC_AM62AX))
#include <kernel/nortos/dpl/c75/CacheP_c75.h>
#endif

namespace TISP {
namespace SuperNode {

#define NUM_IN_CHANNELS (2)
#define NUM_OUT_CHANNELS (2)

//! [supernode example]

template <typename dTypeIn, typename dTypeOut>
I2dI2dToO2dO2d<dTypeIn, dTypeOut>::I2dI2dToO2dO2d(std::unique_ptr<opVec> &&_myOpVec,
                                                  dTypeIn                 *_pInA,
                                                  dTypeIn                 *_pInB,
                                                  dTypeOut                *_pOutA,
                                                  dTypeOut                *_pOutB,
                                                  dTypeIn                 *_pInBlockA,
                                                  dTypeIn                 *_pInBlockB,
                                                  dTypeOut                *_pOutBlockA,
                                                  dTypeOut                *_pOutBlockB,
                                                  size_t                   _widthA,
                                                  size_t                   _heightA,
                                                  size_t                   _widthB,
                                                  size_t                   _heightB,
                                                  size_t                   _widthOutA,
                                                  size_t                   _heightOutA,
                                                  size_t                   _widthOutB,
                                                  size_t                   _heightOutB,
                                                  size_t                   _blockWidthA,
                                                  size_t                   _blockHeightA,
                                                  size_t                   _blockWidthB,
                                                  size_t                   _blockHeightB,
                                                  size_t                   _blockWidthOutA,
                                                  size_t                   _blockHeightOutA,
                                                  size_t                   _blockWidthOutB,
                                                  size_t                   _blockHeightOutB,
                                                  size_t                   _inPitchA,
                                                  size_t                   _inPitchB,
                                                  size_t                   _outPitchA,
                                                  size_t                   _outPitchB,
                                                  size_t                   _numChannels)
    : BaseSuperNode(_numChannels, NUM_IN_CHANNELS, NUM_OUT_CHANNELS), myOpVec(std::move(_myOpVec)), pInA(_pInA),
      pInB(_pInB), pOutA(_pOutA), pOutB(_pOutB), pInBlockA(_pInBlockA), pInBlockB(_pInBlockB), pOutBlockA(_pOutBlockA),
      pOutBlockB(_pOutBlockB), blockWidthA(_blockWidthA), blockHeightA(_blockHeightA), blockWidthB(_blockWidthB),
      blockHeightB(_blockHeightB), blockWidthOutA(_blockWidthOutA), blockHeightOutA(_blockHeightOutA),
      blockWidthOutB(_blockWidthOutB), blockHeightOutB(_blockHeightOutB), widthA(_widthA), heightA(_heightA),
      widthB(_widthB), heightB(_heightB), widthOutA(_widthOutA), heightOutA(_heightOutA), widthOutB(_widthOutB),
      heightOutB(_heightOutB)

{

   /***********************/
   /* Configure input DMA */
   /***********************/

   // set transfer dimenssion structure
   dmaUtils<dTypeIn>::dmaAutoIncSetupXferPropIn2D(_widthA, _heightA, _blockWidthA, _blockHeightA, _inPitchA, _outPitchA,
                                                  &transferDimInA);
   // assign channel number
   _chIdIn[0] = 0;
   // Regular configuration for multi-element input
   dmaUtils<dTypeIn>::dmaAutoIncSetupXferPropIn2D(_widthB, _heightB, _blockWidthB, _blockHeightB, _inPitchB, _outPitchB,
                                                  &transferDimInB);
   _chIdIn[1] = 1;

   /***********************/
   /* Configure output DMA */
   /***********************/

   // set transfer dimenssion structure
   dmaUtils<dTypeOut>::dmaAutoIncSetupXferPropOut2D(_widthOutA, _heightOutA, _blockWidthOutA, _blockHeightOutA,
                                                    _inPitchA, _outPitchA, &transferDimOutA);
   // assign channel number
   _chIdOut[0] = 2;

   // set transfer dimenssion structure
   dmaUtils<dTypeOut>::dmaAutoIncSetupXferPropOut2D(_widthOutB, _heightOutB, _blockWidthOutB, _blockHeightOutB,
                                                    _inPitchB, _outPitchB, &transferDimOutB);
   // assign channel number
   _chIdOut[1] = 3;

   offsetA    = blockWidthA * blockHeightA;
   offsetB    = blockWidthB * blockHeightB;
   offsetOutA = blockWidthOutA * blockHeightOutA;
   offsetOutB = blockWidthOutB * blockHeightOutB;

   pingPongFlagInA  = 0;
   pingPongFlagInB  = 0;
   pingPongFlagOutA = 0;
   pingPongFlagOutB = 0;

   _numBytesInA  = heightA * _inPitchA;
   _numBytesInB  = heightB * _inPitchB;
   _numBytesOutA = heightOutA * _outPitchA;
   _numBytesOutB = heightOutB * _outPitchB;
}
//! [supernode example]

template <typename dTypeIn, typename dTypeOut> void I2dI2dToO2dO2d<dTypeIn, dTypeOut>::exec()
{

   uint32_t transferSize = DMAUTILSAUTOINC3D_SYNC_2D;

   // configure input channel
   uint32_t retVal = dmaUtils<dTypeIn>::configure_channel(
       _dmaUtilsContext, _chIdIn[0], _pTrMemCh, static_cast<uint8_t *>(static_cast<void *>(pInA)),
       static_cast<uint8_t *>(static_cast<void *>(pInBlockA)), transferSize, &transferDimInA);

   if (retVal != UDMA_SOK) {
      (void) printf("[Error] UDMA init failed!!\n");
   }

   retVal = dmaUtils<dTypeIn>::configure_channel(
       _dmaUtilsContext, _chIdIn[1], _pTrMemCh, static_cast<uint8_t *>(static_cast<void *>(pInB)),
       static_cast<uint8_t *>(static_cast<void *>(pInBlockB)), transferSize, &transferDimInB);

   if (retVal != UDMA_SOK) {
      (void) printf("[Error] UDMA init failed!!\n");
   }

   // configure output channel
   retVal = dmaUtils<dTypeOut>::configure_channel(
       _dmaUtilsContext, _chIdOut[0], _pTrMemCh, static_cast<uint8_t *>(static_cast<void *>(pOutBlockA)),
       static_cast<uint8_t *>(static_cast<void *>(pOutA)), transferSize, &transferDimOutA);

   if (retVal != UDMA_SOK) {
      (void) printf("[Error] UDMA init failed!!\n");
   }

   // configure output channel
   retVal = dmaUtils<dTypeOut>::configure_channel(
       _dmaUtilsContext, _chIdOut[1], _pTrMemCh, static_cast<uint8_t *>(static_cast<void *>(pOutBlockB)),
       static_cast<uint8_t *>(static_cast<void *>(pOutB)), transferSize, &transferDimOutB);

   if (retVal != UDMA_SOK) {
      (void) printf("[Error] UDMA init failed!!\n");
   }

   uint32_t blockIdx     = 0;
   uint32_t firstTrigger = 0;

   SetAddr_t addrIn;
   SetAddr_t addrOut;
   size_t    length = myOpVec->size();

   dmaUtils<float>::trigger(_dmaUtilsContext, _chIdIn, _numInChannels);

   // Wait for previous transfer of in
   dmaUtils<float>::wait(_dmaUtilsContext, _chIdIn, _numInChannels);
   while (1) {
#if !defined(HOST_EMULATION) && (defined(SOC_AM62DX) || defined(SOC_AM62AX))
      // Errata i2506 workaround disables L1D snoops, so DRU writes no longer invalidate L1D.
      // Drop stale L1D lines of the A and B input blocks about to be read. L1D is write-through.
      // CacheP_inv ignores the range on this SoC, so one full L1D invalidate covers both inputs.
      CacheP_invL1dAll();
#endif

      // Now trigger the output DMA transfer (if needed)
      if (firstTrigger != 0) {
         blockIdx = dmaUtils<float>::trigger(_dmaUtilsContext, _chIdOut, _numOutChannels);
      }
      if (blockIdx != 1) {
         dmaUtils<float>::trigger(_dmaUtilsContext, _chIdIn, _numInChannels);
      }
      //  Execute the kernel operation
      execute::graph(myOpVec);

      // Toggle the ping-pong flags to alternate between blocks
      pingPongFlagInA ^= 1;
      pingPongFlagInB ^= 1;
      pingPongFlagOutA ^= 1;
      pingPongFlagOutB ^= 1;

      //  Set addresses for the next blocks based on ping-pong flags
      addrIn.src[0] = static_cast<void *>(&pInBlockA[offsetA * pingPongFlagInA]); // NOLINT(MISRA.PTR.ARITH)

      addrIn.src[1] = static_cast<void *>(&pInBlockB[offsetB * pingPongFlagInB]); // NOLINT(MISRA.PTR.ARITH)

      addrOut.dst[0] = static_cast<void *>(&pOutBlockA[offsetOutA * pingPongFlagOutA]); // NOLINT(MISRA.PTR.ARITH)
      addrOut.dst[1] = static_cast<void *>(&pOutBlockB[offsetOutB * pingPongFlagOutB]); // NOLINT(MISRA.PTR.ARITH)

      (*myOpVec)[0]->setAddr(addrIn, kAddrModeIn);
      (*myOpVec)[length - 1]->setAddr(addrOut, kAddrModeOut);
      //  Wait for the next input DMA transfer (if necessary)
      if (blockIdx != 1) {
         dmaUtils<float>::wait(_dmaUtilsContext, _chIdIn, _numInChannels);
      }

      // Wait for the output DMA transfer to complete before continuing to the next iteration
      if (firstTrigger != 0) {
         dmaUtils<float>::wait(_dmaUtilsContext, _chIdOut, _numOutChannels);
      }
      else {
         firstTrigger = 1;
      }
      if (blockIdx == 1)
         break;
   }
   dmaUtils<float>::trigger(_dmaUtilsContext, _chIdOut, _numOutChannels);

   // Need to wait for last out transfer
   dmaUtils<float>::wait(_dmaUtilsContext, _chIdOut, _numOutChannels);

#if !defined(HOST_EMULATION)
   (void) CacheP_inv(pOutA, _numBytesOutA, CacheP_TYPE_ALL);
   (void) CacheP_inv(pOutB, _numBytesOutB, CacheP_TYPE_ALL);
#endif

   return;
}

} // namespace SuperNode
} // namespace TISP

// Explicit template instantiations (replacing macro to satisfy MISRA.DEFINE.NOPARS)
template class TISP::SuperNode::I2dI2dToO2dO2d<float, float>;
template class TISP::SuperNode::I2dI2dToO2dO2d<double, double>;
template class TISP::SuperNode::I2dI2dToO2dO2d<int8_t, int8_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<int16_t, int16_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<int32_t, int32_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<int64_t, int64_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<uint8_t, uint8_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<uint16_t, uint16_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<uint32_t, uint32_t>;
template class TISP::SuperNode::I2dI2dToO2dO2d<uint64_t, uint64_t>;
