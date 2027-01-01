/**
 * @file    CddShm.c
 * @brief   I-PDU transport over the shared memory channel.
 */
#include "CddShm.h"
#include "CddShm_Cfg.h"
#include "PduR_CddShm.h"
#include "SchM_CddShm.h"
#include "Det.h"

#if (CDDSHM_DEV_ERROR_DETECT == STD_ON)
#define CDDSHM_DET_REPORT(api, err) (void)Det_ReportError(CDDSHM_MODULE_ID, CDDSHM_INSTANCE_ID, (api), (err))
#else
#define CDDSHM_DET_REPORT(api, err)
#endif

#define CDDSHM_ARRAY_SIZE(n)        (((n) > 0u) ? (n) : 1u)

static const CddShm_ConfigType* CddShm_ConfigPtr = NULL_PTR;
static ShmChannel_Type          CddShm_Channel;
static boolean                  CddShm_TxPending[CDDSHM_ARRAY_SIZE(CDDSHM_MAX_TX_PDUS)];
static boolean                  CddShm_RxBusy;

/* Delivers up to `budget` received frames to the PduR. */
/* Hands one received frame to the PDU router. */
static void CddShm_Deliver(const CddShm_ConfigType* cfg, uint16 wireId, uint16 length)
{
    boolean found = FALSE;
    uint16  i;

    for (i = 0u; (i < cfg->numRxPdus) && (found == FALSE); i++) {
        if (cfg->rxPdus[i].wireId == wireId) {
            PduInfoType info;

            info.SduDataPtr  = cfg->rxBuffer;
            info.MetaDataPtr = NULL_PTR;
            info.SduLength   = (PduLengthType)length;
            PduR_CddShmRxIndication(cfg->rxPdus[i].upperPduId, &info);
            found = TRUE;
        }
    }
    if (found == FALSE) {
        (void)Det_ReportRuntimeError(CDDSHM_MODULE_ID, CDDSHM_INSTANCE_ID, CDDSHM_SID_MAIN_FUNCTION,
                                     CDDSHM_E_UNKNOWN_FRAME);
    }
}

static void CddShm_ProcessRx(uint8 budget)
{
    const CddShm_ConfigType* cfg = CddShm_ConfigPtr;
    boolean                  mayRun;
    boolean                  more    = TRUE;
    uint8                    handled = 0u;

    /* The receive side of the ring has exactly one consumer: keep the interrupt
     * entry and the main function from running it concurrently.                */
    SchM_Enter_CddShm_CDDSHM_EXCLUSIVE_AREA_0();
    mayRun = (boolean)(CddShm_RxBusy == FALSE);
    if (mayRun == TRUE) {
        CddShm_RxBusy = TRUE;
    }
    SchM_Exit_CddShm_CDDSHM_EXCLUSIVE_AREA_0();

    if (mayRun == TRUE) {
        while ((more == TRUE) && (handled < budget)) {
            uint16 wireId = 0u;
            uint16 length = 0u;
            const ShmChannel_ResultType result =
                ShmChannel_Receive(&CddShm_Channel, &wireId, cfg->rxBuffer, cfg->rxBufferSize, &length);

            if (result == SHMCHANNEL_E_EMPTY) {
                more = FALSE;
            } else {
                handled++;
                if (result == SHMCHANNEL_E_CORRUPT) {
                    (void)Det_ReportRuntimeError(CDDSHM_MODULE_ID, CDDSHM_INSTANCE_ID, CDDSHM_SID_MAIN_FUNCTION,
                                                 CDDSHM_E_CHANNEL_CORRUPT);
                    more = FALSE;
                } else if (result != SHMCHANNEL_OK) {
                    (void)Det_ReportRuntimeError(CDDSHM_MODULE_ID, CDDSHM_INSTANCE_ID, CDDSHM_SID_MAIN_FUNCTION,
                                                 CDDSHM_E_UNKNOWN_FRAME);
                } else {
                    CddShm_Deliver(cfg, wireId, length);
                }
            }
        }

        SchM_Enter_CddShm_CDDSHM_EXCLUSIVE_AREA_0();
        CddShm_RxBusy = FALSE;
        SchM_Exit_CddShm_CDDSHM_EXCLUSIVE_AREA_0();
    }
}

