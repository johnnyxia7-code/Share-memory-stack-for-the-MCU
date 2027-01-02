/* Unit test of the NVRAM Manager with a stubbed memory abstraction. */
#include "NvM.h"
#include "NvM_Cfg.h"
#include "MemIf.h"
#include "Crc.h"
#include "BswM_NvM.h"
#include "Det.h"
#include "utest.h"

#define B_CONFIG_ID     NvMConf_NvMBlockDescriptor_ConfigId
#define B_PLAIN         NvMConf_NvMBlockDescriptor_Plain
#define B_CRC16         NvMConf_NvMBlockDescriptor_Crc16
#define B_REDUNDANT     NvMConf_NvMBlockDescriptor_Redundant
#define B_DATASET       NvMConf_NvMBlockDescriptor_Dataset
#define B_IMMEDIATE     NvMConf_NvMBlockDescriptor_Immediate
#define B_WRITE_ONCE    NvMConf_NvMBlockDescriptor_WriteOnce
#define B_PROTECTED     NvMConf_NvMBlockDescriptor_Protected
#define B_NO_RAM        NvMConf_NvMBlockDescriptor_NoRam
#define B_EXPLICIT      NvMConf_NvMBlockDescriptor_ExplicitSync
#define B_NOT_RESISTANT NvMConf_NvMBlockDescriptor_NotResistant
#define B_AUTO_VALIDATE NvMConf_NvMBlockDescriptor_AutoValidate
#define NUM_BLOCKS      12u

/* MemIf block number of a block copy: base number = block ID. */
#define NV(block, copy) ((uint16)(((block) << NVM_DATASET_SELECTION_BITS) | (copy)))

/* ------------------------------------------------------------------------- */
/* RAM / ROM blocks and callbacks                                             */
/* ------------------------------------------------------------------------- */

static uint8 ram_plain[8];
static uint8 ram_crc16[10];
static uint8 ram_redundant[16];
static uint8 ram_dataset[4];
static uint8 ram_immediate[4];
static uint8 ram_write_once[4];
static uint8 ram_protected[4];
static uint8 ram_not_resistant[4];
static uint8 ram_auto_validate[4];
static uint8 app_mirror[6];                 /* RAM block of the explicit synchronisation block */

static const uint8 rom_plain[8]         = { 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7 };
static const uint8 rom_redundant[16]    = { 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
                                            0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF };
static const uint8 rom_dataset[4]       = { 0xC0, 0xC1, 0xC2, 0xC3 };
static const uint8 rom_explicit[6]      = { 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5 };
static const uint8 rom_not_resistant[4] = { 0xE0, 0xE1, 0xE2, 0xE3 };

static int                   init_cb_calls;
static NvM_InitBlockRequestType init_cb_request;
static int                   single_cb_calls;
static NvM_BlockRequestType  single_cb_request;
static NvM_RequestResultType single_cb_result;
static int                   multi_cb_calls;
static NvM_MultiBlockRequestType multi_cb_request;
static NvM_RequestResultType multi_cb_result;
static int                   prod_error_calls;
static NvM_BlockIdType       prod_error_block;
static NvM_ProductionErrorType prod_error_kind;
static int                   sync_read_calls;
static int                   sync_write_calls;
static Std_ReturnType        sync_result;

static Std_ReturnType init_crc16(NvM_InitBlockRequestType request)
{
    init_cb_calls++;
    init_cb_request = request;
    (void)memset(ram_crc16, 0x5Au, sizeof(ram_crc16));
    return E_OK;
}

static Std_ReturnType single_crc16(NvM_BlockRequestType request, NvM_RequestResultType result)
{
    single_cb_calls++;
    single_cb_request = request;
    single_cb_result  = result;
    return E_OK;
}

static Std_ReturnType multi_callback(NvM_MultiBlockRequestType request, NvM_RequestResultType result)
{
    multi_cb_calls++;
    multi_cb_request = request;
    multi_cb_result  = result;
    return E_OK;
}

static void production_error(NvM_BlockIdType block, NvM_ProductionErrorType error)
{
    prod_error_calls++;
    prod_error_block = block;
    prod_error_kind  = error;
}

static Std_ReturnType sync_read(const void* buffer)
{
    sync_read_calls++;
    if (sync_result == E_OK) {
        (void)memcpy(app_mirror, buffer, sizeof(app_mirror));
    }
    return sync_result;
}

static Std_ReturnType sync_write(void* buffer)
{
    sync_write_calls++;
    if (sync_result == E_OK) {
        (void)memcpy(buffer, app_mirror, sizeof(app_mirror));
    }
    return sync_result;
}

/* ------------------------------------------------------------------------- */
/* NvM configuration                                                          */
/* ------------------------------------------------------------------------- */

#define NO_CB NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR

/*  management, crc, length, base, device, nv sets, rom sets, priority, read retries, write retries,
 *  ram, rom, init cb, single cb, sync read, sync write,
 *  read all, write all, auto validation, write protection, write once, resistant, BswM info       */
static const NvM_BlockDescriptorType descriptors[NUM_BLOCKS] = {
    { NVM_BLOCK_REDUNDANT, NVM_CRC16, 2u, 1u, 0u, 0u, 0u, 1u, 0u, 0u,
      NULL_PTR, NULL_PTR, NO_CB, TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 8u, 2u, 0u, 0u, 0u, 1u, 0u, 0u,
      ram_plain, rom_plain, NO_CB, TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC16, 10u, 3u, 0u, 0u, 0u, 1u, 1u, 1u,
      ram_crc16, NULL_PTR, init_crc16, single_crc16, NULL_PTR, NULL_PTR,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, TRUE },
    { NVM_BLOCK_REDUNDANT, NVM_CRC32, 16u, 4u, 0u, 0u, 0u, 1u, 0u, 0u,
      ram_redundant, rom_redundant, NO_CB, TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_DATASET, NVM_CRC16, 4u, 5u, 0u, 2u, 1u, 1u, 0u, 0u,
      ram_dataset, rom_dataset, NO_CB, FALSE, FALSE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 4u, 6u, 0u, 0u, 0u, 0u, 0u, 0u,
      ram_immediate, NULL_PTR, NO_CB, FALSE, FALSE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC16, 4u, 7u, 0u, 0u, 0u, 1u, 0u, 0u,
      ram_write_once, NULL_PTR, NO_CB, TRUE, FALSE, FALSE, FALSE, TRUE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 4u, 8u, 0u, 0u, 0u, 1u, 0u, 0u,
      ram_protected, NULL_PTR, NO_CB, FALSE, TRUE, FALSE, TRUE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 6u, 9u, 0u, 0u, 0u, 1u, 0u, 0u,
      NULL_PTR, NULL_PTR, NO_CB, FALSE, FALSE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC16, 6u, 10u, 0u, 0u, 0u, 1u, 0u, 0u,
      NULL_PTR, rom_explicit, NULL_PTR, NULL_PTR, sync_read, sync_write,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 4u, 11u, 0u, 0u, 0u, 1u, 0u, 0u,
      ram_not_resistant, rom_not_resistant, NO_CB, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE, FALSE },
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 4u, 12u, 0u, 0u, 0u, 1u, 0u, 0u,
      ram_auto_validate, NULL_PTR, NO_CB, FALSE, TRUE, TRUE, FALSE, FALSE, TRUE, FALSE }
};

