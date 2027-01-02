/* End-to-end test of the memory stack: NvM -> MemIf -> Fee -> Fls -> simulated NOR flash. */
#include "NvM.h"
#include "NvM_Cfg.h"
#include "MemIf.h"
#include "MemIf_Cfg.h"
#include "Fee.h"
#include "Fee_Cfg.h"
#include "Fls.h"
#include "Fls_Cfg.h"
#include "Fls_Hw_Sim.h"
#include "BswM_NvM.h"
#include "Crc.h"
#include "Det.h"
#include "MemStack_App.h"
#include "utest.h"

#define B_CONFIG_ID     NvMConf_NvMBlockDescriptor_ConfigId
#define B_ODOMETER      NvMConf_NvMBlockDescriptor_Odometer
#define B_CALIBRATION   NvMConf_NvMBlockDescriptor_Calibration
#define B_DTC_MEMORY    NvMConf_NvMBlockDescriptor_DtcMemory
#define B_CRASH_RECORD  NvMConf_NvMBlockDescriptor_CrashRecord
#define B_PROFILE       NvMConf_NvMBlockDescriptor_Profile
#define B_VIN           NvMConf_NvMBlockDescriptor_Vin
#define NUM_BLOCKS      7u

#define FEE_SECTOR_SIZE 1024u

/* ------------------------------------------------------------------------- */
/* Callbacks referenced by the configuration, BswM stubs                      */
/* ------------------------------------------------------------------------- */

static int                       init_dtc_calls;
static int                       multi_calls;
static NvM_MultiBlockRequestType multi_request;
static NvM_RequestResultType     multi_result;
static int                       prod_errors[NUM_BLOCKS + 1u];     /* reports per block */
static NvM_ProductionErrorType   prod_error_kind[NUM_BLOCKS + 1u]; /* last report per block */

Std_ReturnType App_InitDtcMemory(NvM_InitBlockRequestType InitBlockRequest)
{
    (void)InitBlockRequest;
    init_dtc_calls++;
    (void)memset(App_DtcMemory, 0, sizeof(App_DtcMemory));
    return E_OK;
}

Std_ReturnType App_MultiBlockJobEnd(NvM_MultiBlockRequestType MultiBlockRequest, NvM_RequestResultType JobResult)
{
    multi_calls++;
    multi_request = MultiBlockRequest;
    multi_result  = JobResult;
    return E_OK;
}

void App_ProductionError(NvM_BlockIdType BlockId, NvM_ProductionErrorType Error)
{
    prod_errors[BlockId]++;
    prod_error_kind[BlockId] = Error;
}

void BswM_NvM_CurrentBlockMode(NvM_BlockIdType Block, NvM_RequestResultType CurrentBlockMode)
{
    (void)Block;
    (void)CurrentBlockMode;
}

