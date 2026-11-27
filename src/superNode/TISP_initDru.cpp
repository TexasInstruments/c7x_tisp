// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <TISP_initDru.hpp>

#include "drivers/dmautils/src/dmautils_autoincrement_3d_priv.h"
#include <drivers/dmautils/dmautils.h>
#include <drivers/hw_include/csl_clec.h>
#include <drivers/hw_include/cslr_soc.h>
#include <drivers/sciclient.h>
#include <drivers/udma.h>
#include <kernel/dpl/CacheP.h>
#include <kernel/dpl/DebugP.h>
#include <kernel/dpl/HwiP.h>
#include <kernel/dpl/SystemP.h>
#include <kernel/nortos/dpl/c75/csl_clec.h>

#define DRU_LOCAL_EVENT_START_DEFAULT (128U) /* Default for AM62A/AM62D/AM275X ref: clec spec */
#define DRU_NUM_OF_CHANNELS (16U)
#define APP_DMAUTILS_L2SRAM_SIZE (64 * 1024)
#define APP_DMAUTILS_ALIGN_CEIL(VAL, ALIGN) ((((VAL) + ((ALIGN) -1U)) / (ALIGN)) * (ALIGN))
#define APP_DMAUTILS_TESTAUTOINC_MAX_NUM_TR (32)
#define APP_DMAUTILS_ALIGN_SIZE (128U)

#if !defined(HOST_EMULATION) && __C7X_VEC_SIZE_BITS__ == 512
/*Configure CLEC*/
void TISP::appC7xClecInitDru(void)
{
   CSL_ClecEventConfig cfgClec;
   CSL_CLEC_EVTRegs   *clecBaseAddr =
       reinterpret_cast<CSL_CLEC_EVTRegs *>(CSL_COMPUTE_CLUSTER0_CLEC_REGS_BASE); // NOLINT(MISRA.CAST.INT_TO_PTR)
   uint32_t i               = 0;
   uint32_t dru_input_start = 192;
#if defined(SOC_J784S4)
   dru_input_start = DRU_LOCAL_EVENT_START_J784S4;
#else
   dru_input_start = DRU_LOCAL_EVENT_START_DEFAULT;
#endif
   uint32_t dru_input_num = 16;

   /*Only configuring 16 channels*/
   for (i = dru_input_start; i < (dru_input_start + dru_input_num); i++) {
      /* Configure CLEC */
      cfgClec.secureClaimEnable = FALSE;
      cfgClec.evtSendEnable     = TRUE;

      /* cfgClec.rtMap value is different for each C7x */
      cfgClec.rtMap = CSL_CLEC_RTMAP_CPU_4;

      cfgClec.extEvtNum = 0;
      cfgClec.c7xEvtNum = (i - dru_input_start) + UDMA_C7X_CORE_INTR_OFFSET;
      CSL_clecConfigEvent(clecBaseAddr, i, &cfgClec);
   }

   return;
}

int32_t TISP::test_sciclientDmscGetVersion(char *version_str, uint32_t version_str_size)
{
   int32_t retVal = 0;

   struct tisci_msg_version_req  request;
   const Sciclient_ReqPrm_t      reqPrm = {TISCI_MSG_VERSION, TISCI_MSG_FLAG_AOP,
                                           static_cast<uint8_t *>(static_cast<void *>(&request)), sizeof(request),
                                           SCICLIENT_SERVICE_WAIT_FOREVER};
   struct tisci_msg_version_resp response;
   Sciclient_RespPrm_t respPrm = {0, static_cast<uint8_t *>(static_cast<void *>(&response)), sizeof(response)};

   retVal = Sciclient_service(&reqPrm, &respPrm);
   if (0 == retVal) {
      if (respPrm.flags == TISCI_MSG_FLAG_ACK) {
         if (version_str == nullptr) {
            (void) printf("SCICLIENT: DMSC FW version [%s]\n", static_cast<char *>(static_cast<void *>(response.str)));
            (void) printf("SCICLIENT: DMSC FW revision 0x%x  \n", response.version);
            (void) printf("SCICLIENT: DMSC FW ABI revision %d.%d\n", response.abi_major, response.abi_minor);
         }
         else {
            (void) snprintf(version_str, version_str_size, "version %s, revision 0x%x, ABI %d.%d",
                            static_cast<char *>(static_cast<void *>(response.str)), response.version,
                            response.abi_major, response.abi_minor);
         }
      }
      else {
         retVal = -1;
      }
   }
   if (retVal != 0) {
      (void) printf("SCICLIENT: ERROR: DMSC Firmware Get Version failed !!!\n");
   }

   return retVal;
}

#endif

#if !defined(HOST_EMULATION)
namespace {
// Owns the HwiP pool slot for each DRU channel, so it must stay alive for the program lifetime.
HwiP_Object gDruHwiObj[DRU_NUM_OF_CHANNELS];

// The CLEC event index below is used to index clecBaseAddr->CFG[], so the whole DRU range must fit.
static_assert((DRU_LOCAL_EVENT_START_DEFAULT + DRU_NUM_OF_CHANNELS) <= CSL_CLEC_MAX_EVT_IN,
              "DRU CLEC event range exceeds the number of CLEC input events");
// Set once a channel holds its HwiP slot, so a retry after a failure skips it instead of leaking the slot.
bool gDruChReady[DRU_NUM_OF_CHANNELS] = {};

// Never runs, the interrupt stays disabled. HwiP_construct requires a non-NULL callback.
void druEvtCallback(void *args)
{
   (void) args;
}
} // namespace