static const NvM_ConfigType nvm_config         = { descriptors, NUM_BLOCKS, 0x1234u, FALSE, TRUE,
                                                   multi_callback, production_error };
static const NvM_ConfigType nvm_config_dynamic = { descriptors, NUM_BLOCKS, 0x1235u, TRUE, FALSE,
                                                   multi_callback, production_error };
static const NvM_ConfigType nvm_config_new_id  = { descriptors, NUM_BLOCKS, 0x1235u, FALSE, FALSE,
                                                   multi_callback, production_error };

/* ------------------------------------------------------------------------- */
/* BswM stub                                                                  */
/* ------------------------------------------------------------------------- */

static int                   bswm_block_calls;
static NvM_BlockIdType       bswm_block_id;
static NvM_RequestResultType bswm_block_mode;
static int                   bswm_job_calls;
static NvM_MultiBlockRequestType bswm_job_request;
static NvM_RequestResultType bswm_job_mode;

void BswM_NvM_CurrentBlockMode(NvM_BlockIdType Block, NvM_RequestResultType CurrentBlockMode)
{
    bswm_block_calls++;
    bswm_block_id   = Block;
    bswm_block_mode = CurrentBlockMode;
}

void BswM_NvM_CurrentJobMode(NvM_MultiBlockRequestType MultiBlockRequest, NvM_RequestResultType CurrentJobMode)
{
    bswm_job_calls++;
    bswm_job_request = MultiBlockRequest;
    bswm_job_mode    = CurrentJobMode;
}

/* ------------------------------------------------------------------------- */
/* MemIf stub: a block store with one asynchronous job at a time              */
/* ------------------------------------------------------------------------- */

#define SLOTS           64u
#define SLOT_NEVER      0u
#define SLOT_VALID      1u
#define SLOT_INVALID    2u

typedef struct {
    uint8 state;
    uint8 data[NVM_MAX_BLOCK_LENGTH + 4u];
} slot_type;

typedef enum { OP_NONE, OP_READ, OP_WRITE, OP_INVALIDATE, OP_ERASE } op_type;

static slot_type store[SLOTS];
static op_type   job_op;
static uint16    job_block;
static uint8*    job_read_ptr;
static const uint8* job_write_ptr;
static uint16    job_length;
static MemIf_JobResultType last_result;
static int       busy_internal_ticks;
static int       reject_requests;
static uint16    fault_block;               /* block number the next faults apply to   */
static int       fault_count;
static MemIf_JobResultType fault_result;
static boolean   fault_on_write;
static uint16    write_log[64];
static int       write_count;
static int       read_count;
static uint16    op_log[64];                /* block numbers of all accepted requests  */
static int       op_count;

/* Stored size of a MemIf block: user data plus CRC of the owning NvM block. */
static uint16 stored_length(uint16 number)
{
    const NvM_BlockDescriptorType* desc = &descriptors[(number >> NVM_DATASET_SELECTION_BITS) - 1u];
    uint16 crc = (desc->CrcType == NVM_CRC16) ? 2u : ((desc->CrcType == NVM_CRC32) ? 4u : 0u);

    return (uint16)(desc->NvBlockLength + crc);
}

