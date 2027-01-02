/** @file CddShm_PBcfg.c  @brief Shared memory channel towards the application core. */
#include "CddShm_Cfg.h"
#include "PduR_Cfg.h"

uint64 CddShm_SharedRegion[CDDSHM_REGION_SIZE / 8u];

static uint8 CddShm_RxBuffer[128];

static const CddShm_TxPduType CddShm_TxPdus[3u] = {
    [CddShmConf_CddShmTxPdu_VehicleStatus]    = { CDDSHM_WIRE_ID_VEHICLE_STATUS, PduRConf_PduRDestPdu_CddShm_VehicleStatus, TRUE },
    [CddShmConf_CddShmTxPdu_SetLimitResponse] = { CDDSHM_WIRE_ID_SET_LIMIT_RESPONSE, PduRConf_PduRDestPdu_CddShm_SetLimitResponse, TRUE },
    [CddShmConf_CddShmTxPdu_BodyStatusGw]     = { CDDSHM_WIRE_ID_BODY_STATUS, PduRConf_PduRDestPdu_CddShm_BodyStatusGw, TRUE }
};

static const CddShm_RxPduType CddShm_RxPdus[] = {
    { CDDSHM_WIRE_ID_DRIVER_COMMAND,    PduRConf_PduRSrcPdu_CddShm_DriverCommand },
    { CDDSHM_WIRE_ID_SET_LIMIT_REQUEST, PduRConf_PduRSrcPdu_CddShm_SetLimitRequest }
};

const CddShm_ConfigType CddShm_Config = {
    .region = CddShm_SharedRegion, .regionSize = CDDSHM_REGION_SIZE, .side = 0u, .formatOnInit = TRUE,
    .txPdus = CddShm_TxPdus, .numTxPdus = 3u,
    .rxPdus = CddShm_RxPdus, .numRxPdus = 2u,
    .rxBuffer = CddShm_RxBuffer, .rxBufferSize = sizeof(CddShm_RxBuffer),
    .maxRxPerMainFunction = 8u, .notifyPeer = NULL_PTR
};