void BswM_NvM_CurrentJobMode(NvM_MultiBlockRequestType MultiBlockRequest, NvM_RequestResultType CurrentJobMode)
{
    (void)MultiBlockRequest;
    (void)CurrentJobMode;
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

static boolean nvm_pending(void)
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

/* One scheduling cycle of the memory stack, upper layer first. */
static void cycle(void)
{
    NvM_MainFunction();
    Fee_MainFunction();
    Fls_MainFunction();
}

/* Runs the stack until all requests are done; returns the number of cycles. */
static int run(void)
{
    int cycles = 0;

    while (((nvm_pending() == TRUE) || (Fee_GetStatus() != MEMIF_IDLE)) && (cycles < 100000)) {
        cycle();
        cycles++;
    }
    return cycles;
}

/* Power-on: the RAM content is lost, the flash image is kept; ends with NvM_ReadAll. */
static void boot(void)
{
    Fls_Hw_Sim_PowerOn();
    (void)memset(App_Odometer, 0xEE, sizeof(App_Odometer));
    (void)memset(App_Calibration, 0xEE, sizeof(App_Calibration));
    (void)memset(App_DtcMemory, 0xEE, sizeof(App_DtcMemory));
    (void)memset(App_CrashRecord, 0xEE, sizeof(App_CrashRecord));
    (void)memset(App_Profile, 0xEE, sizeof(App_Profile));
    (void)memset(App_Vin, 0xEE, sizeof(App_Vin));

    Fls_Init(&Fls_Config);
    Fee_Init(&Fee_Config);
    NvM_Init(&NvM_Config);
    NvM_ReadAll();
    (void)run();
}

/* Blank flash device and first start. */
static void first_start(void)
{
    Det_Init(NULL_PTR);
    Fls_Hw_Sim_Reset();
    Fls_Hw_Sim_SetPageSize(FLS_CFG_PAGE_SIZE);
    init_dtc_calls = 0;
    multi_calls    = 0;
    (void)memset(prod_errors, 0, sizeof(prod_errors));
    boot();
}

static void shutdown(void)
{
    NvM_WriteAll();
    (void)run();
}

static void set_odometer(uint32 value)
{
    App_Odometer[0] = (uint8)(value >> 24u);
    App_Odometer[1] = (uint8)(value >> 16u);
    App_Odometer[2] = (uint8)(value >> 8u);
    App_Odometer[3] = (uint8)value;
}

static uint32 get_odometer(void)
{
    return ((uint32)App_Odometer[0] << 24u) | ((uint32)App_Odometer[1] << 16u) |
           ((uint32)App_Odometer[2] << 8u) | App_Odometer[3];
}

static void fill(uint8* buffer, uint16 length, uint8 seed)
{
    uint16 i;

    for (i = 0u; i < length; i++) {
        buffer[i] = (uint8)(seed + (uint8)(i * 3u));
    }
}

static boolean holds(const uint8* buffer, uint16 length, uint8 seed)
{
    uint8 expected[128];

    fill(expected, length, seed);
    return (boolean)(memcmp(buffer, expected, length) == 0);
}

/* Stores the odometer with a single-block request and returns its result. */
static NvM_RequestResultType store_odometer(uint32 value)
{
    NvM_RequestResultType retVal;
    set_odometer(value);
    if (NvM_WriteBlock(B_ODOMETER, NULL_PTR) != E_OK) {
        retVal = NVM_REQ_NOT_OK;
    } else {
        (void)run();
        retVal = status(B_ODOMETER);
    }

    return retVal;
}

/* Start of the active Fee sector in the flash image. */
static uint32 active_sector(void)
{
    const uint8* image = Fls_Hw_Sim_GetImage();
    uint32 best = 0u;
    uint32 best_sequence = 0u;
    uint32 base;

    for (base = 0u; base < (2u * FEE_SECTOR_SIZE); base += FEE_SECTOR_SIZE) {
        uint32 sequence = ((uint32)image[base + 8u] << 24u) | ((uint32)image[base + 9u] << 16u) |
                          ((uint32)image[base + 10u] << 8u) | image[base + 11u];

        if ((memcmp(&image[base], "FEES", 4u) == 0) && (memcmp(&image[base + 16u], "ACTV", 4u) == 0) &&
            (sequence >= best_sequence)) {
            best          = base;
            best_sequence = sequence;
        }
    }
    return best;
}

/* Offset of the data of the newest Fee record of a block in the flash image (0 = not found). */
static uint32 find_record_data(uint16 fee_block)
{
    const uint8* image = Fls_Hw_Sim_GetImage();
    uint32 base = active_sector();
    uint32 offset;
    uint32 found = 0u;

    for (offset = 24u; offset < (FEE_SECTOR_SIZE - 16u); offset += 8u) {
        const uint8* header = &image[base + offset];

        if ((header[0] == 0x52u) && (header[1] == 0x01u) && (header[2] == (uint8)(fee_block >> 8u)) &&
            (header[3] == (uint8)fee_block)) {
            found = base + offset + 16u;
        }
    }
    return found;
}

/* Writes generation A of the application data and stores it. */
static void store_generation_a(void)
{
    set_odometer(1000u);
    fill(App_Calibration, APP_CALIBRATION_LENGTH, 0xA0u);
    fill(App_DtcMemory, APP_DTC_MEMORY_LENGTH, 0xB0u);
    UT_CHECK_EQ(NvM_SetRamBlockStatus(B_ODOMETER, TRUE), E_OK);
    UT_CHECK_EQ(NvM_SetRamBlockStatus(B_CALIBRATION, TRUE), E_OK);
    UT_CHECK_EQ(NvM_SetRamBlockStatus(B_DTC_MEMORY, TRUE), E_OK);
    shutdown();
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);
}