static Std_ReturnType stub_accept(op_type op, uint16 number, uint8* rptr, const uint8* wptr, uint16 length)
{
    Std_ReturnType retVal;

    if ((reject_requests > 0) || (job_op != OP_NONE) || (number >= SLOTS)) {
        if (reject_requests > 0) {
            reject_requests--;
        }
        retVal = E_NOT_OK;
    } else {
        job_op        = op;
        job_block     = number;
        job_read_ptr  = rptr;
        job_write_ptr = wptr;
        job_length    = length;
        if (op_count < 64) {
            op_log[op_count] = number;
            op_count++;
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType MemIf_Read(uint16 DeviceIndex, uint16 BlockNumber, uint16 BlockOffset, uint8* DataBufferPtr,
                          uint16 Length)
{
    (void)DeviceIndex;
    (void)BlockOffset;
    return stub_accept(OP_READ, BlockNumber, DataBufferPtr, NULL_PTR, Length);
}

Std_ReturnType MemIf_Write(uint16 DeviceIndex, uint16 BlockNumber, const uint8* DataBufferPtr)
{
    (void)DeviceIndex;
    return stub_accept(OP_WRITE, BlockNumber, NULL_PTR, DataBufferPtr, stored_length(BlockNumber));
}

Std_ReturnType MemIf_InvalidateBlock(uint16 DeviceIndex, uint16 BlockNumber)
{
    (void)DeviceIndex;
    return stub_accept(OP_INVALIDATE, BlockNumber, NULL_PTR, NULL_PTR, 0u);
}

Std_ReturnType MemIf_EraseImmediateBlock(uint16 DeviceIndex, uint16 BlockNumber)
{
    (void)DeviceIndex;
    return stub_accept(OP_ERASE, BlockNumber, NULL_PTR, NULL_PTR, 0u);
}

MemIf_StatusType MemIf_GetStatus(uint16 DeviceIndex)
{
    MemIf_StatusType retVal;
    (void)DeviceIndex;
    if (job_op != OP_NONE) {
        retVal = MEMIF_BUSY;
    } else {
        retVal = (busy_internal_ticks > 0) ? MEMIF_BUSY_INTERNAL : MEMIF_IDLE;
    }

    return retVal;
}

MemIf_JobResultType MemIf_GetJobResult(uint16 DeviceIndex)
{
    (void)DeviceIndex;
    return (job_op != OP_NONE) ? MEMIF_JOB_PENDING : last_result;
}

/* Completes the pending job (one "main function cycle" of the memory stack). */
static void memif_tick(void)
{
    boolean is_write = (boolean)(job_op != OP_READ);

    if (busy_internal_ticks > 0) {
        busy_internal_ticks--;
    }
    if (job_op == OP_NONE) {
        /* nothing to do */
    } else {
        if ((fault_count > 0) && (fault_block == job_block) && (fault_on_write == is_write)) {
            fault_count--;
            last_result = fault_result;
        } else if (job_op == OP_READ) {
            read_count++;
            if (store[job_block].state == SLOT_NEVER) {
                last_result = MEMIF_BLOCK_INCONSISTENT;
            } else if (store[job_block].state == SLOT_INVALID) {
                last_result = MEMIF_BLOCK_INVALID;
            } else {
                (void)memcpy(job_read_ptr, store[job_block].data, job_length);
                last_result = MEMIF_JOB_OK;
            }
        } else if (job_op == OP_WRITE) {
            (void)memcpy(store[job_block].data, job_write_ptr, job_length);
            store[job_block].state = SLOT_VALID;
            if (write_count < 64) {
                write_log[write_count] = job_block;
            }
            write_count++;
            last_result = MEMIF_JOB_OK;
        } else {
            store[job_block].state = SLOT_INVALID;
            last_result = MEMIF_JOB_OK;
        }
        job_op = OP_NONE;
    }
}

static void inject_fault(uint16 number, boolean on_write, MemIf_JobResultType result, int count)
{
    fault_block    = number;
    fault_on_write = on_write;
    fault_result   = result;
    fault_count    = count;
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static NvM_RequestResultType status(NvM_BlockIdType block)
{
    NvM_RequestResultType result = 0xFFu;

    (void)NvM_GetErrorStatus(block, &result);
    return result;
}

static boolean anything_pending(void)
{
    boolean retVal;
    boolean retDone = FALSE;
    NvM_BlockIdType block;

    for (block = 0u; (retDone == FALSE) && (block <= NUM_BLOCKS); block++) {
        if (status(block) == NVM_REQ_PENDING) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* Runs NvM and the memory stub until no request is pending; returns the number of cycles. */
static int pump(void)
{
    int cycles = 0;

    while ((anything_pending() == TRUE) && (cycles < 1000)) {
        NvM_MainFunction();
        memif_tick();
        cycles++;
    }
    NvM_MainFunction();
    return cycles;
}

static void reset_counters(void)
{
    init_cb_calls    = 0;
    single_cb_calls  = 0;
    multi_cb_calls   = 0;
    prod_error_calls = 0;
    sync_read_calls  = 0;
    sync_write_calls = 0;
    bswm_block_calls = 0;
    bswm_job_calls   = 0;
    write_count      = 0;
    read_count       = 0;
    op_count         = 0;
}

static void clear_ram(void)
{
    (void)memset(ram_plain, 0, sizeof(ram_plain));
    (void)memset(ram_crc16, 0, sizeof(ram_crc16));
    (void)memset(ram_redundant, 0, sizeof(ram_redundant));
    (void)memset(ram_dataset, 0, sizeof(ram_dataset));
    (void)memset(ram_immediate, 0, sizeof(ram_immediate));
    (void)memset(ram_write_once, 0, sizeof(ram_write_once));
    (void)memset(ram_protected, 0, sizeof(ram_protected));
    (void)memset(ram_not_resistant, 0, sizeof(ram_not_resistant));
    (void)memset(ram_auto_validate, 0, sizeof(ram_auto_validate));
    (void)memset(app_mirror, 0, sizeof(app_mirror));
}

/* Fresh device, fresh NvM. */
static void setup(void)
{
    Det_Init(NULL_PTR);
    (void)memset(store, 0, sizeof(store));
    job_op              = OP_NONE;
    last_result         = MEMIF_JOB_OK;
    busy_internal_ticks = 0;
    reject_requests     = 0;
    fault_count         = 0;
    sync_result         = E_OK;
    clear_ram();
    reset_counters();
    NvM_Init(&nvm_config);
}

static uint8 last_det_error(void)
{
    Det_LogEntryType entry;

    return (Det_GetLastEntry(&entry) == E_OK) ? entry.ErrorId : 0u;
}

static void fill(uint8* buffer, uint16 length, uint8 seed)
{
    uint16 i;

    for (i = 0u; i < length; i++) {
        buffer[i] = (uint8)(seed + i);
    }
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void test_init_and_development_errors(void)
{
    static const NvM_BlockDescriptorType bad_id_block[1] = {
        { NVM_BLOCK_NATIVE, NVM_CRC_NONE, 4u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, NULL_PTR, NULL_PTR, NO_CB,
          TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE }
    };
    static const NvM_ConfigType bad_config  = { bad_id_block, 1u, 1u, FALSE, FALSE, NULL_PTR, NULL_PTR };
    static const NvM_ConfigType many_blocks = { descriptors, 13u, 1u, FALSE, FALSE, NULL_PTR, NULL_PTR };
    NvM_RequestResultType result;
    uint8 index;
    uint8 buffer[8];
    Std_VersionInfoType info;

    setup();
    NvM_Init(NULL_PTR);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_POINTER);
    NvM_Init(&bad_config);                  /* configuration ID block must be 2 bytes */
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_CONFIG);
    NvM_Init(&many_blocks);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);

    /* Not initialised */
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(NvM_ReadBlock(B_PLAIN, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(NvM_WriteBlock(B_PLAIN, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(NvM_RestoreBlockDefaults(B_PLAIN, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(NvM_GetErrorStatus(B_PLAIN, &result), E_NOT_OK);
    UT_CHECK_EQ(NvM_SetRamBlockStatus(B_PLAIN, TRUE), E_NOT_OK);
    UT_CHECK_EQ(NvM_InvalidateNvBlock(B_PLAIN), E_NOT_OK);
    UT_CHECK_EQ(NvM_EraseNvBlock(B_IMMEDIATE), E_NOT_OK);
    UT_CHECK_EQ(NvM_CancelJobs(B_PLAIN), E_NOT_OK);
    UT_CHECK_EQ(NvM_SetDataIndex(B_DATASET, 0u), E_NOT_OK);
    UT_CHECK_EQ(NvM_GetDataIndex(B_DATASET, &index), E_NOT_OK);
    UT_CHECK_EQ(NvM_SetBlockProtection(B_PLAIN, TRUE), E_NOT_OK);
    NvM_SetBlockLockStatus(B_PLAIN, TRUE);
    NvM_ReadAll();
    NvM_WriteAll();
    NvM_ValidateAll();
    NvM_CancelWriteAll();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 16);
    UT_CHECK_EQ(last_det_error(), NVM_E_UNINIT);
    NvM_MainFunction();
    NvM_JobEndNotification();
    NvM_JobErrorNotification();

    /* Parameter checks */
    setup();
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(NvM_ReadBlock(0u, buffer), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_BLOCK_ID);
    UT_CHECK_EQ(NvM_WriteBlock(13u, buffer), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_BLOCK_ID);
    UT_CHECK_EQ(NvM_GetErrorStatus(13u, &result), E_NOT_OK);
    UT_CHECK_EQ(NvM_GetErrorStatus(B_PLAIN, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_DATA);
    UT_CHECK_EQ(NvM_ReadBlock(B_NO_RAM, NULL_PTR), E_NOT_OK);       /* no RAM block to read into */
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_ADDRESS);
    UT_CHECK_EQ(NvM_WriteBlock(B_NO_RAM, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_ADDRESS);
    UT_CHECK_EQ(NvM_RestoreBlockDefaults(B_NO_RAM, buffer), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_WITHOUT_DEFAULTS);
    UT_CHECK_EQ(NvM_SetRamBlockStatus(B_NO_RAM, TRUE), E_NOT_OK);
    UT_CHECK_EQ(NvM_EraseNvBlock(B_PLAIN), E_NOT_OK);               /* not an immediate block */
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_CONFIG);
    UT_CHECK_EQ(anything_pending(), FALSE);

    NvM_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_POINTER);
    NvM_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, NVM_MODULE_ID);
}

static void test_write_and_read_native(void)
{
    uint8 other[8];

    setup();
    fill(ram_plain, 8u, 0x10u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, NULL_PTR), E_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_PENDING);
    UT_CHECK(pump() > 0);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(store[NV(B_PLAIN, 0)].state, SLOT_VALID);
    UT_CHECK_MEM(store[NV(B_PLAIN, 0)].data, ram_plain, 8u);
    UT_CHECK_EQ(write_count, 1);

    /* Read into the permanent RAM block. */
    (void)memset(ram_plain, 0, sizeof(ram_plain));
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PLAIN, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    fill(other, 8u, 0x10u);
    UT_CHECK_MEM(ram_plain, other, 8u);

    /* Read into a temporary RAM block; write from one. */
    (void)memset(other, 0, sizeof(other));
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PLAIN, other), E_OK);
    (void)pump();
    UT_CHECK_MEM(other, ram_plain, 8u);
    fill(other, 8u, 0x40u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, other), E_OK);
    (void)pump();
    UT_CHECK_MEM(store[NV(B_PLAIN, 0)].data, other, 8u);

    /* The PRAM variants use the permanent RAM block. */
    UT_REQUIRE_EQ(NvM_ReadPRAMBlock(B_PLAIN), E_OK);
    (void)pump();
    UT_CHECK_MEM(ram_plain, other, 8u);
    ram_plain[0] = 0x99u;
    UT_REQUIRE_EQ(NvM_WritePRAMBlock(B_PLAIN), E_OK);
    (void)pump();
    UT_CHECK_EQ(store[NV(B_PLAIN, 0)].data[0], 0x99);

    /* A block without permanent RAM works with explicit pointers only. */
    fill(other, 6u, 0x70u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_NO_RAM, other), E_OK);
    (void)pump();
    (void)memset(other, 0, sizeof(other));
    UT_REQUIRE_EQ(NvM_ReadBlock(B_NO_RAM, other), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_NO_RAM), NVM_REQ_OK);
    UT_CHECK_EQ(other[5], 0x75);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(prod_error_calls, 0);
}

static void test_crc_block(void)
{
    uint16 crc;

    setup();
    fill(ram_crc16, 10u, 0x20u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_CRC16, NULL_PTR), E_OK);
    UT_CHECK_EQ(bswm_block_calls, 1);                   /* pending reported to the BswM */
    UT_CHECK_EQ(bswm_block_mode, NVM_REQ_PENDING);
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(bswm_block_calls, 2);
    UT_CHECK_EQ(bswm_block_id, B_CRC16);
    UT_CHECK_EQ(bswm_block_mode, NVM_REQ_OK);
    UT_CHECK_EQ(single_cb_calls, 1);
    UT_CHECK_EQ(single_cb_request, NVM_WRITE_BLOCK);
    UT_CHECK_EQ(single_cb_result, NVM_REQ_OK);

    /* Data followed by the CRC-16, most significant byte first. */
    crc = Crc_CalculateCRC16(ram_crc16, 10u, 0xFFFFu, TRUE);
    UT_CHECK_MEM(store[NV(B_CRC16, 0)].data, ram_crc16, 10u);
    UT_CHECK_EQ(store[NV(B_CRC16, 0)].data[10], (uint8)(crc >> 8u));
    UT_CHECK_EQ(store[NV(B_CRC16, 0)].data[11], (uint8)crc);

    (void)memset(ram_crc16, 0, sizeof(ram_crc16));
    UT_REQUIRE_EQ(NvM_ReadBlock(B_CRC16, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(ram_crc16[9], 0x29);
    UT_CHECK_EQ(single_cb_request, NVM_READ_BLOCK);

    /* Damaged data: one retry, then the init callback provides defaults. */
    store[NV(B_CRC16, 0)].data[3] ^= 0x01u;
    reset_counters();
    UT_REQUIRE_EQ(NvM_ReadBlock(B_CRC16, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(read_count, 2);
    UT_CHECK_EQ(init_cb_calls, 1);
    UT_CHECK_EQ(init_cb_request, NVM_INIT_READ_BLOCK);
    UT_CHECK_EQ(ram_crc16[0], 0x5A);
    UT_CHECK_EQ(single_cb_result, NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(prod_error_calls, 1);
    UT_CHECK_EQ(prod_error_block, B_CRC16);
    UT_CHECK_EQ(prod_error_kind, NVM_E_INTEGRITY_FAILED);

    /* The restored defaults count as changed: WriteAll stores them. */
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(store[NV(B_CRC16, 0)].data[0], 0x5A);
}

static void test_defaults_and_invalidated_blocks(void)
{
    uint8 buffer[8];

    setup();
    /* Never written, ROM defaults configured. */
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PLAIN, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(ram_plain, rom_plain, 8u);
    UT_CHECK_EQ(prod_error_kind, NVM_E_INTEGRITY_FAILED);

    /* Never written, no defaults. */
    UT_REQUIRE_EQ(NvM_ReadBlock(B_NO_RAM, buffer), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_NO_RAM), NVM_REQ_INTEGRITY_FAILED);

    /* Read failure reported by the memory stack, no defaults. */
    inject_fault(NV(B_NO_RAM, 0), FALSE, MEMIF_JOB_FAILED, 1);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_NO_RAM, buffer), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_NO_RAM), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(prod_error_kind, NVM_E_REQ_FAILED);

    /* Invalidated on request: no defaults, no error. */
    fill(ram_plain, 8u, 1u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, NULL_PTR), E_OK);
    (void)pump();
    UT_REQUIRE_EQ(NvM_InvalidateNvBlock(B_PLAIN), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(store[NV(B_PLAIN, 0)].state, SLOT_INVALID);
    prod_error_calls = 0;
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PLAIN, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_NV_INVALIDATED);
    UT_CHECK_EQ(prod_error_calls, 0);
    UT_CHECK_EQ(ram_plain[0], 1);                       /* RAM content untouched */

    /* Explicit restore of the defaults. */
    UT_REQUIRE_EQ(NvM_RestoreBlockDefaults(B_PLAIN, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_MEM(ram_plain, rom_plain, 8u);
    (void)memset(buffer, 0, sizeof(buffer));
    UT_REQUIRE_EQ(NvM_RestoreBlockDefaults(B_PLAIN, buffer), E_OK);
    (void)pump();
    UT_CHECK_MEM(buffer, rom_plain, 8u);
    init_cb_calls = 0;
    UT_REQUIRE_EQ(NvM_RestorePRAMBlockDefaults(B_CRC16), E_OK);
    (void)pump();
    UT_CHECK_EQ(init_cb_calls, 1);
    UT_CHECK_EQ(init_cb_request, NVM_INIT_RESTORE_BLOCK_DEFAULTS);
    UT_CHECK_EQ(ram_crc16[0], 0x5A);
}

static void test_redundant_block(void)
{
    setup();
    fill(ram_redundant, 16u, 0x30u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_REDUNDANT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_OK);
    UT_CHECK_EQ(write_count, 2);
    UT_CHECK_MEM(store[NV(B_REDUNDANT, 0)].data, store[NV(B_REDUNDANT, 1)].data, 20u);
    UT_CHECK_MEM(store[NV(B_REDUNDANT, 0)].data, ram_redundant, 16u);

    /* First copy damaged: the second one is used, loss of redundancy is reported. */
    store[NV(B_REDUNDANT, 0)].data[0] ^= 0xFFu;
    (void)memset(ram_redundant, 0, sizeof(ram_redundant));
    reset_counters();
    UT_REQUIRE_EQ(NvM_ReadBlock(B_REDUNDANT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_OK);
    UT_CHECK_EQ(ram_redundant[15], 0x3F);
    UT_CHECK_EQ(prod_error_calls, 1);
    UT_CHECK_EQ(prod_error_kind, NVM_E_LOSS_OF_REDUNDANCY);

    /* WriteAll repairs the defective copy although the RAM block is unchanged. */
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_OK);
    UT_CHECK_MEM(store[NV(B_REDUNDANT, 0)].data, store[NV(B_REDUNDANT, 1)].data, 20u);
    UT_CHECK_EQ(store[NV(B_REDUNDANT, 0)].data[0], 0x30);
    reset_counters();
    NvM_WriteAll();                                     /* nothing left to repair */
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_BLOCK_SKIPPED);

    /* Both copies damaged: defaults. */
    store[NV(B_REDUNDANT, 0)].data[1] ^= 0xFFu;
    store[NV(B_REDUNDANT, 1)].data[2] ^= 0xFFu;
    UT_REQUIRE_EQ(NvM_ReadBlock(B_REDUNDANT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(ram_redundant, rom_redundant, 16u);

    /* Both copies invalidated. */
    UT_REQUIRE_EQ(NvM_InvalidateNvBlock(B_REDUNDANT), E_OK);
    (void)pump();
    UT_CHECK_EQ(store[NV(B_REDUNDANT, 0)].state, SLOT_INVALID);
    UT_CHECK_EQ(store[NV(B_REDUNDANT, 1)].state, SLOT_INVALID);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_REDUNDANT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_NV_INVALIDATED);

    /* One copy cannot be written: still OK, redundancy lost. */
    fill(ram_redundant, 16u, 0x50u);
    inject_fault(NV(B_REDUNDANT, 0), TRUE, MEMIF_JOB_FAILED, 1);
    reset_counters();
    UT_REQUIRE_EQ(NvM_WriteBlock(B_REDUNDANT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_OK);
    UT_CHECK_EQ(store[NV(B_REDUNDANT, 1)].data[0], 0x50);
    UT_CHECK_EQ(prod_error_kind, NVM_E_LOSS_OF_REDUNDANCY);

    /* No copy can be written. */
    inject_fault(NV(B_REDUNDANT, 0), TRUE, MEMIF_JOB_FAILED, 1);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_REDUNDANT, NULL_PTR), E_OK);
    NvM_MainFunction();
    memif_tick();
    inject_fault(NV(B_REDUNDANT, 1), TRUE, MEMIF_JOB_FAILED, 1);
    (void)pump();
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(prod_error_kind, NVM_E_REQ_FAILED);
}

static void test_dataset_block(void)
{
    uint8 index = 0xFFu;

    setup();
    UT_CHECK_EQ(NvM_GetDataIndex(B_DATASET, &index), E_OK);
    UT_CHECK_EQ(index, 0);

    fill(ram_dataset, 4u, 0x10u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_DATASET, NULL_PTR), E_OK);
    (void)pump();
    UT_REQUIRE_EQ(NvM_SetDataIndex(B_DATASET, 1u), E_OK);
    fill(ram_dataset, 4u, 0x20u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_DATASET, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(store[NV(B_DATASET, 0)].data[0], 0x10);
    UT_CHECK_EQ(store[NV(B_DATASET, 1)].data[0], 0x20);

    UT_REQUIRE_EQ(NvM_SetDataIndex(B_DATASET, 0u), E_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_DATASET, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_OK);
    UT_CHECK_EQ(ram_dataset[3], 0x13);
    UT_CHECK_EQ(NvM_GetDataIndex(B_DATASET, &index), E_OK);
    UT_CHECK_EQ(index, 0);

    /* Index 2 is the ROM data set: readable, not writable. */
    UT_REQUIRE_EQ(NvM_SetDataIndex(B_DATASET, 2u), E_OK);
    reset_counters();
    UT_REQUIRE_EQ(NvM_ReadBlock(B_DATASET, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_OK);
    UT_CHECK_MEM(ram_dataset, rom_dataset, 4u);
    UT_CHECK_EQ(read_count, 0);
    UT_CHECK_EQ(NvM_WriteBlock(B_DATASET, NULL_PTR), E_NOT_OK);
    UT_REQUIRE_EQ(NvM_RestoreBlockDefaults(B_DATASET, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_OK);

    /* A damaged NV data set is not replaced by defaults implicitly. */
    UT_REQUIRE_EQ(NvM_SetDataIndex(B_DATASET, 1u), E_OK);
    UT_CHECK_EQ(NvM_RestoreBlockDefaults(B_DATASET, NULL_PTR), E_NOT_OK);   /* index selects NV data */
    store[NV(B_DATASET, 1)].data[1] ^= 0x10u;
    UT_REQUIRE_EQ(NvM_ReadBlock(B_DATASET, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_INTEGRITY_FAILED);

    UT_CHECK_EQ(NvM_SetDataIndex(B_DATASET, 3u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_PARAM_BLOCK_DATA_IDX);
    UT_CHECK_EQ(NvM_SetDataIndex(B_PLAIN, 0u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_CONFIG);
    UT_CHECK_EQ(NvM_GetDataIndex(B_PLAIN, &index), E_NOT_OK);
    UT_CHECK_EQ(index, 0);
    UT_CHECK_EQ(NvM_GetDataIndex(B_DATASET, NULL_PTR), E_NOT_OK);
}

static void test_priorities_and_queues(void)
{
    uint8 a[8] = { 1 };
    uint8 b[6] = { 2 };
    uint8 c[4] = { 3 };
    uint8 d[4] = { 4 };

    setup();
    /* Two standard jobs, then an immediate one: the immediate job overtakes. */
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, a), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_NO_RAM, b), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_IMMEDIATE, c), E_OK);
    (void)pump();
    UT_CHECK_EQ(write_count, 3);
    UT_CHECK_EQ(write_log[0], NV(B_IMMEDIATE, 0));
    UT_CHECK_EQ(write_log[1], NV(B_PLAIN, 0));
    UT_CHECK_EQ(write_log[2], NV(B_NO_RAM, 0));

    /* A block with a pending request does not take another one. */
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, a), E_OK);
    UT_CHECK_EQ(NvM_WriteBlock(B_PLAIN, a), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_PENDING);
    UT_CHECK_EQ(NvM_ReadBlock(B_PLAIN, a), E_NOT_OK);
    UT_CHECK_EQ(NvM_SetRamBlockStatus(B_PLAIN, TRUE), E_NOT_OK);
    UT_CHECK_EQ(NvM_SetBlockProtection(B_PLAIN, TRUE), E_NOT_OK);
    (void)pump();

    /* Queue overflow: 4 standard entries. */
    Det_Init(NULL_PTR);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, a), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_NO_RAM, b), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_DATASET, c), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_NOT_RESISTANT, d), E_OK);
    UT_CHECK_EQ(NvM_WriteBlock(B_AUTO_VALIDATE, d), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    UT_CHECK_EQ(last_det_error(), NVM_E_QUEUE_FULL);
    UT_CHECK_EQ(status(B_AUTO_VALIDATE), NVM_REQ_OK);

    /* Cancel a queued job; the one in progress cannot be cancelled. */
    NvM_MainFunction();                                 /* B_PLAIN is being written now */
    UT_CHECK_EQ(NvM_CancelJobs(B_PLAIN), E_NOT_OK);
    UT_CHECK_EQ(NvM_CancelJobs(B_DATASET), E_OK);
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_CANCELED);
    UT_CHECK_EQ(NvM_CancelJobs(B_DATASET), E_NOT_OK);
    reset_counters();
    (void)pump();
    UT_CHECK_EQ(write_count, 3);
    UT_CHECK_EQ(write_log[0], NV(B_PLAIN, 0));
    UT_CHECK_EQ(write_log[1], NV(B_NO_RAM, 0));
    UT_CHECK_EQ(write_log[2], NV(B_NOT_RESISTANT, 0));
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_CANCELED);

    /* Erase is available for immediate blocks. */
    UT_REQUIRE_EQ(NvM_EraseNvBlock(B_IMMEDIATE), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_IMMEDIATE), NVM_REQ_OK);
    UT_CHECK_EQ(store[NV(B_IMMEDIATE, 0)].state, SLOT_INVALID);
    inject_fault(NV(B_IMMEDIATE, 0), TRUE, MEMIF_JOB_FAILED, 1);
    UT_REQUIRE_EQ(NvM_EraseNvBlock(B_IMMEDIATE), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_IMMEDIATE), NVM_REQ_NOT_OK);
}

