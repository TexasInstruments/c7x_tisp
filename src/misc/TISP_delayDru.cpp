// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "../common/TISP_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_delayDru.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if !defined(HOST_EMULATION)
#include "../superNode/TISP_dmaUtils.hpp"
#include <kernel/dpl/CacheP.h>
#if defined(SOC_AM62DX) || defined(SOC_AM62AX)
#include <kernel/nortos/dpl/c75/CacheP_c75.h>
#endif
#endif

namespace TISP {

namespace misc {

// ─────────────────────────────────────────────────────────────────────────────
// File-scope helper: smallest power of two >= v (v >= 1). DRU circular
// addressing requires a power-of-two circular size (see DmaUtilsAutoInc3d_
// TransferCirc::circSize1 docs).
// ─────────────────────────────────────────────────────────────────────────────

static size_t nextPow2(size_t v)
{
   size_t p = 1U;
   while (p < v) {
      p <<= 1U;
   }
   return p;
}


// ─────────────────────────────────────────────────────────────────────────────
// ringBytes — static helper for callers to size pRingDdr.
// ─────────────────────────────────────────────────────────────────────────────

template <typename T> size_t DelayDru<T>::ringBytes(size_t frameSamples, uint32_t maxDelay, size_t numChannels)
{
   (void) numChannels; // per-channel size does not depend on numChannels
   const size_t ringSamplesPerCh = nextPow2(frameSamples + static_cast<size_t>(maxDelay));
   return ringSamplesPerCh * sizeof(T);
}

// ─────────────────────────────────────────────────────────────────────────────
// Constructor — borrows the chain's shared DMARuntime (its DmaUtils context and
// DRU channel 0); no channel is opened here. ALL one-time setup lives here: TR
// memory allocation AND the circular TransferProp templates (write-in, read-out).
// None of this is recomputed in exec() -- only the moving src/dst pointers are
// refreshed there, per frame.
// ─────────────────────────────────────────────────────────────────────────────

template <typename T>
DelayDru<T>::DelayDru(const TISP_BufDescList *pInputs,
                      const TISP_BufDescList *pOutputs,
                      const TISP_BufDescList *pStates,
                      const DelayDruConfig   *pConfig,
                      const char             *nodeName,
                      uint32_t                nodeId,
                      ErrorCtxt              &errorCtx)
    : _in{}, _out{}, _ring{}, _frameSamples(0), _numChannels(0), _maxDelay(0),
      _uniformDelay(false), _ringSamplesPerCh(0), _ringMask(0), _ringBytesPerCh(0), _writeOff(0), _frameBytes(0), _frameBytesTotal(0)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("DelayDru constructor", "config pointer pConfig is null");
   }
   else if (pConfig->pDelaySamples == nullptr) {
      errorCtx.setNullPointerError("DelayDru constructor", "delay size pointer pConfig->pDelaySamples is null");
   }
#if !defined(HOST_EMULATION)
   else if (pConfig->pDmaRuntime == nullptr) {
      errorCtx.setNullPointerError("DelayDru constructor", "DMA runtime pConfig->pDmaRuntime is null");
   }
   else if (!pConfig->pDmaRuntime->isReady()) {
      errorCtx.setLibraryError("DelayDru constructor", "DMARuntime init failed", 0);
   }
#endif
   else {
      /* Nothing to do here */
   }

   size_t frameSamples = 0U;
   size_t numChannels  = 0U;