static void check_generation_a_except_odometer(void)
{
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);
    UT_CHECK(holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xA0u) == TRUE);
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_OK);
    UT_CHECK(holds(App_DtcMemory, APP_DTC_MEMORY_LENGTH, 0xB0u) == TRUE);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void test_first_start_loads_defaults(void)
{
    first_start();

    /* NvM_ReadAll was requested while the Fee was still scanning the flash. */
    UT_CHECK_EQ(status(0u), NVM_REQ_NOT_OK);                /* blank device: nothing could be read */
    UT_CHECK_EQ(multi_calls, 1);
    UT_CHECK_EQ(multi_request, NVM_READ_ALL);
    UT_CHECK_EQ(multi_result, NVM_REQ_NOT_OK);

    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_INTEGRITY_FAILED);
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(get_odometer(), 0);
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(App_Calibration, App_CalibrationDefault, APP_CALIBRATION_LENGTH);
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(init_dtc_calls, 1);
    UT_CHECK_EQ(App_DtcMemory[99], 0);
    UT_CHECK_EQ(status(B_CRASH_RECORD), NVM_REQ_INTEGRITY_FAILED);      /* no defaults */
    UT_CHECK_EQ(status(B_PROFILE), NVM_REQ_BLOCK_SKIPPED);
    UT_CHECK_EQ(status(B_VIN), NVM_REQ_INTEGRITY_FAILED);

    /* Reading alone does not touch the flash. */
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 0);
    UT_CHECK_EQ(Fls_Hw_Sim_GetProgrammedBytes(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_shutdown_and_restart(void)
{
    static const uint8 vin[APP_VIN_LENGTH] = "WAUZZZ8V0JA000001";

    first_start();
    store_generation_a();                       /* defaults of the first start + generation A */
    UT_CHECK_EQ(multi_request, NVM_WRITE_ALL);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 4);  /* one logical sector formatted */

    (void)memcpy(App_Vin, vin, APP_VIN_LENGTH);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_VIN, NULL_PTR), E_OK);
    (void)run();
    UT_CHECK_EQ(status(B_VIN), NVM_REQ_OK);

    boot();
    UT_CHECK_EQ(status(0u), NVM_REQ_NOT_OK);     /* the crash record was never written */
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);
    UT_CHECK_EQ(get_odometer(), 1000);
    check_generation_a_except_odometer();
    UT_CHECK_EQ(status(B_VIN), NVM_REQ_OK);
    UT_CHECK_MEM(App_Vin, vin, APP_VIN_LENGTH);
    UT_CHECK_EQ(status(B_CRASH_RECORD), NVM_REQ_INTEGRITY_FAILED);

    /* The VIN is write-once: protected from now on. */
    UT_CHECK_EQ(NvM_WriteBlock(B_VIN, NULL_PTR), E_NOT_OK);

    /* Nothing changed: a shutdown writes nothing. */
    {
        uint32 programmed = Fls_Hw_Sim_GetProgrammedBytes();

        shutdown();
        UT_CHECK_EQ(status(0u), NVM_REQ_OK);
        UT_CHECK_EQ(Fls_Hw_Sim_GetProgrammedBytes(), programmed);
    }

    /* Once every ReadAll block holds data the start-up result is OK. */
    fill(App_CrashRecord, APP_CRASH_RECORD_LENGTH, 0xC0u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_CRASH_RECORD, NULL_PTR), E_OK);
    (void)run();
    boot();
    UT_CHECK_EQ(status(0u), NVM_REQ_OK);
    UT_CHECK(holds(App_CrashRecord, APP_CRASH_RECORD_LENGTH, 0xC0u) == TRUE);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);     /* the rejected VIN write */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 0);
}