static void test_write_protection(void)
{
    uint8 data[4] = { 9, 9, 9, 9 };

    setup();
    /* Configured write protection */
    UT_CHECK_EQ(NvM_WriteBlock(B_PROTECTED, data), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_WRITE_PROTECTED);
    UT_CHECK_EQ(NvM_InvalidateNvBlock(B_PROTECTED), E_NOT_OK);
    UT_REQUIRE_EQ(NvM_SetBlockProtection(B_PROTECTED, FALSE), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PROTECTED, data), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PROTECTED), NVM_REQ_OK);
    UT_REQUIRE_EQ(NvM_SetBlockProtection(B_PROTECTED, TRUE), E_OK);
    UT_CHECK_EQ(NvM_WriteBlock(B_PROTECTED, data), E_NOT_OK);

    /* Write once: the state of the NV block has to be known first. */
    UT_CHECK_EQ(NvM_WriteBlock(B_WRITE_ONCE, data), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_WRITE_ONCE_STATUS_UNKNOWN);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_WRITE_ONCE, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_WRITE_ONCE), NVM_REQ_INTEGRITY_FAILED);     /* never written */
    UT_REQUIRE_EQ(NvM_WriteBlock(B_WRITE_ONCE, data), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_WRITE_ONCE), NVM_REQ_OK);
    UT_CHECK_EQ(NvM_WriteBlock(B_WRITE_ONCE, data), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_WRITE_PROTECTED);
    UT_CHECK_EQ(NvM_SetBlockProtection(B_WRITE_ONCE, FALSE), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_CONFIG);

    /* After a restart a valid write-once block is protected as soon as it has been read. */
    NvM_Init(&nvm_config);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_WRITE_ONCE, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_WRITE_ONCE), NVM_REQ_OK);
    UT_CHECK_EQ(ram_write_once[0], 9);
    UT_CHECK_EQ(NvM_WriteBlock(B_WRITE_ONCE, data), E_NOT_OK);

    /* Locked blocks */
    NvM_SetBlockLockStatus(B_PLAIN, TRUE);
    UT_CHECK_EQ(NvM_WriteBlock(B_PLAIN, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), NVM_E_BLOCK_LOCKED);
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_PLAIN, TRUE), E_OK);
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_BLOCK_SKIPPED);
    NvM_SetBlockLockStatus(B_PLAIN, FALSE);
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
}