   // Buffer checks (skipped once an error is set): one input, one output, and one ring
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "DelayDru constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "DelayDru constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 1U, 1U, "DelayDru constructor (states)", errorCtx)) {
      const TISP_BufDesc2D &in    = pInputs->pDesc[0];
      const TISP_BufDesc2D &out   = pOutputs->pDesc[0];
      const TISP_BufDesc2D &state = pStates->pDesc[0];

      frameSamples = in.width;
      numChannels  = in.height;

      if ((in.isInterleave != 0U) || (out.isInterleave != 0U)) {
         errorCtx.setInvalidParameterError("DelayDru constructor", "input and output must be non-interleaved");
      }
      else if ((out.width != in.width) || (out.height != in.height)) {
         errorCtx.setInvalidParameterError("DelayDru constructor", "input and output width and height must match");
      }
      else if ((in.pitchBytes != (in.width * sizeof(T))) || (out.pitchBytes != (out.width * sizeof(T)))) {
         errorCtx.setInvalidParameterError("DelayDru constructor", "input and output rows must be packed");
      }
      else if (state.height < numChannels) {
         errorCtx.setInvalidParameterError("DelayDru constructor", "ring state must have one row per channel");
      }
      else {
         /* Nothing to do here */
      }

      if (errorCtx.isSuccess()) {
         _in           = in;
         _out          = out;
         _ring         = state;
         _frameSamples = frameSamples;
         _numChannels  = numChannels;

         // All-equal delays share one read offset, so exec() can read every channel with a single
         // SYNC_2D TR. With one channel the per-channel TR is already a single transfer.
         bool allEqual = true;
         for (size_t ch = 0; ch < numChannels; ch++) {
            if (pConfig->pDelaySamples[ch] > _maxDelay) { // NOLINT(MISRA.PTR.ARITH)
               _maxDelay = pConfig->pDelaySamples[ch];    // NOLINT(MISRA.PTR.ARITH)
            }
            if (pConfig->pDelaySamples[ch] != pConfig->pDelaySamples[0]) { // NOLINT(MISRA.PTR.ARITH)
               allEqual = false;
            }
         }
         _uniformDelay = (numChannels > 1U) && allEqual;
         _pExec        = _uniformDelay ? &DelayDru::execUniform : &DelayDru::execPerChannel;
         if (state.pitchBytes != ringBytes(frameSamples, _maxDelay, numChannels)) {
            errorCtx.setInvalidParameterError("DelayDru constructor",
                                              "ring state pitchBytes must equal ringBytes(frameSamples, maxDelay)");
         }
      }
   }

   // Only proceed with initialization if all validation checks passed
   if (errorCtx.isSuccess()) {
      _delaySamples = std::make_unique<uint32_t[]>(numChannels);
      for (size_t ch = 0; ch < numChannels; ch++) {
         _delaySamples[ch] = pConfig->pDelaySamples[ch]; // NOLINT(MISRA.PTR.ARITH)
      }

      _ringSamplesPerCh = nextPow2(frameSamples + static_cast<size_t>(_maxDelay));
      _ringMask         = _ringSamplesPerCh - 1U; // power of two, so '& _ringMask' == '% _ringSamplesPerCh' (no remull call)
      _ringBytesPerCh   = _ringSamplesPerCh * sizeof(T);
      _frameBytes       = frameSamples * sizeof(T);
      _frameBytesTotal  = numChannels * _frameBytes;

      // Per-channel ring base offset (in samples) -- fixed once ring sizing/numChannels
      // are known, so exec() never recomputes c * _ringSamplesPerCh.
      _chRingSampOff = std::make_unique<size_t[]>(numChannels);
      for (size_t c = 0; c < numChannels; c++) {
         _chRingSampOff[c] = c * _ringSamplesPerCh;
      }

      // Initialize _params with the node parameters.
      // Mirrors DelayNChannel's "width=,height=,widthD=,heightD=" schema so a host
      // GUI that queried a delay_n_channel node (and now sees it DRU-offloaded)
      // continues to parse the same keys. width/height describe the per-frame I/O
      // buffer; widthD/heightD describe the delay (ring) buffer.
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,widthD=%zu,heightD=%zu",
                      frameSamples, numChannels, _ringSamplesPerCh, numChannels);

      // The DDR ring is internal/owned state, not exposed via getInputAddr()/getOutputAddr(),
      // so only the primary frame buffer pIn/pOut is represented here.
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