static void test_crc_corruption_falls_back_to_defaults(void)
{
    uint8 raw[8];
    uint32 position;

    /* (a) Bit flip in the flash: detected by the Fee record checksum. */
    first_start();
    store_generation_a();
    position = find_record_data(FeeConf_FeeBlockConfiguration_Odometer);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 1u] ^= 0x20u;
    prod_errors[B_ODOMETER] = 0;
    boot();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(get_odometer(), 0);
    UT_CHECK_EQ(prod_errors[B_ODOMETER], 1);
    UT_CHECK_EQ(prod_error_kind[B_ODOMETER], NVM_E_INTEGRITY_FAILED);
    check_generation_a_except_odometer();

    /* The defaults are stored again by the next shutdown. */
    shutdown();
    boot();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);
    UT_CHECK_EQ(get_odometer(), 0);

    /* (b) A block that is intact for the Fee but carries a wrong NvM CRC. */
    raw[0] = 0x00u; raw[1] = 0x01u; raw[2] = 0x02u; raw[3] = 0x03u;
    raw[4] = 0xDEu; raw[5] = 0xADu; raw[6] = 0xBEu; raw[7] = 0xEFu;
    UT_REQUIRE_EQ(Fee_Write(FeeConf_FeeBlockConfiguration_Odometer, raw), E_OK);
    (void)run();
    UT_REQUIRE_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    prod_errors[B_ODOMETER] = 0;
    boot();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(get_odometer(), 0);
    UT_CHECK_EQ(prod_errors[B_ODOMETER], 1);
    UT_CHECK_EQ(prod_error_kind[B_ODOMETER], NVM_E_INTEGRITY_FAILED);
    check_generation_a_except_odometer();

    /* (c) A block with defaults from a callback. */
    position = find_record_data(FeeConf_FeeBlockConfiguration_DtcMemory);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 50u] ^= 0x01u;
    init_dtc_calls = 0;
    boot();
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(init_dtc_calls, 1);
    UT_CHECK_EQ(App_DtcMemory[50], 0);
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);
}

static void test_redundant_block_recovery(void)
{
    uint32 position;

    first_start();
    store_generation_a();

    /* Damage the first copy: the second one is used. */
    position = find_record_data(FeeConf_FeeBlockConfiguration_Calibration_0);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 3u] ^= 0x80u;
    prod_errors[B_CALIBRATION] = 0;
    boot();
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);
    UT_CHECK(holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xA0u) == TRUE);
    UT_CHECK_EQ(prod_errors[B_CALIBRATION], 1);
    UT_CHECK_EQ(prod_error_kind[B_CALIBRATION], NVM_E_LOSS_OF_REDUNDANCY);

    /* The shutdown repairs the first copy although the data did not change ... */
    shutdown();
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);

    /* ... so the block survives the loss of the second copy as well. */
    position = find_record_data(FeeConf_FeeBlockConfiguration_Calibration_1);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 7u] ^= 0x80u;
    prod_errors[B_CALIBRATION] = 0;
    boot();
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);
    UT_CHECK(holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xA0u) == TRUE);
    UT_CHECK_EQ(prod_errors[B_CALIBRATION], 0);  /* first copy is fine: nothing to report */

    /* Both copies damaged: ROM defaults. */
    position = find_record_data(FeeConf_FeeBlockConfiguration_Calibration_0);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 3u] ^= 0x80u;
    boot();
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_MEM(App_Calibration, App_CalibrationDefault, APP_CALIBRATION_LENGTH);
    UT_CHECK_EQ(prod_error_kind[B_CALIBRATION], NVM_E_INTEGRITY_FAILED);
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);
    UT_CHECK_EQ(get_odometer(), 1000);
}

static void test_garbage_collection_under_many_rewrites(void)
{
    uint32 value;

    first_start();
    store_generation_a();

    for (value = 1001u; value <= 1400u; value++) {
        UT_REQUIRE_EQ(store_odometer(value), NVM_REQ_OK);
        if ((value % 16u) == 0u) {
            fill(App_DtcMemory, APP_DTC_MEMORY_LENGTH, (uint8)value);
            UT_REQUIRE_EQ(NvM_WriteBlock(B_DTC_MEMORY, NULL_PTR), E_OK);
            (void)run();
            UT_REQUIRE_EQ(status(B_DTC_MEMORY), NVM_REQ_OK);
        }
        if ((value % 97u) == 0u) {
            boot();                              /* power cycles in between */
            UT_REQUIRE_EQ(get_odometer(), value);
        }
    }
    /* 400 odometer records alone are 12800 bytes in 1024 byte sectors. */
    UT_CHECK(Fls_Hw_Sim_GetEraseCount() > 40u);

    boot();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);
    UT_CHECK_EQ(get_odometer(), 1400);
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_OK);
    UT_CHECK(holds(App_DtcMemory, APP_DTC_MEMORY_LENGTH, (uint8)1392u) == TRUE);
    UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);
    UT_CHECK(holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xA0u) == TRUE);
    UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 0);
}

