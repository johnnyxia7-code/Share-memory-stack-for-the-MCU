/**
 * @file    ShM_PduR_Lcfg.c
 * @brief   Example configuration of the PduR adapter.
 *
 * The PDU Router of the example runs in the QM partition COM (core 2):
 *
 *   Dcm / CanIf --> PduR --ShM_Transmit--> COM_COMMAND   --> SAFETY (ShM_Read)
 *   SAFETY (ShM_Write) --> DIAG_EVENT    --PduR_ShMRxIndication--> PduR --> Dcm
 *   SAFETY (ShM_Write) --> VEHICLE_STATE --PduR_ShMRxIndication--> PduR --> CanIf
 *
 * The ASIL D partitions SAFETY and CTRL use ShM_Write / ShM_Read directly.
 */
#include "ShM_PduR.h"
#include "ShM_PduR_Cfg.h"
#include "ShM_Lcfg.h"
#include "PduR_ShM.h"

#define SHM_START_SEC_PRIVATE_COM
#include "ShM_MemMap.h"
static ShM_PduR_TxStateType ShM_PduR_TxState_ComCommand;
static uint8 ShM_PduR_RxBuffer_DiagEvent[SHM_LEN_DIAG_EVENT];
static uint8 ShM_PduR_RxBuffer_VehicleState[SHM_LEN_VEHICLE_STATE];
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

static const ShM_PduR_TxPduCfgType ShM_PduR_TxPdus[SHM_PDUR_NUM_TX_PDUS] =
{
    /* ShMConf_ShMTxPdu_ComCommand */
    {
        .channel = SHM_CH_COM_COMMAND,
        .partition = SHM_PARTITION_COM,
        .confirmationId = PduRConf_PduRDestPdu_ShM_ComCommand_Tx,
        .txConfirmation = TRUE,
        .state = &ShM_PduR_TxState_ComCommand
    },
    /* ShMConf_ShMTxPdu_ComCommandUnconfirmed: second source of commands (n:1
     * routing into the same queue), the sender wants no confirmation */
    {
        .channel = SHM_CH_COM_COMMAND,
        .partition = SHM_PARTITION_COM,
        .confirmationId = 0U,
        .txConfirmation = FALSE,
        .state = NULL_PTR
    }
};

static const ShM_PduR_RxPduCfgType ShM_PduR_RxPdus[SHM_PDUR_NUM_RX_PDUS] =
{
    /* queue: at most two events per cycle, the rest stays queued */
    {
        .channel = SHM_CH_DIAG_EVENT,
        .partition = SHM_PARTITION_COM,
        .indicationId = PduRConf_PduRSrcPdu_ShM_DiagEvent_Rx,
        .buffer = ShM_PduR_RxBuffer_DiagEvent,
        .bufferSize = SHM_LEN_DIAG_EVENT,
        .maxPerCycle = 2U
    },
    /* state: the latest value, if it is new */
    {
        .channel = SHM_CH_VEHICLE_STATE,
        .partition = SHM_PARTITION_COM,
        .indicationId = PduRConf_PduRSrcPdu_ShM_VehicleState_Rx,
        .buffer = ShM_PduR_RxBuffer_VehicleState,
        .bufferSize = SHM_LEN_VEHICLE_STATE,
        .maxPerCycle = 1U
    }
};

const ShM_PduR_ConfigType ShM_PduR_Config =
{
    .txPdus = ShM_PduR_TxPdus,
    .numTxPdus = SHM_PDUR_NUM_TX_PDUS,
    .rxPdus = ShM_PduR_RxPdus,
    .numRxPdus = SHM_PDUR_NUM_RX_PDUS
};