#if !defined(HOST_EMULATION)
      // Shared channel: the runtime opened its DRU channel(s) once for the whole chain. This node
      // borrows the runtime's DmaUtils context and submits on channel 0, exactly as DMAXfer<1> does.
      // TRs are built directly against the raw DmaUtilsAutoInc3d_* API (below) — NOT via
      // dmaUtils<T>::configure_channel(), which hardcodes circSize1=0 / addrMode=LINEAR
      // and therefore cannot express circular addressing.
      _chId = 0;
      _pCtx = pConfig->pDmaRuntime->context();

      _pTrMem     = AlignedBuffer(static_cast<uint8_t *>(memalign(128, DmaUtilsAutoInc3d_getTrMemReq(1))));
      _pTrMemRead = AlignedBuffer(static_cast<uint8_t *>(memalign(128, DmaUtilsAutoInc3d_getTrMemReq(1))));
      if (_pCtx == nullptr || _pTrMem == nullptr || _pTrMemRead == nullptr) {
         errorCtx.setLibraryError("DelayDru constructor", "DMA context or memalign of TR memory failed", 0);
      }

      // Fixed TR-prepare params — channel/trMem/trMemSize/numTRs never change.
      _trPrep.channelId = _chId;
      _trPrep.numTRs    = 1;
      _trPrep.trMem     = _pTrMem.get();
      _trPrep.trMemSize = DmaUtilsAutoInc3d_getTrMemReq(1);

      // ---- Write-in: one SYNC_2D per frame — icnt0=frameBytes, icnt1=numChannels.
      // Mirrors PoC App_setupWriteTr: NO burst tiling. A tiled (bulk+tail) plan is
      // unsafe under CIRC1 because the tail's dstPtr can be pushed past a channel-ring
      // boundary (writeByteOff + bulkBytes >= ringBytesPerCh), so the DRU's
      // (addr & ~(circSize1-1)) wrap base lands in the NEXT channel's ring and corrupts
      // it. With icnt0=frameBytes the only moving pointer is ring+writeByteOff and the
      // channel stride ddim1=ringBytesPerCh is an exact multiple of circSize1, so every
      // channel's wrap base stays within its own ring for any writeOff.
      {
         std::memset(&_tpWriteInBulk, 0, sizeof(_tpWriteInBulk));
         _tpWriteInBulk.syncType = DMAUTILSAUTOINC3D_SYNC_2D; // 2 active dims: icnt0,icnt1
         _tpWriteInBulk.dmaDfmt  = DMAUTILSAUTOINC3D_DFMT_NONE;

         _tpWriteInBulk.circProp.circDir       = DMAUTILSAUTOINC3D_CIRCDIR_DST;
         _tpWriteInBulk.circProp.circSize1     = static_cast<uint64_t>(_ringBytesPerCh);
         _tpWriteInBulk.circProp.circSize2     = 0;
         _tpWriteInBulk.circProp.addrModeIcnt0 = DMAUTILSAUTOINC3D_ADDR_CIRC1;
         _tpWriteInBulk.circProp.addrModeIcnt1 = DMAUTILSAUTOINC3D_ADDR_LINEAR;
         _tpWriteInBulk.circProp.addrModeIcnt2 = DMAUTILSAUTOINC3D_ADDR_LINEAR;
         _tpWriteInBulk.circProp.addrModeIcnt3 = DMAUTILSAUTOINC3D_ADDR_LINEAR;

         _tpWriteInBulk.transferDim.sicnt0 = static_cast<uint16_t>(_frameBytes);
         _tpWriteInBulk.transferDim.sicnt1 = static_cast<uint16_t>(numChannels);
         _tpWriteInBulk.transferDim.sicnt2 = 1U;
         _tpWriteInBulk.transferDim.sicnt3 = 1U;
         _tpWriteInBulk.transferDim.sdim1  = static_cast<int32_t>(_frameBytes);      // channel stride on src (planar, contiguous)
         _tpWriteInBulk.transferDim.sdim2  = 0;
         _tpWriteInBulk.transferDim.sdim3  = 0;

         _tpWriteInBulk.transferDim.dicnt0 = static_cast<uint16_t>(_frameBytes);
         _tpWriteInBulk.transferDim.dicnt1 = static_cast<uint16_t>(numChannels);
         _tpWriteInBulk.transferDim.dicnt2 = 1U;
         _tpWriteInBulk.transferDim.dicnt3 = 1U;
         _tpWriteInBulk.transferDim.ddim1  = static_cast<int32_t>(_ringBytesPerCh);  // channel stride on dst (ring blocks)
         _tpWriteInBulk.transferDim.ddim2  = 0;
         _tpWriteInBulk.transferDim.ddim3  = 0;

         std::memset(&_tpWriteInTail, 0, sizeof(_tpWriteInTail)); // unused; sicnt0==0 skips it in exec()
      }

      // ---- Read-out, icnt0=frameBytes, no tiling. Same rationale as write-in: no bulk+tail
      // split, so the CIRC1 wrap base stays within the target channel's ring even when
      // readByteOff sits near the ring end.
      //  - Per-channel delays (mirrors PoC App_setupReadTrCh): one SYNC_1D per channel per
      //    frame. Channel-agnostic (only ioPointers differ per channel), so this single
      //    template is reused for every channel, every frame.
      //  - Uniform delay: every channel reads at the same readOff, so one SYNC_2D (icnt1 =
      //    numChannels) reads them all, mirroring the write-in. The channel stride on the
      //    source is ringBytesPerCh, an exact multiple of circSize1, so each channel's wrap
      //    base stays within its own ring for any readOff.
      {
         std::memset(&_tpReadOutBulk, 0, sizeof(_tpReadOutBulk));
         _tpReadOutBulk.syncType = _uniformDelay ? DMAUTILSAUTOINC3D_SYNC_2D  // icnt0,icnt1
                                                 : DMAUTILSAUTOINC3D_SYNC_1D; // icnt0
         _tpReadOutBulk.dmaDfmt  = DMAUTILSAUTOINC3D_DFMT_NONE;

         _tpReadOutBulk.circProp.circDir       = DMAUTILSAUTOINC3D_CIRCDIR_SRC;
         _tpReadOutBulk.circProp.circSize1     = static_cast<uint64_t>(_ringBytesPerCh);
         _tpReadOutBulk.circProp.circSize2     = 0;
         _tpReadOutBulk.circProp.addrModeIcnt0 = DMAUTILSAUTOINC3D_ADDR_CIRC1;
         _tpReadOutBulk.circProp.addrModeIcnt1 = DMAUTILSAUTOINC3D_ADDR_LINEAR;
         _tpReadOutBulk.circProp.addrModeIcnt2 = DMAUTILSAUTOINC3D_ADDR_LINEAR;
         _tpReadOutBulk.circProp.addrModeIcnt3 = DMAUTILSAUTOINC3D_ADDR_LINEAR;

         const uint16_t readChannels = _uniformDelay ? static_cast<uint16_t>(numChannels) : 1U;

         _tpReadOutBulk.transferDim.sicnt0 = static_cast<uint16_t>(_frameBytes);
         _tpReadOutBulk.transferDim.sicnt1 = readChannels;
         _tpReadOutBulk.transferDim.sicnt2 = 1U;
         _tpReadOutBulk.transferDim.sicnt3 = 1U;
         _tpReadOutBulk.transferDim.sdim1  = _uniformDelay ? static_cast<int32_t>(_ringBytesPerCh) : 0; // channel stride on src (ring blocks)
         _tpReadOutBulk.transferDim.sdim2  = 0;
         _tpReadOutBulk.transferDim.sdim3  = 0;

         _tpReadOutBulk.transferDim.dicnt0 = static_cast<uint16_t>(_frameBytes);
         _tpReadOutBulk.transferDim.dicnt1 = readChannels;
         _tpReadOutBulk.transferDim.dicnt2 = 1U;
         _tpReadOutBulk.transferDim.dicnt3 = 1U;
         _tpReadOutBulk.transferDim.ddim1  = _uniformDelay ? static_cast<int32_t>(_frameBytes) : 0;    // channel stride on dst (planar, contiguous)
         _tpReadOutBulk.transferDim.ddim2  = 0;
         _tpReadOutBulk.transferDim.ddim3  = 0;

         std::memset(&_tpReadOutTail, 0, sizeof(_tpReadOutTail)); // unused; sicnt0==0 skips it in exec()
      }

      // ---- Build each TR ONCE. prepareTr parses the TransferProp (flags, circular
      // props, icnt/dim) into a CSL_UdmapTR; none of that changes frame-to-frame.
      // exec() patches only tr->addr/tr->daddr (via runPreparedTr) and resubmits, so
      // the per-frame prepareTr cost is removed while staying in direct-TR mode.
      // ioPointers here are placeholders (_ring.pBuf is a valid non-null address);
      // they are overwritten every frame before the TR is triggered.
      if (errorCtx.isSuccess()) {
         _tpWriteInBulk.ioPointers.srcPtr = static_cast<uint8_t *>(_ring.pBuf);
         _tpWriteInBulk.ioPointers.dstPtr = static_cast<uint8_t *>(_ring.pBuf);
         _trPrep.trMem = _pTrMem.get();
         if (DmaUtilsAutoInc3d_prepareTr(&_trPrep, &_tpWriteInBulk) != UDMA_SOK) {
            errorCtx.setLibraryError("DelayDru constructor", "prepareTr (write-in) failed", 0);
         }

         _tpReadOutBulk.ioPointers.srcPtr = static_cast<uint8_t *>(_ring.pBuf);
         _tpReadOutBulk.ioPointers.dstPtr = static_cast<uint8_t *>(_ring.pBuf);
         _trPrep.trMem = _pTrMemRead.get();
         if (errorCtx.isSuccess() &&
             DmaUtilsAutoInc3d_prepareTr(&_trPrep, &_tpReadOutBulk) != UDMA_SOK) {
            errorCtx.setLibraryError("DelayDru constructor", "prepareTr (read-out) failed", 0);
         }
      }