static void test_read_all_first_start_and_restart(void)
{
    setup();
    /* Blank device */
    NvM_ReadAll();
    UT_CHECK_EQ(status(0u), NVM_REQ_PENDING);
    UT_CHECK_EQ(bswm_job_calls, 1);
    UT_CHECK_EQ(bswm_job_request, NVM_READ_ALL);
    UT_CHECK_EQ(bswm_job_mode, NVM_REQ_PENDING);
    (void)pump();
    UT_CHECK_EQ(status(0u), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(multi_cb_calls, 1);
    UT_CHECK_EQ(multi_cb_request, NVM_READ_ALL);
    UT_CHECK_EQ(multi_cb_result, NVM_REQ_NOT_OK);
    UT_CHECK_EQ(bswm_job_calls, 2);
    UT_CHECK_EQ(bswm_job_mode, NVM_REQ_NOT_OK);

    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_INTEGRITY_FAILED);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(ram_plain, rom_plain, 8u);
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(init_cb_request, NVM_INIT_READ_ALL_BLOCK);
    UT_CHECK_EQ(single_cb_request, NVM_READ_ALL_BLOCK);
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_BLOCK_SKIPPED);          /* not selected */
    UT_CHECK_EQ(status(B_IMMEDIATE), NVM_REQ_BLOCK_SKIPPED);
    UT_CHECK_EQ(status(B_WRITE_ONCE), NVM_REQ_INTEGRITY_FAILED);    /* no defaults */
    UT_CHECK_EQ(status(B_NO_RAM), NVM_REQ_BLOCK_SKIPPED);
    UT_CHECK_EQ(status(B_EXPLICIT), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(app_mirror, rom_explicit, 6u);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_RESTORED_DEFAULTS);

    /* The application changes two blocks, shutdown stores everything that changed. */
    fill(ram_plain, 8u, 0x10u);
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_PLAIN, TRUE), E_OK);
    fill(app_mirror, 6u, 0x60u);
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_EXPLICIT, TRUE), E_OK);
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);
    UT_CHECK_EQ(multi_cb_request, NVM_WRITE_ALL);
    UT_CHECK_EQ(multi_cb_result, NVM_REQ_OK);
    UT_CHECK_EQ(bswm_job_request, NVM_WRITE_ALL);
    UT_CHECK_EQ(bswm_job_mode, NVM_REQ_OK);
    /* plain, crc16, redundant (2 copies), explicit, not resistant, config ID (2 copies, last) */
    UT_CHECK_EQ(write_count, 8);
    UT_CHECK_EQ(write_log[0], NV(B_PLAIN, 0));
    UT_CHECK_EQ(write_log[6], NV(B_CONFIG_ID, 0));
    UT_CHECK_EQ(write_log[7], NV(B_CONFIG_ID, 1));
    UT_CHECK_EQ(store[NV(B_CONFIG_ID, 0)].data[0], 0x12);
    UT_CHECK_EQ(store[NV(B_CONFIG_ID, 0)].data[1], 0x34);
    UT_CHECK_EQ(status(B_PROTECTED), NVM_REQ_BLOCK_SKIPPED);
    UT_CHECK_EQ(status(B_AUTO_VALIDATE), NVM_REQ_BLOCK_SKIPPED);    /* RAM block never validated */
    UT_CHECK_EQ(status(B_DATASET), NVM_REQ_BLOCK_SKIPPED);          /* untouched: not selected  */

    /* A second WriteAll has nothing to do. */
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(write_count, 0);
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_BLOCK_SKIPPED);

    /* Restart: everything comes back from NV memory. */
    clear_ram();
    reset_counters();
    NvM_Init(&nvm_config);
    NvM_ReadAll();
    (void)pump();
    UT_CHECK_EQ(status(0u), NVM_REQ_NOT_OK);                        /* write-once block still empty */
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(ram_plain[7], 0x17);
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(ram_crc16[0], 0x5A);
    UT_CHECK_EQ(status(B_REDUNDANT), NVM_REQ_OK);
    UT_CHECK_MEM(ram_redundant, rom_redundant, 16u);
    UT_CHECK_EQ(status(B_EXPLICIT), NVM_REQ_OK);
    UT_CHECK_EQ(app_mirror[5], 0x65);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_OK);
    UT_CHECK_EQ(init_cb_calls, 0);
    UT_CHECK_EQ(read_count, 7);                                     /* 7 selected blocks, 1 copy each */

    /* With all blocks readable ReadAll reports OK. */
    {
        uint8 once[4] = { 1, 2, 3, 4 };

        UT_REQUIRE_EQ(NvM_WriteBlock(B_WRITE_ONCE, once), E_OK);
        (void)pump();
        NvM_Init(&nvm_config);
        NvM_ReadAll();
        (void)pump();
        UT_CHECK_EQ(status(0u), NVM_REQ_OK);
        UT_CHECK_EQ(multi_cb_result, NVM_REQ_OK);
        UT_CHECK_EQ(ram_write_once[3], 4);
    }
}