void CddShm_Init(const CddShm_ConfigType* ConfigPtr)
{
    uint16 i;

    CddShm_ConfigPtr = NULL_PTR;
    if ((ConfigPtr == NULL_PTR) || (ConfigPtr->region == NULL_PTR) ||
        (ConfigPtr->numTxPdus > CDDSHM_MAX_TX_PDUS) ||
        ((ConfigPtr->numTxPdus > 0u) && (ConfigPtr->txPdus == NULL_PTR)) ||
        ((ConfigPtr->numRxPdus > 0u) && ((ConfigPtr->rxPdus == NULL_PTR) || (ConfigPtr->rxBuffer == NULL_PTR)))) {
        CDDSHM_DET_REPORT(CDDSHM_SID_INIT, CDDSHM_E_INIT_FAILED);
    } else if ((ConfigPtr->formatOnInit == TRUE) &&
        (ShmChannel_Format(ConfigPtr->region, ConfigPtr->regionSize) != SHMCHANNEL_OK)) {
        CDDSHM_DET_REPORT(CDDSHM_SID_INIT, CDDSHM_E_INIT_FAILED);
    } else if (ShmChannel_Attach(&CddShm_Channel, ConfigPtr->region, ConfigPtr->regionSize, ConfigPtr->side) != SHMCHANNEL_OK) {
        CDDSHM_DET_REPORT(CDDSHM_SID_INIT, CDDSHM_E_INIT_FAILED);
    } else {
        for (i = 0u; i < CDDSHM_ARRAY_SIZE(CDDSHM_MAX_TX_PDUS); i++) {
            CddShm_TxPending[i] = FALSE;
        }
        CddShm_RxBusy    = FALSE;
        CddShm_ConfigPtr = ConfigPtr;
    }
}

void CddShm_DeInit(void)
{
    CddShm_ConfigPtr = NULL_PTR;
}

void CddShm_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        CDDSHM_DET_REPORT(CDDSHM_SID_GET_VERSION_INFO, CDDSHM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = CDDSHM_VENDOR_ID;
        versioninfo->moduleID         = CDDSHM_MODULE_ID;
        versioninfo->sw_major_version = CDDSHM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = CDDSHM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = CDDSHM_SW_PATCH_VERSION;
    }
}

Std_ReturnType CddShm_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    const CddShm_ConfigType* cfg = CddShm_ConfigPtr;
    ShmChannel_ResultType    result;

    if (cfg == NULL_PTR) {
        CDDSHM_DET_REPORT(CDDSHM_SID_TRANSMIT, CDDSHM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (TxPduId >= cfg->numTxPdus) {
        CDDSHM_DET_REPORT(CDDSHM_SID_TRANSMIT, CDDSHM_E_PARAM);
        retVal = E_NOT_OK;
    } else if ((PduInfoPtr == NULL_PTR) || ((PduInfoPtr->SduDataPtr == NULL_PTR) && (PduInfoPtr->SduLength > 0u))) {
        CDDSHM_DET_REPORT(CDDSHM_SID_TRANSMIT, CDDSHM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        /* One producer per ring: serialise transmit requests of different tasks. */
        SchM_Enter_CddShm_CDDSHM_EXCLUSIVE_AREA_0();
        result = ShmChannel_Send(&CddShm_Channel, cfg->txPdus[TxPduId].wireId, PduInfoPtr->SduDataPtr,
                                 PduInfoPtr->SduLength);
        if ((result == SHMCHANNEL_OK) && (cfg->txPdus[TxPduId].txConfirmation == TRUE)) {
            CddShm_TxPending[TxPduId] = TRUE;
        }
        SchM_Exit_CddShm_CDDSHM_EXCLUSIVE_AREA_0();

        if (result != SHMCHANNEL_OK) {
            (void)Det_ReportRuntimeError(CDDSHM_MODULE_ID, CDDSHM_INSTANCE_ID, CDDSHM_SID_TRANSMIT,
                                         (result == SHMCHANNEL_E_CORRUPT) ? CDDSHM_E_CHANNEL_CORRUPT
                                                                          : CDDSHM_E_CHANNEL_FULL);
            retVal = E_NOT_OK;
        } else {
            if (cfg->notifyPeer != NULL_PTR) {
                cfg->notifyPeer();
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

void CddShm_MainFunction(void)
{
    const CddShm_ConfigType* cfg = CddShm_ConfigPtr;
    uint16                   i;

    if (cfg == NULL_PTR) {
        /* nothing to do */
    } else {
        /* The frame is in the ring, i.e. handed over to the peer: confirm it. */
        for (i = 0u; i < cfg->numTxPdus; i++) {
            boolean pending;

            SchM_Enter_CddShm_CDDSHM_EXCLUSIVE_AREA_0();
            pending             = CddShm_TxPending[i];
            CddShm_TxPending[i] = FALSE;
            SchM_Exit_CddShm_CDDSHM_EXCLUSIVE_AREA_0();
            if (pending == TRUE) {
                PduR_CddShmTxConfirmation(cfg->txPdus[i].confirmationPduId, E_OK);
            }
        }
        CddShm_ProcessRx((cfg->maxRxPerMainFunction > 0u) ? cfg->maxRxPerMainFunction : 0xFFu);
    }
}

void CddShm_RxNotification(void)
{
    const CddShm_ConfigType* cfg = CddShm_ConfigPtr;

    if (cfg != NULL_PTR) {
        CddShm_ProcessRx((cfg->maxRxPerMainFunction > 0u) ? cfg->maxRxPerMainFunction : 0xFFu);
    }
}