/* After a power loss: restart, check that nothing but the odometer may differ, and that the
 * stack still stores data.                                                                  */
static void check_recovery_after_power_loss(boolean write_completed)
{
    boot();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);         /* never defaults, never garbage */
    if (write_completed == TRUE) {
        UT_CHECK_EQ(get_odometer(), 2000);
    } else {
        UT_CHECK((get_odometer() == 1000u) || (get_odometer() == 2000u));
    }
    check_generation_a_except_odometer();

    UT_CHECK_EQ(store_odometer(3000u), NVM_REQ_OK);
    boot();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);
    UT_CHECK_EQ(get_odometer(), 3000);
    check_generation_a_except_odometer();
}

static void test_power_loss_during_write(void)
{
    uint32 cut;
    boolean completed = FALSE;

    /* The power fails after 0, 1, 2, ... programmed bytes of the new odometer record. */
    for (cut = 0u; (cut < 200u) && (completed == FALSE); cut++) {
        NvM_RequestResultType result;

        first_start();
        store_generation_a();
        Fls_Hw_Sim_PowerLossAfterProgramBytes(cut);
        result    = store_odometer(2000u);
        completed = (boolean)(Fls_Hw_Sim_IsPowerLost() == FALSE);
        UT_CHECK_EQ(result, (completed == TRUE) ? NVM_REQ_OK : NVM_REQ_NOT_OK);

        check_recovery_after_power_loss(completed);
        if (Fls_Hw_Sim_GetViolationCount() != 0u) {
            UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
            break;
        }
    }
    UT_CHECK(completed == TRUE);
    UT_CHECK_EQ(cut, 32u + 1u);                  /* header 16 + data 8 + commit 8 bytes */
}

/* Number of odometer writes one Fee sector takes between two swaps (measured once). */
static int writes_per_sector;

/* Brings the Fee into the state where the next odometer write has to swap sectors. */
static void make_swap_due(void)
{
    uint32 erases = Fls_Hw_Sim_GetEraseCount();
    int guard = 0;
    int i;

    while ((Fls_Hw_Sim_GetEraseCount() == erases) && (guard < 100)) {
        UT_REQUIRE_EQ(store_odometer(1000u), NVM_REQ_OK);
        guard++;
    }
    if (writes_per_sector == 0) {
        erases = Fls_Hw_Sim_GetEraseCount();
        while ((Fls_Hw_Sim_GetEraseCount() == erases) && (writes_per_sector < 100)) {
            UT_REQUIRE_EQ(store_odometer(1000u), NVM_REQ_OK);
            writes_per_sector++;
        }
    }
    erases = Fls_Hw_Sim_GetEraseCount();
    for (i = 0; i < (writes_per_sector - 1); i++) {
        UT_REQUIRE_EQ(store_odometer(1000u), NVM_REQ_OK);
    }
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);
}

static void test_power_loss_during_sector_swap(void)
{
    uint32 cut;
    uint32 nth;
    uint32 interrupted = 0u;
    boolean completed = FALSE;

    /* The power fails while one of the four flash sectors of the target is being erased. */
    for (nth = 1u; nth <= 4u; nth++) {
        uint32 erases;

        first_start();
        store_generation_a();
        make_swap_due();
        erases = Fls_Hw_Sim_GetEraseCount();
        Fls_Hw_Sim_PowerLossAtErase(nth);
        UT_CHECK_EQ(store_odometer(2000u), NVM_REQ_NOT_OK);
        UT_CHECK(Fls_Hw_Sim_IsPowerLost() == TRUE);
        UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases + nth - 1u);
        check_recovery_after_power_loss(FALSE);
    }

    /* The power fails after every 4th programmed byte of the swap and of the write behind it. */
    for (cut = 0u; (cut < 3000u) && (completed == FALSE); cut += 4u) {
        NvM_RequestResultType result;
        uint32 erases;

        first_start();
        store_generation_a();
        make_swap_due();
        erases = Fls_Hw_Sim_GetEraseCount();
        Fls_Hw_Sim_PowerLossAfterProgramBytes(cut);
        result    = store_odometer(2000u);
        completed = (boolean)(Fls_Hw_Sim_IsPowerLost() == FALSE);
        UT_CHECK_EQ(result, (completed == TRUE) ? NVM_REQ_OK : NVM_REQ_NOT_OK);
        UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases + 4u);    /* the write did swap */
        if (completed == FALSE) {
            interrupted++;
        }
        check_recovery_after_power_loss(completed);
        if (Fls_Hw_Sim_GetViolationCount() != 0u) {
            UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
            break;
        }
    }
    UT_CHECK(completed == TRUE);
    /* Sector header 24 + six copied records (3 x 32 + 2 x 56 + 128) + the new record 32 = 392 bytes. */
    UT_CHECK_EQ(interrupted, 392u / 4u);
}