static void test_changed_configuration_id(void)
{
    setup();
    NvM_ReadAll();
    (void)pump();
    fill(ram_plain, 8u, 0x10u);
    (void)NvM_SetRamBlockStatus(B_PLAIN, TRUE);
    fill(ram_not_resistant, 4u, 0x70u);
    (void)NvM_SetRamBlockStatus(B_NOT_RESISTANT, TRUE);
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(store[NV(B_NOT_RESISTANT, 0)].data[0], 0x70);

    /* New software without dynamic configuration: the mismatch is only recorded. */
    clear_ram();
    NvM_Init(&nvm_config_new_id);
    NvM_ReadAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_OK);
    UT_CHECK_EQ(ram_not_resistant[0], 0x70);
    UT_CHECK_EQ(status(0u), NVM_REQ_NOT_OK);

    /* New software with dynamic configuration: non-resistant blocks get their defaults. */
    clear_ram();
    reset_counters();
    NvM_Init(&nvm_config_dynamic);
    NvM_ReadAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(ram_plain[0], 0x10);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(ram_not_resistant, rom_not_resistant, 4u);

    /* WriteAll stores the new configuration ID; the next start is a normal one. */
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(store[NV(B_CONFIG_ID, 0)].data[1], 0x35);
    UT_CHECK_EQ(store[NV(B_NOT_RESISTANT, 0)].data[0], 0xE0);
    NvM_Init(&nvm_config_dynamic);
    NvM_ReadAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_OK);
}