#endif

      cleanInternalBuffers(); // zero the ring, reset _writeOff
   }
}

template <typename T> void *DelayDru<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *DelayDru<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t DelayDru<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t DelayDru<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void DelayDru<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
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

#if !defined(HOST_EMULATION)
// ─────────────────────────────────────────────────────────────────────────────
// runPreparedTr — submit a TR that was already built once in the constructor.
// Only the source/destination addresses move frame-to-frame, so patch them in
// place — exactly what prepareTr's setupTr does (tr->addr = src, tr->daddr =
// dst) for a non-compressed transfer — then configure/trigger/wait/deconfigure.
// This keeps the low-latency direct-TR path (single-TR atomic submit) and lifts
// the structural prepareTr re-parse out of the per-frame hot loop.
// ─────────────────────────────────────────────────────────────────────────────

template <typename T> void DelayDru<T>::runPreparedTr(uint8_t *trMem, const void *src, void *dst) noexcept
{
   CSL_UdmapTR *tr = reinterpret_cast<CSL_UdmapTR *>(trMem);
   tr->addr  = reinterpret_cast<uintptr_t>(src);
   tr->daddr = reinterpret_cast<uintptr_t>(dst);

   int32_t rv = DmaUtilsAutoInc3d_configure(_pCtx, _chId, trMem, 1);
   if (rv != UDMA_SOK) {
      (void) printf("[Error] DelayDru: configure failed (%d)\n", rv);
      return;
   }
   (void) DmaUtilsAutoInc3d_trigger(_pCtx, _chId);
   DmaUtilsAutoInc3d_wait(_pCtx, _chId);
   (void) DmaUtilsAutoInc3d_deconfigure(_pCtx, _chId, trMem, 1);
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
// exec — one frame. The pipeline (execUniform or execPerChannel) was selected once
// in the constructor from the delay values, so there is no per-frame branching on
// the delay layout. Both run: write-in (circular DST), read-out (circular SRC),
// then advance the ring write offset. Only the moving pointers (and the
// writeOff/readOff they depend on) are computed per frame — all descriptor
// structure was built once in the constructor.
// ─────────────────────────────────────────────────────────────────────────────

template <typename T> void DelayDru<T>::exec() noexcept { (this->*_pExec)(); }

// ─────────────────────────────────────────────────────────────────────────────
// execUniform — equal delay on every channel: all channels share one readOff, so
// the read-out is a single SYNC_2D TR (src stride ringBytesPerCh, dst stride
// frameBytes), mirroring the write-in.
// ─────────────────────────────────────────────────────────────────────────────

template <typename T> void DelayDru<T>::execUniform() noexcept
{
   const size_t readOff = (_writeOff + _ringSamplesPerCh - _delaySamples[0]) & _ringMask;

#if !defined(HOST_EMULATION)
   // The DRU reads/writes _in/_out (L2SRAM) directly and the ring is non-cacheable DDR.
   // _in needs no maintenance (L1D is write-through on AM62A/D); _out is invalidated after
   // read-out on AM62A/D, where the errata i2506 workaround disables L1D snoops.
   uint8_t *pInBytes   = static_cast<uint8_t *>(_in.pBuf);
   uint8_t *pOutBytes  = static_cast<uint8_t *>(_out.pBuf);
   uint8_t *pRingBytes = static_cast<uint8_t *>(_ring.pBuf);

   // ---- Write-in first: single SYNC_2D TR, all channels. Must precede read-out so delays
   // shorter than a frame read the current frame's samples; ring >= frame + maxDelay
   // guarantees it never overwrites samples still to be read. ----
   runPreparedTr(_pTrMem.get(), pInBytes, pRingBytes + (_writeOff * sizeof(T)));

   // ---- Read-out: single SYNC_2D TR, all channels. ----
   runPreparedTr(_pTrMemRead.get(), pRingBytes + (readOff * sizeof(T)), pOutBytes);

#if defined(SOC_AM62DX) || defined(SOC_AM62AX)
   // Snoops are off (errata i2506): drop stale L1D lines (global invalidate) before the next node reads _out.
   CacheP_invL1dAll();
#endif
#else
   // HOST_EMULATION: CPU ring model — same math as the PoC's App_delayReference,
   // running directly on the caller-allocated pRingDdr heap buffer. _chRingSampOff[c]
   // (precomputed in the ctor) gives each channel's ring base in samples.
   T *ring = static_cast<T *>(_ring.pBuf);
   for (size_t c = 0; c < _numChannels; c++) {
      T       *chRing = ring + _chRingSampOff[c];
      const T *chIn   = static_cast<const T *>(_in.pBuf) + (c * _frameSamples);
      T       *chOut  = static_cast<T *>(_out.pBuf) + (c * _frameSamples);

      for (size_t n = 0; n < _frameSamples; n++) {
         chRing[(_writeOff + n) & _ringMask] = chIn[n];
      }
      for (size_t n = 0; n < _frameSamples; n++) {
         chOut[n] = chRing[(readOff + n) & _ringMask];
      }
   }
#endif

   _writeOff = (_writeOff + _frameSamples) & _ringMask;
}

// ─────────────────────────────────────────────────────────────────────────────
// execPerChannel — per-channel delays: each channel has its own readOff, so the
// read-out is one SYNC_1D TR per channel.
// ─────────────────────────────────────────────────────────────────────────────

template <typename T> void DelayDru<T>::execPerChannel() noexcept
{
#if !defined(HOST_EMULATION)
   // Cache notes as in execUniform().
   uint8_t *pInBytes   = static_cast<uint8_t *>(_in.pBuf);
   uint8_t *pOutBytes  = static_cast<uint8_t *>(_out.pBuf);
   uint8_t *pRingBytes = static_cast<uint8_t *>(_ring.pBuf);

   // ---- Write-in first: single SYNC_2D TR, all channels (ordering rationale as in execUniform()). ----
   runPreparedTr(_pTrMem.get(), pInBytes, pRingBytes + (_writeOff * sizeof(T)));

   // ---- Read-out: one SYNC_1D TR per channel, only pointers move per frame. ----
   for (size_t c = 0; c < _numChannels; c++) {
      const size_t readOff     = (_writeOff + _ringSamplesPerCh - _delaySamples[c]) & _ringMask;
      const size_t readByteOff = readOff * sizeof(T);
      uint8_t     *ringBase    = pRingBytes + (_chRingSampOff[c] * sizeof(T)) + readByteOff;
      uint8_t     *outBase     = pOutBytes + (c * _frameBytes);

      runPreparedTr(_pTrMemRead.get(), ringBase, outBase);
   }

#if defined(SOC_AM62DX) || defined(SOC_AM62AX)
   // Snoops are off (errata i2506): drop stale L1D lines (global invalidate) before the next node reads _out.
   CacheP_invL1dAll();
#endif
#else
   // HOST_EMULATION: CPU ring model, per-channel readOff (see execUniform()).
   T *ring = static_cast<T *>(_ring.pBuf);
   for (size_t c = 0; c < _numChannels; c++) {
      T           *chRing  = ring + _chRingSampOff[c];
      const T     *chIn    = static_cast<const T *>(_in.pBuf) + (c * _frameSamples);
      T           *chOut   = static_cast<T *>(_out.pBuf) + (c * _frameSamples);
      const size_t readOff = (_writeOff + _ringSamplesPerCh - _delaySamples[c]) & _ringMask;

      for (size_t n = 0; n < _frameSamples; n++) {
         chRing[(_writeOff + n) & _ringMask] = chIn[n];
      }
      for (size_t n = 0; n < _frameSamples; n++) {
         chOut[n] = chRing[(readOff + n) & _ringMask];
      }
   }
#endif

   _writeOff = (_writeOff + _frameSamples) & _ringMask;
}

template <typename T> void DelayDru<T>::cleanInternalBuffers() noexcept
{
   if (_ring.pBuf != nullptr) {
      const size_t totalRingBytes = _numChannels * _ringBytesPerCh;
      std::memset(_ring.pBuf, 0, totalRingBytes);
#if !defined(HOST_EMULATION)
      // Ring is non-cacheable DDR (memset already lands directly in DDR); the
      // writeback-invalidate here is a safety guard in case the caller placed
      // pRingDdr in cacheable memory.
      CacheP_wbInv(_ring.pBuf, static_cast<int32_t>(totalRingBytes), CacheP_TYPE_ALL);
#endif
   }
   _writeOff = 0;
}

template <typename T> DelayDru<T>::~DelayDru()
{
   // The shared channel belongs to the DMARuntime, which closes it; nothing to release here.
   // _pTrMem/_pTrMemRead (AlignedBuffer), _delaySamples and _chRingSampOff (unique_ptr)
   // release automatically.
}

// ─────────────────────────────────────────────────────────────────────────────
// Explicit instantiations
// ─────────────────────────────────────────────────────────────────────────────

template class DelayDru<float>;
template class DelayDru<double>;

} // namespace misc

} // namespace TISP
