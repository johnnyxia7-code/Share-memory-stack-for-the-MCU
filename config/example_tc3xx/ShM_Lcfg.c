/**
 * @file    ShM_Lcfg.c
 * @brief   Example link-time configuration for AURIX TC3xx: the channels of
 *          config/example/ShM_Lcfg.h with the memory placement an AUTOSAR OS
 *          needs (one linker section per MPU region, see ShM_MemMap.h).
 *
 *   partition  OS-Application  core  integrity
 *   SAFETY     OsApp_Safety    0     ASIL D
 *   CTRL       OsApp_Ctrl      1     ASIL D
 *   COM        OsApp_Com       2     QM
 */
#include "ShM_Lcfg.h"

/* ------------------------------------------------------------------------- */
/* Shared areas, grouped by owner and readers                                */
/* ------------------------------------------------------------------------- */
#define SHM_START_SEC_SHARED_SAFETY_TO_CTRL_COM
#include "ShM_MemMap.h"
static volatile uint32_t ShM_VehicleState_WArea[SHM_STATE_AREA_WORDS(SHM_LEN_VEHICLE_STATE)];
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_SHARED_SAFETY_TO_COM
#include "ShM_MemMap.h"
static volatile uint32_t ShM_DiagEvent_WArea[SHM_QUEUE_WAREA_WORDS(SHM_LEN_DIAG_EVENT,
                                                                   SHM_DEPTH_DIAG_EVENT)];
static volatile uint32_t ShM_ComCommand_RArea[SHM_QUEUE_RAREA_WORDS];
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_SHARED_CTRL_TO_SAFETY
#include "ShM_MemMap.h"
static volatile uint32_t ShM_TorqueRequest_WArea[SHM_STATE_AREA_WORDS(SHM_LEN_TORQUE_REQUEST)];
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_SHARED_COM_TO_SAFETY
#include "ShM_MemMap.h"
static volatile uint32_t ShM_ComCommand_WArea[SHM_QUEUE_WAREA_WORDS(SHM_LEN_COM_COMMAND,
                                                                    SHM_DEPTH_COM_COMMAND)];
static volatile uint32_t ShM_DiagEvent_RArea[SHM_QUEUE_RAREA_WORDS];
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* ------------------------------------------------------------------------- */
/* Private contexts                                                          */
/* ------------------------------------------------------------------------- */
#define SHM_PARTITION_STATE_INIT \
    { { SHM_STATE_UNINIT, ~SHM_STATE_UNINIT }, { 0U, 0xFFFFFFFFU } }

#define SHM_START_SEC_PRIVATE_SAFETY
#include "ShM_MemMap.h"
static ShM_PartitionStateType ShM_State_Safety = SHM_PARTITION_STATE_INIT;
static ShM_WriterCtxType ShM_VehicleState_WCtx;
static ShM_ReaderCtxType ShM_TorqueRequest_RCtx_Safety;
static ShM_WriterCtxType ShM_DiagEvent_WCtx;
static ShM_ReaderCtxType ShM_ComCommand_RCtx_Safety;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVATE_CTRL
#include "ShM_MemMap.h"
static ShM_PartitionStateType ShM_State_Ctrl = SHM_PARTITION_STATE_INIT;
static ShM_ReaderCtxType ShM_VehicleState_RCtx_Ctrl;
static ShM_WriterCtxType ShM_TorqueRequest_WCtx;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVATE_COM
#include "ShM_MemMap.h"
static ShM_PartitionStateType ShM_State_Com = SHM_PARTITION_STATE_INIT;
static ShM_ReaderCtxType ShM_VehicleState_RCtx_Com;
static ShM_ReaderCtxType ShM_DiagEvent_RCtx_Com;
static ShM_WriterCtxType ShM_ComCommand_WCtx;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* ------------------------------------------------------------------------- */
/* Tables (ROM)                                                              */
/* ------------------------------------------------------------------------- */
static const ShM_ReaderCfgType ShM_VehicleState_Readers[] =
{
    { SHM_PARTITION_CTRL, &ShM_VehicleState_RCtx_Ctrl },
    { SHM_PARTITION_COM,  &ShM_VehicleState_RCtx_Com  }
};

static const ShM_ReaderCfgType ShM_TorqueRequest_Readers[] =
{
    { SHM_PARTITION_SAFETY, &ShM_TorqueRequest_RCtx_Safety }
};

static const ShM_ReaderCfgType ShM_DiagEvent_Readers[] =
{
    { SHM_PARTITION_COM, &ShM_DiagEvent_RCtx_Com }
};

static const ShM_ReaderCfgType ShM_ComCommand_Readers[] =
{
    { SHM_PARTITION_SAFETY, &ShM_ComCommand_RCtx_Safety }
};

/* Tick: STM0_TIM4 = bits 47..16 of the system timer. With fSTM = 100 MHz one
 * tick is 655.36 us (see ShM_Tc3xx_Lcfg.c). */
