/**
 * @file    ShM_Lcfg.c
 * @brief   Example link-time configuration: memory objects and tables.
 *
 * Memory mapping rules for the target (enforced by linker script and MPU):
 *   - every *_WArea / *_RArea object is placed in its own MPU region
 *     (aligned and padded to the MPU granularity),
 *   - every context object is placed in the private RAM of its partition,
 *   - the configuration tables are placed in ROM.
 * On the host all objects are ordinary static storage.
 */
#include "ShM_Lcfg.h"

/* ------------------------------------------------------------------------- */
/* Shared areas (single owner each)                                          */
/* ------------------------------------------------------------------------- */
static volatile uint32_t ShM_VehicleState_WArea[SHM_STATE_AREA_WORDS(SHM_LEN_VEHICLE_STATE)];
static volatile uint32_t ShM_TorqueRequest_WArea[SHM_STATE_AREA_WORDS(SHM_LEN_TORQUE_REQUEST)];
static volatile uint32_t ShM_DiagEvent_WArea[SHM_QUEUE_WAREA_WORDS(SHM_LEN_DIAG_EVENT,
                                                                   SHM_DEPTH_DIAG_EVENT)];
static volatile uint32_t ShM_DiagEvent_RArea[SHM_QUEUE_RAREA_WORDS];
static volatile uint32_t ShM_ComCommand_WArea[SHM_QUEUE_WAREA_WORDS(SHM_LEN_COM_COMMAND,
                                                                    SHM_DEPTH_COM_COMMAND)];
static volatile uint32_t ShM_ComCommand_RArea[SHM_QUEUE_RAREA_WORDS];

/* ------------------------------------------------------------------------- */
/* Private contexts                                                          */
/* ------------------------------------------------------------------------- */
#define SHM_PARTITION_STATE_INIT \
    { { SHM_STATE_UNINIT, ~SHM_STATE_UNINIT }, { 0U, 0xFFFFFFFFU } }

/* partition SAFETY */
static ShM_PartitionStateType ShM_State_Safety = SHM_PARTITION_STATE_INIT;
static ShM_WriterCtxType ShM_VehicleState_WCtx;
static ShM_ReaderCtxType ShM_TorqueRequest_RCtx_Safety;
static ShM_WriterCtxType ShM_DiagEvent_WCtx;
static ShM_ReaderCtxType ShM_ComCommand_RCtx_Safety;

/* partition CTRL */
static ShM_PartitionStateType ShM_State_Ctrl = SHM_PARTITION_STATE_INIT;
static ShM_ReaderCtxType ShM_VehicleState_RCtx_Ctrl;
static ShM_WriterCtxType ShM_TorqueRequest_WCtx;

/* partition COM */
static ShM_PartitionStateType ShM_State_Com = SHM_PARTITION_STATE_INIT;
static ShM_ReaderCtxType ShM_VehicleState_RCtx_Com;
static ShM_ReaderCtxType ShM_DiagEvent_RCtx_Com;
static ShM_WriterCtxType ShM_ComCommand_WCtx;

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

static const ShM_ChannelCfgType ShM_Channels[SHM_NUM_CHANNELS] =
{
    /* SHM_CH_VEHICLE_STATE */
    {
        .dataId = 0x0000A001U,
        .kind = SHM_KIND_STATE,
        .sec = SHM_SEC_CRC,
        .maxLen = SHM_LEN_VEHICLE_STATE,
        .depth = SHM_STATE_SLOTS,
        .timeoutTicks = 50U,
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
    /* SHM_CH_TORQUE_REQUEST */
    {
        .dataId = 0x0000A002U,
        .kind = SHM_KIND_STATE,
        .sec = SHM_SEC_MAC,
        .maxLen = SHM_LEN_TORQUE_REQUEST,
        .depth = SHM_STATE_SLOTS,
        .timeoutTicks = 20U,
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