static void test_power_loss_during_write_all(void)
{
    uint32 cut;
    boolean completed = FALSE;

    /* Shutdown with three changed blocks (odometer, both calibration copies, event memory). */
    for (cut = 0u; (cut < 1000u) && (completed == FALSE); cut += 5u) {
        first_start();
        store_generation_a();

        set_odometer(2000u);
        fill(App_Calibration, APP_CALIBRATION_LENGTH, 0xC0u);
        fill(App_DtcMemory, APP_DTC_MEMORY_LENGTH, 0xD0u);
        (void)NvM_SetRamBlockStatus(B_ODOMETER, TRUE);
        (void)NvM_SetRamBlockStatus(B_CALIBRATION, TRUE);
        (void)NvM_SetRamBlockStatus(B_DTC_MEMORY, TRUE);
        Fls_Hw_Sim_PowerLossAfterProgramBytes(cut);
        shutdown();
        completed = (boolean)(Fls_Hw_Sim_IsPowerLost() == FALSE);
        UT_CHECK_EQ(status(0u), (completed == TRUE) ? NVM_REQ_OK : NVM_REQ_NOT_OK);

        /* Every block holds either its old or its new content, and is valid. */
        boot();
        UT_CHECK_EQ(status(B_CONFIG_ID), NVM_REQ_OK);
        UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);
        UT_CHECK_EQ(status(B_CALIBRATION), NVM_REQ_OK);
        UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_OK);
        UT_CHECK((get_odometer() == 1000u) || (get_odometer() == 2000u));
        UT_CHECK((holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xA0u) == TRUE) ||
                 (holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xC0u) == TRUE));
        UT_CHECK((holds(App_DtcMemory, APP_DTC_MEMORY_LENGTH, 0xB0u) == TRUE) ||
                 (holds(App_DtcMemory, APP_DTC_MEMORY_LENGTH, 0xD0u) == TRUE));
        if (completed == TRUE) {
            UT_CHECK_EQ(get_odometer(), 2000);
            UT_CHECK(holds(App_Calibration, APP_CALIBRATION_LENGTH, 0xC0u) == TRUE);
            UT_CHECK(holds(App_DtcMemory, APP_DTC_MEMORY_LENGTH, 0xD0u) == TRUE);
        }
        if (Fls_Hw_Sim_GetViolationCount() != 0u) {
            UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
            break;
        }
    }
    UT_CHECK(completed == TRUE);
}