static void test_write_all_details(void)
{
    uint8 imm[4] = { 7, 7, 7, 7 };

    setup();
    NvM_ReadAll();
    (void)pump();

    /* Retry: one failure is absorbed by the configured retry of B_CRC16. */
    inject_fault(NV(B_CRC16, 0), TRUE, MEMIF_JOB_FAILED, 1);
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);

    /* Two failures exceed it: the block and the request fail, the others are written. */
    (void)NvM_SetRamBlockStatus(B_CRC16, TRUE);
    (void)NvM_SetRamBlockStatus(B_PLAIN, TRUE);
    inject_fault(NV(B_CRC16, 0), TRUE, MEMIF_JOB_FAILED, 2);
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(status(0u), NVM_REQ_NOT_OK);
    UT_CHECK_EQ(prod_error_block, B_CRC16);
    UT_CHECK_EQ(prod_error_kind, NVM_E_REQ_FAILED);
    /* The block is still marked as changed and is written by the next WriteAll. */
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(write_count, 1);

    /* Cancel: the block in progress is completed, the rest is cancelled. */
    (void)NvM_SetRamBlockStatus(B_PLAIN, TRUE);
    (void)NvM_SetRamBlockStatus(B_CRC16, TRUE);
    (void)NvM_SetRamBlockStatus(B_NOT_RESISTANT, TRUE);
    reset_counters();
    NvM_WriteAll();
    NvM_MainFunction();                                 /* B_PLAIN is being written */
    NvM_CancelWriteAll();
    (void)pump();
    UT_CHECK_EQ(status(0u), NVM_REQ_CANCELED);
    UT_CHECK_EQ(multi_cb_result, NVM_REQ_CANCELED);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_CANCELED);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_CANCELED);
    UT_CHECK_EQ(write_count, 1);
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_OK);

    /* Single-block jobs queued before WriteAll run first; an immediate job that
     * arrives during WriteAll is served between two blocks.                      */
    (void)NvM_SetRamBlockStatus(B_PLAIN, TRUE);
    (void)NvM_SetRamBlockStatus(B_CRC16, TRUE);
    reset_counters();
    UT_REQUIRE_EQ(NvM_WriteBlock(B_NOT_RESISTANT, NULL_PTR), E_OK);
    NvM_WriteAll();
    NvM_MainFunction();                                 /* B_NOT_RESISTANT (queued job) */
    memif_tick();
    NvM_MainFunction();                                 /* WriteAll starts with B_PLAIN */
    UT_CHECK_EQ(NvM_WriteBlock(B_CRC16, NULL_PTR), E_NOT_OK);       /* part of the running WriteAll */
    UT_REQUIRE_EQ(NvM_WriteBlock(B_IMMEDIATE, imm), E_OK);
    (void)pump();
    UT_CHECK_EQ(write_count, 4);
    UT_CHECK_EQ(write_log[0], NV(B_NOT_RESISTANT, 0));
    UT_CHECK_EQ(write_log[1], NV(B_PLAIN, 0));
    UT_CHECK_EQ(write_log[2], NV(B_IMMEDIATE, 0));
    UT_CHECK_EQ(write_log[3], NV(B_CRC16, 0));
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);

    /* A second multi-block request is ignored while one is pending. */
    NvM_WriteAll();
    NvM_ReadAll();
    (void)pump();
    UT_CHECK_EQ(multi_cb_request, NVM_WRITE_ALL);
}