// MISRA Deviation: MISRA.NS.GLOBAL (Required – MISRA C++ 2023 Rule 6.3)
// Justification: App_dmautilsClecInitDru is a public DMA utility API declared in
// TISP_initDru.hpp without namespace qualification. It is called directly by
// application-level initialisation code in the TI SDK ecosystem, which places DMA
// utility init functions at global scope by convention. Wrapping it in the TISP
// namespace would break backward compatibility with external callers that follow the
// TI SDK initialisation framework.
int32_t App_dmautilsClecInitDru(void)
{
   CSL_CLEC_EVTRegs *clecBaseAddr;
   uint32_t          clusterId;
   int32_t           retVal = SystemP_SUCCESS;

   clusterId = CSL_clecGetC7xClusterId();

   // MISRA Deviation: AUTOSAR.CAST.REINTERPRET (Required – AUTOSAR C++14 A5-2-4)
   // Justification: CSL_C7X256V0_CLEC_BASE / CSL_C7X256V1_CLEC_BASE are integer
   // constants representing hardware MMIO register base addresses defined by the
   // TI CSL C SDK. Accessing MMIO registers requires converting an integer address
   // to a pointer; static_cast cannot perform integer-to-pointer conversion in C++,
   // so reinterpret_cast is the only valid mechanism. This is a one-time init call
   // executed before any real-time pipeline starts — no runtime aliasing or
   // undefined-behaviour concerns apply. This is the canonical pattern at the
   // C++ / C SDK hardware abstraction boundary.
   if (clusterId == CSL_C75_CPU_CLUSTER_NUM_C75_1) {
      clecBaseAddr = reinterpret_cast<CSL_CLEC_EVTRegs *>(CSL_C7X256V0_CLEC_BASE); // NOLINT(MISRA.CAST.INT_TO_PTR)
   }
#if (CSL_C7X256V_MAIN_CNT == 2U)
   else if (clusterId == CSL_C75_CPU_CLUSTER_NUM_C75_2) {
      clecBaseAddr = reinterpret_cast<CSL_CLEC_EVTRegs *>(CSL_C7X256V1_CLEC_BASE); // NOLINT(MISRA.CAST.INT_TO_PTR)
   }
#endif
   else {
      clecBaseAddr = nullptr;
   }

   if (clecBaseAddr == nullptr) {
      (void) printf("[Error] App_dmautilsClecInitDru: unknown C7x cluster id %u\n",
                    static_cast<unsigned int>(clusterId));
      retVal = SystemP_FAILURE;
   }
   else {
      // C7x event numbers are taken from the DPL HwiP pool (HwiP_construct -> HwiP_configClec)
      // instead of the fixed 32 + ch. Fixed numbers collide with whatever the application's
      // drivers registered (e.g. UART on 23, McASP 39..48, UDMA 52..61 on AM62D), and a
      // colliding driver ISR clears the EFR bit that DmaUtils polls. DmaUtils reads the
      // allocated number back from the CLEC.
      // createGraph() calls this on every graph creation; channels that already hold a pool
      // slot are skipped, so repeated calls are cheap and only failed channels are retried.
      for (uint32_t ch = 0U; ch < DRU_NUM_OF_CHANNELS; ch++) {
         if (gDruChReady[ch]) {
            continue;
         }

         const uint32_t evt = DRU_LOCAL_EVENT_START_DEFAULT + ch;

         /* Keep the trigger mode (level/pulse) the CLEC input currently has */
         uint32_t       regVal  = CSL_REG32_RD(&clecBaseAddr->CFG[evt].MRR);
         const uint32_t isLevel = CSL_REG32_FEXT(&regVal, CLEC_EVT_CFG_MRR_IS_LVL);

         HwiP_Params prm;
         HwiP_Params_init(&prm);
         prm.intNum   = 0U; // no preference, pool hands out the lowest free number
         prm.eventId  = static_cast<uint16_t>(evt);
         prm.isPulse  = (isLevel != 0U) ? 0U : 1U;
         prm.callback = &druEvtCallback;
         prm.args     = nullptr;

         // Needs an MCU+ SDK whose HwiP_construct takes the number from the CLEC pool and writes it
         // back to prm.intNum (and returns failure when the pool is empty). On an SDK that does not,
         // prm.intNum stays 0, so the disable/clear below would hit interrupt 0 and leave the
         // allocated one enabled.
         if (HwiP_construct(&gDruHwiObj[ch], &prm) == SystemP_SUCCESS) {
            // DmaUtilsAutoInc3d_wait polls __EFR for this bit, so the interrupt must stay
            // disabled or the CPU would consume the bit and the wait would spin forever.
            (void) HwiP_disableInt(prm.intNum);
            HwiP_clearInt(prm.intNum);
            gDruChReady[ch] = true;
         }
         else {
            // No fixed-number fallback: it is the scheme that collides with driver ISRs and
            // makes DmaUtilsAutoInc3d_wait spin forever. Leave the channel unconfigured and
            // report it, the caller must not start DMA on it.
            (void) printf("[Error] App_dmautilsClecInitDru: no free C7x interrupt for DRU ch %u (CLEC event %u)\n",
                          static_cast<unsigned int>(ch), static_cast<unsigned int>(evt));
            retVal = SystemP_FAILURE;
         }
      }
   }

   return retVal;
}
#endif // !defined(HOST_EMULATION)