static void test_immediate_dataset_and_invalidate(void)
{
    uint8 index = 0xFFu;

    first_start();
    store_generation_a();

    /* The crash record overtakes a queued standard job. */
    set_odometer(1500u);
    fill(App_CrashRecord, APP_CRASH_RECORD_LENGTH, 0x77u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_ODOMETER, NULL_PTR), E_OK);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_CRASH_RECORD, NULL_PTR), E_OK);
    cycle();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_PENDING);
    while (status(B_CRASH_RECORD) == NVM_REQ_PENDING) {
        cycle();
    }
    UT_CHECK_EQ(status(B_CRASH_RECORD), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_PENDING);    /* still waiting */
    (void)run();
    UT_CHECK_EQ(status(B_ODOMETER), NVM_REQ_OK);

    /* Two user profiles and the factory profile. */
    fill(App_Profile, APP_PROFILE_LENGTH, 0x10u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PROFILE, NULL_PTR), E_OK);
    (void)run();
    UT_REQUIRE_EQ(NvM_SetDataIndex(B_PROFILE, 1u), E_OK);
    fill(App_Profile, APP_PROFILE_LENGTH, 0x20u);
    UT_REQUIRE_EQ(NvM_WriteBlock(B_PROFILE, NULL_PTR), E_OK);
    (void)run();
    UT_CHECK_EQ(status(B_PROFILE), NVM_REQ_OK);

    boot();
    UT_CHECK(holds(App_CrashRecord, APP_CRASH_RECORD_LENGTH, 0x77u) == TRUE);
    UT_CHECK_EQ(get_odometer(), 1500);
    UT_CHECK_EQ(NvM_GetDataIndex(B_PROFILE, &index), E_OK);
    UT_CHECK_EQ(index, 0);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PROFILE, NULL_PTR), E_OK);
    (void)run();
    UT_CHECK_EQ(status(B_PROFILE), NVM_REQ_OK);
    UT_CHECK(holds(App_Profile, APP_PROFILE_LENGTH, 0x10u) == TRUE);
    UT_REQUIRE_EQ(NvM_SetDataIndex(B_PROFILE, 1u), E_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PROFILE, NULL_PTR), E_OK);
    (void)run();
    UT_CHECK(holds(App_Profile, APP_PROFILE_LENGTH, 0x20u) == TRUE);
    UT_REQUIRE_EQ(NvM_SetDataIndex(B_PROFILE, 2u), E_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_PROFILE, NULL_PTR), E_OK);
    (void)run();
    UT_CHECK_EQ(status(B_PROFILE), NVM_REQ_OK);
    UT_CHECK_MEM(App_Profile, App_ProfileFactory, APP_PROFILE_LENGTH);

    /* Erase the immediate block, invalidate a normal one. */
    UT_REQUIRE_EQ(NvM_EraseNvBlock(B_CRASH_RECORD), E_OK);
    UT_REQUIRE_EQ(NvM_InvalidateNvBlock(B_DTC_MEMORY), E_OK);
    (void)run();
    UT_CHECK_EQ(status(B_CRASH_RECORD), NVM_REQ_OK);
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_CRASH_RECORD, NULL_PTR), E_OK);
    UT_REQUIRE_EQ(NvM_ReadBlock(B_DTC_MEMORY, NULL_PTR), E_OK);
    (void)run();
    UT_CHECK_EQ(status(B_CRASH_RECORD), NVM_REQ_NV_INVALIDATED);
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_NV_INVALIDATED);

    /* At the next start the invalidated block with defaults is initialised again. */
    init_dtc_calls = 0;
    boot();
    UT_CHECK_EQ(status(B_CRASH_RECORD), NVM_REQ_NV_INVALIDATED);
    UT_CHECK_EQ(status(B_DTC_MEMORY), NVM_REQ_RESTORED_DEFAULTS);
    UT_CHECK_EQ(init_dtc_calls, 1);
    UT_CHECK_EQ(MemIf_GetStatus(MEMIF_BROADCAST_ID), MEMIF_IDLE);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_memif_dispatch(void)
{
    uint8 buffer[8] = { 0 };
    Std_VersionInfoType info;
    Det_LogEntryType entry;

    first_start();
    Det_Init(NULL_PTR);

    /* Unknown device index */
    UT_CHECK_EQ(MemIf_Read(1u, FeeConf_FeeBlockConfiguration_Odometer, 0u, buffer, 8u), E_NOT_OK);
    UT_CHECK_EQ(MemIf_Write(1u, FeeConf_FeeBlockConfiguration_Odometer, buffer), E_NOT_OK);
    UT_CHECK_EQ(MemIf_InvalidateBlock(1u, FeeConf_FeeBlockConfiguration_Odometer), E_NOT_OK);
    UT_CHECK_EQ(MemIf_EraseImmediateBlock(1u, FeeConf_FeeBlockConfiguration_CrashRecord), E_NOT_OK);
    UT_CHECK_EQ(MemIf_GetStatus(1u), MEMIF_UNINIT);
    UT_CHECK_EQ(MemIf_GetJobResult(1u), MEMIF_JOB_FAILED);
    MemIf_Cancel(1u);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 7);
    UT_REQUIRE_EQ(Det_GetLastEntry(&entry), E_OK);
    UT_CHECK_EQ(entry.ModuleId, MEMIF_MODULE_ID);
    UT_CHECK_EQ(entry.ApiId, MEMIF_SID_CANCEL);
    UT_CHECK_EQ(entry.ErrorId, MEMIF_E_PARAM_DEVICE);
    MemIf_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 8);
    MemIf_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, MEMIF_MODULE_ID);

    /* Device 0 is the Fee. */
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(MemIf_GetStatus(MemIfConf_MemIfDevice_Fee), MEMIF_IDLE);
    UT_CHECK_EQ(MemIf_GetStatus(MEMIF_BROADCAST_ID), MEMIF_IDLE);
    fill(buffer, 8u, 0x33u);
    UT_REQUIRE_EQ(MemIf_Write(MemIfConf_MemIfDevice_Fee, FeeConf_FeeBlockConfiguration_Odometer, buffer), E_OK);
    UT_CHECK_EQ(MemIf_GetStatus(MemIfConf_MemIfDevice_Fee), MEMIF_BUSY);
    UT_CHECK_EQ(MemIf_GetStatus(MEMIF_BROADCAST_ID), MEMIF_BUSY);
    UT_CHECK_EQ(MemIf_GetJobResult(MemIfConf_MemIfDevice_Fee), MEMIF_JOB_PENDING);
    MemIf_Cancel(MemIfConf_MemIfDevice_Fee);
    UT_CHECK_EQ(MemIf_GetJobResult(MemIfConf_MemIfDevice_Fee), MEMIF_JOB_CANCELED);
    UT_REQUIRE_EQ(MemIf_Write(MemIfConf_MemIfDevice_Fee, FeeConf_FeeBlockConfiguration_Odometer, buffer), E_OK);
    (void)run();
    UT_CHECK_EQ(MemIf_GetJobResult(MemIfConf_MemIfDevice_Fee), MEMIF_JOB_OK);
    (void)memset(buffer, 0, sizeof(buffer));
    UT_REQUIRE_EQ(MemIf_Read(MemIfConf_MemIfDevice_Fee, FeeConf_FeeBlockConfiguration_Odometer, 2u, buffer, 4u), E_OK);
    (void)run();
    UT_CHECK_EQ(MemIf_GetJobResult(MemIfConf_MemIfDevice_Fee), MEMIF_JOB_OK);
    UT_CHECK_EQ(buffer[0], 0x33 + 6);
    UT_REQUIRE_EQ(MemIf_InvalidateBlock(MemIfConf_MemIfDevice_Fee, FeeConf_FeeBlockConfiguration_Odometer), E_OK);
    (void)run();
    UT_REQUIRE_EQ(MemIf_Read(MemIfConf_MemIfDevice_Fee, FeeConf_FeeBlockConfiguration_Odometer, 0u, buffer, 8u), E_OK);
    (void)run();
    UT_CHECK_EQ(MemIf_GetJobResult(MemIfConf_MemIfDevice_Fee), MEMIF_BLOCK_INVALID);
    UT_REQUIRE_EQ(MemIf_EraseImmediateBlock(MemIfConf_MemIfDevice_Fee, FeeConf_FeeBlockConfiguration_CrashRecord), E_OK);
    (void)run();
    UT_CHECK_EQ(MemIf_GetJobResult(MemIfConf_MemIfDevice_Fee), MEMIF_JOB_OK);
    MemIf_SetMode(MEMIF_MODE_FAST);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    /* A device that is not initialised dominates the broadcast status. */
    Fee_Init(NULL_PTR);
    UT_CHECK_EQ(MemIf_GetStatus(MEMIF_BROADCAST_ID), MEMIF_UNINIT);
}

int main(void)
{
    UT_RUN(test_memif_dispatch);
    UT_RUN(test_first_start_loads_defaults);
    UT_RUN(test_shutdown_and_restart);
    UT_RUN(test_crc_corruption_falls_back_to_defaults);
    UT_RUN(test_redundant_block_recovery);
    UT_RUN(test_garbage_collection_under_many_rewrites);
    UT_RUN(test_power_loss_during_write);
    UT_RUN(test_power_loss_during_sector_swap);
    UT_RUN(test_power_loss_during_write_all);
    UT_RUN(test_immediate_dataset_and_invalidate);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