static void test_explicit_synchronisation(void)
{
    uint8 expected[6];

    setup();
    fill(app_mirror, 6u, 0x80u);
    fill(expected, 6u, 0x80u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_EXPLICIT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_EXPLICIT), NVM_REQ_OK);
    UT_CHECK_EQ(sync_write_calls, 1);
    UT_CHECK_MEM(store[NV(B_EXPLICIT, 0)].data, expected, 6u);

    (void)memset(app_mirror, 0, sizeof(app_mirror));
    UT_REQUIRE_EQ(NvM_ReadBlock(B_EXPLICIT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_EXPLICIT), NVM_REQ_OK);
    UT_CHECK_EQ(sync_read_calls, 1);
    UT_CHECK_MEM(app_mirror, expected, 6u);

    UT_REQUIRE_EQ(NvM_RestoreBlockDefaults(B_EXPLICIT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_MEM(app_mirror, rom_explicit, 6u);

    /* The application refuses the copy. */
    sync_result = E_NOT_OK;
    UT_REQUIRE_EQ(NvM_WriteBlock(B_EXPLICIT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_EXPLICIT), NVM_REQ_NOT_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_EXPLICIT, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_EXPLICIT), NVM_REQ_NOT_OK);
}

static void test_memory_stack_not_ready(void)
{
    uint8 data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };

    setup();
    /* The memory stack is still busy with its start-up: NvM waits. */
    busy_internal_ticks = 5;
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, data), E_OK);
    NvM_MainFunction();
    NvM_MainFunction();
    UT_CHECK_EQ(op_count, 0);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_PENDING);
    UT_CHECK(pump() >= 5);
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_OK);
    UT_CHECK_EQ(op_count, 1);

    /* A rejected request counts as a failed attempt (no retries configured). */
    reject_requests = 1;
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PLAIN, data), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_PLAIN), NVM_REQ_NOT_OK);
    /* With a retry configured the second attempt succeeds. */
    reject_requests = 1;
    fill(ram_crc16, 10u, 1u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_CRC16, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
    reject_requests = 1;
    UT_REQUIRE_EQ(NvM_ReadBlock(B_CRC16, NULL_PTR), E_OK);
    (void)pump();
    UT_CHECK_EQ(status(B_CRC16), NVM_REQ_OK);
}

static void test_validate_all_and_ram_status(void)
{
    setup();
    fill(ram_auto_validate, 4u, 0x40u);
    NvM_ValidateAll();
    UT_CHECK_EQ(status(0u), NVM_REQ_PENDING);
    (void)pump();
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);
    UT_CHECK_EQ(multi_cb_request, NVM_VALIDATE_ALL);
    UT_CHECK_EQ(status(B_AUTO_VALIDATE), NVM_REQ_OK);

    /* Only the validated block is written. */
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(write_count, 1);
    UT_CHECK_EQ(write_log[0], NV(B_AUTO_VALIDATE, 0));
    UT_CHECK_EQ(store[NV(B_AUTO_VALIDATE, 0)].data[0], 0x40);

    /* SetRamBlockStatus(TRUE) marks a block for WriteAll, FALSE takes it out again. */
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_PLAIN, TRUE), E_OK);
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_NOT_RESISTANT, TRUE), E_OK);
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_NOT_RESISTANT, FALSE), E_OK);
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(write_count, 1);
    UT_CHECK_EQ(write_log[0], NV(B_PLAIN, 0));
    UT_CHECK_EQ(status(B_NOT_RESISTANT), NVM_REQ_BLOCK_SKIPPED);

    /* A read request invalidates the RAM block until the data has arrived. */
    UT_REQUIRE_EQ(NvM_SetRamBlockStatus(B_PLAIN, TRUE), E_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PLAIN, NULL_PTR), E_OK);
    (void)pump();
    reset_counters();
    NvM_WriteAll();
    (void)pump();
    UT_CHECK_EQ(write_count, 0);
}

int main(void)
{
    UT_RUN(test_init_and_development_errors);
    UT_RUN(test_write_and_read_native);
    UT_RUN(test_crc_block);
    UT_RUN(test_defaults_and_invalidated_blocks);
    UT_RUN(test_redundant_block);
    UT_RUN(test_dataset_block);
    UT_RUN(test_priorities_and_queues);
    UT_RUN(test_write_protection);
    UT_RUN(test_read_all_first_start_and_restart);
    UT_RUN(test_changed_configuration_id);
    UT_RUN(test_write_all_details);
    UT_RUN(test_explicit_synchronisation);
    UT_RUN(test_memory_stack_not_ready);
    UT_RUN(test_validate_all_and_ram_status);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