#define SHM_TICKS_FROM_MS(ms)   ((((uint32_t)(ms) * 100000U) + 65535U) / 65536U)

static const ShM_ChannelCfgType ShM_Channels[SHM_NUM_CHANNELS] =
{
    /* SHM_CH_VEHICLE_STATE: written every 10 ms */
    {
        .dataId = 0x0000A001U,
        .kind = SHM_KIND_STATE,
        .sec = SHM_SEC_CRC,
        .maxLen = SHM_LEN_VEHICLE_STATE,
        .depth = SHM_STATE_SLOTS,
        .timeoutTicks = SHM_TICKS_FROM_MS(30U),
        .maxDeltaCounter = 0U,
        .maxReadRetries = 3U,
        .keyId = 0U,
        .writer = SHM_PARTITION_SAFETY,
        .writerCtx = &ShM_VehicleState_WCtx,
        .readers = ShM_VehicleState_Readers,
        .numReaders = 2U,
        .writerArea = { ShM_VehicleState_WArea, SHM_STATE_AREA_WORDS(SHM_LEN_VEHICLE_STATE) },
        .readerArea = { NULL, 0U }
    },
    /* SHM_CH_TORQUE_REQUEST: written every 1 ms */
    {
        .dataId = 0x0000A002U,
        .kind = SHM_KIND_STATE,
        .sec = SHM_SEC_MAC,
        .maxLen = SHM_LEN_TORQUE_REQUEST,
        .depth = SHM_STATE_SLOTS,
        .timeoutTicks = SHM_TICKS_FROM_MS(5U),
        .maxDeltaCounter = 3U,
        .maxReadRetries = 3U,
        .keyId = SHM_KEY_TORQUE_REQUEST,
        .writer = SHM_PARTITION_CTRL,
        .writerCtx = &ShM_TorqueRequest_WCtx,
        .readers = ShM_TorqueRequest_Readers,
        .numReaders = 1U,
        .writerArea = { ShM_TorqueRequest_WArea, SHM_STATE_AREA_WORDS(SHM_LEN_TORQUE_REQUEST) },
        .readerArea = { NULL, 0U }
    },
    /* SHM_CH_DIAG_EVENT */
    {
        .dataId = 0x0000B001U,
        .kind = SHM_KIND_QUEUE,
        .sec = SHM_SEC_CRC,
        .maxLen = SHM_LEN_DIAG_EVENT,
        .depth = SHM_DEPTH_DIAG_EVENT,
        .timeoutTicks = 0U,
        .maxDeltaCounter = 0U,
        .maxReadRetries = 0U,
        .keyId = 0U,
        .writer = SHM_PARTITION_SAFETY,
        .writerCtx = &ShM_DiagEvent_WCtx,
        .readers = ShM_DiagEvent_Readers,
        .numReaders = 1U,
        .writerArea = { ShM_DiagEvent_WArea,
                        SHM_QUEUE_WAREA_WORDS(SHM_LEN_DIAG_EVENT, SHM_DEPTH_DIAG_EVENT) },
        .readerArea = { ShM_DiagEvent_RArea, SHM_QUEUE_RAREA_WORDS }
    },
    /* SHM_CH_COM_COMMAND */
    {
        .dataId = 0x0000B002U,
        .kind = SHM_KIND_QUEUE,
        .sec = SHM_SEC_MAC,
        .maxLen = SHM_LEN_COM_COMMAND,
        .depth = SHM_DEPTH_COM_COMMAND,
        .timeoutTicks = 0U,
        .maxDeltaCounter = 0U,
        .maxReadRetries = 0U,
        .keyId = SHM_KEY_COM_COMMAND,
        .writer = SHM_PARTITION_COM,
        .writerCtx = &ShM_ComCommand_WCtx,
        .readers = ShM_ComCommand_Readers,
        .numReaders = 1U,
        .writerArea = { ShM_ComCommand_WArea,
                        SHM_QUEUE_WAREA_WORDS(SHM_LEN_COM_COMMAND, SHM_DEPTH_COM_COMMAND) },
        .readerArea = { ShM_ComCommand_RArea, SHM_QUEUE_RAREA_WORDS }
    }
};

static const ShM_PartitionCfgType ShM_Partitions[SHM_NUM_PARTITIONS] =
{
    /* the ASIL D partitions stop exchanging data when their memory
     * protection deviates; the QM partition reports it */
    { &ShM_State_Safety, SHM_REACTION_FAIL_SILENT },
    { &ShM_State_Ctrl,   SHM_REACTION_FAIL_SILENT },
    { &ShM_State_Com,    SHM_REACTION_REPORT      }
};

const ShM_ConfigType ShM_Config =
{
    .channels = ShM_Channels,
    .numChannels = SHM_NUM_CHANNELS,
    .partitions = ShM_Partitions,
    .numPartitions = SHM_NUM_PARTITIONS
};
