/* Unit test of the Fee on top of the flash driver and the simulated NOR device.
 * Every test runs twice: with the flash driver polled and with its notifications. */
#include "Fee.h"
#include "Fee_Cbk.h"
#include "Fls.h"
#include "Fls_Hw_Sim.h"
#include "Det.h"
#include "utest.h"

#define BLK_A        0x0010u    /* 10 bytes            */
#define BLK_B        0x0011u    /* 32 bytes            */
#define BLK_IMM      0x0020u    /* 5 bytes, immediate  */
#define BLK_BIG      0x0030u    /* 100 bytes           */
#define BLK_ONE      0x0031u    /* 1 byte              */

#define SECTOR_SIZE  512u
#define PAGE_SIZE    8u

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */

static const Fls_SectorType fls_sectors[] = { { 0u, 128u, PAGE_SIZE, 16u } };   /* 2048 bytes */

static const Fls_ConfigType fls_config_polling = {
    fls_sectors, 1u, 64u, 256u, 64u, 256u, 4u, 8u, MEMIF_MODE_SLOW, NULL_PTR, NULL_PTR
};
static const Fls_ConfigType fls_config_notify = {
    fls_sectors, 1u, 64u, 256u, 64u, 256u, 4u, 8u, MEMIF_MODE_SLOW,
    Fee_JobEndNotification, Fee_JobErrorNotification
};

static int nvm_end_calls;
static int nvm_error_calls;

static void nvm_job_end(void)   { nvm_end_calls++; }
static void nvm_job_error(void) { nvm_error_calls++; }

static const Fee_BlockConfigType blocks[] = {
    { BLK_A,   10u,  FALSE },
    { BLK_B,   32u,  FALSE },
    { BLK_IMM, 5u,   TRUE  },
    { BLK_BIG, 100u, FALSE },
    { BLK_ONE, 1u,   FALSE }
};
static const Fee_SectorConfigType sectors2[] = { { 0u, SECTOR_SIZE }, { 512u, SECTOR_SIZE } };
static const Fee_SectorConfigType sectors3[] = { { 0u, SECTOR_SIZE }, { 512u, SECTOR_SIZE }, { 1024u, SECTOR_SIZE } };

static const Fee_ConfigType fee_config  = { blocks, 5u, sectors2, 2u, PAGE_SIZE, nvm_job_end, nvm_job_error };
static const Fee_ConfigType fee_config3 = { blocks, 5u, sectors3, 3u, PAGE_SIZE, nvm_job_end, nvm_job_error };

static boolean use_notifications;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static const Fls_ConfigType* fls_config(void)
{
    return (use_notifications == TRUE) ? &fls_config_notify : &fls_config_polling;
}

/* Runs the main functions until the Fee is idle; returns the number of cycles. */
static int pump(void)
{
    int cycles = 0;

    while ((Fee_GetStatus() != MEMIF_IDLE) && (cycles < 5000)) {
        Fee_MainFunction();
        Fls_MainFunction();
        cycles++;
    }
    return cycles;
}

/* Initialises the stack over the current flash image ("power on"). */
static void boot(const Fee_ConfigType* config)
{
    Fls_Hw_Sim_PowerOn();
    Fls_Init(fls_config());
    Fee_Init(config);
    (void)pump();
}

static void setup(void)
{
    Det_Init(NULL_PTR);
    Fls_Hw_Sim_Reset();
    Fls_Hw_Sim_SetPageSize(PAGE_SIZE);
    nvm_end_calls   = 0;
    nvm_error_calls = 0;
    boot(&fee_config);
}

static void fill(uint8* buffer, uint16 length, uint8 seed)
{
    uint16 i;

    for (i = 0u; i < length; i++) {
        buffer[i] = (uint8)(seed + (uint8)(i * 7u));
    }
}

static uint16 block_size(uint16 block)
{
    uint16 retVal;
    boolean retDone = FALSE;
    uint16 i;

    for (i = 0u; (retDone == FALSE) && (i < 5u); i++) {
        if (blocks[i].BlockNumber == block) {
            retVal = blocks[i].BlockSize;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = 0u;
    }

    return retVal;
}

static MemIf_JobResultType write_block(uint16 block, uint8 seed)
{
    MemIf_JobResultType retVal;
    static uint8 buffer[128];

    fill(buffer, block_size(block), seed);
    if (Fee_Write(block, buffer) != E_OK) {
        retVal = MEMIF_JOB_FAILED;
    } else {
        (void)pump();
        retVal = Fee_GetJobResult();
    }

    return retVal;
}

static MemIf_JobResultType read_block(uint16 block, uint8* buffer)
{
    MemIf_JobResultType retVal;

    if (Fee_Read(block, 0u, buffer, block_size(block)) != E_OK) {
        retVal = MEMIF_JOB_FAILED;
    } else {
        (void)pump();
        retVal = Fee_GetJobResult();
    }

    return retVal;
}

/* Returns TRUE if the block reads back with the content generated from seed. */
static boolean block_has(uint16 block, uint8 seed)
{
    boolean retVal;
    uint8 expected[128];
    uint8 actual[128];

    fill(expected, block_size(block), seed);
    if (read_block(block, actual) != MEMIF_JOB_OK) {
        retVal = FALSE;
    } else {
        retVal = (boolean)(memcmp(expected, actual, block_size(block)) == 0);
    }

    return retVal;
}

static uint8 last_det_error(void)
{
    Det_LogEntryType entry;

    return (Det_GetLastEntry(&entry) == E_OK) ? entry.ErrorId : 0u;
}

/* Writes generation 1 of all five blocks. */
static void write_all_v1(void)
{
    UT_CHECK_EQ(write_block(BLK_A, 0x11u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_B, 0x21u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_IMM, 0x31u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x41u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_ONE, 0x51u), MEMIF_JOB_OK);
}

/* Checks that the blocks still hold generation 1, except the (up to two) blocks given. */
static void check_v1_except(uint16 skip1, uint16 skip2)
{
    if ((skip1 != BLK_A) && (skip2 != BLK_A))     { UT_CHECK(block_has(BLK_A, 0x11u) == TRUE); }
    if ((skip1 != BLK_B) && (skip2 != BLK_B))     { UT_CHECK(block_has(BLK_B, 0x21u) == TRUE); }
    if ((skip1 != BLK_IMM) && (skip2 != BLK_IMM)) { UT_CHECK(block_has(BLK_IMM, 0x31u) == TRUE); }
    if ((skip1 != BLK_BIG) && (skip2 != BLK_BIG)) { UT_CHECK(block_has(BLK_BIG, 0x41u) == TRUE); }
    if ((skip1 != BLK_ONE) && (skip2 != BLK_ONE)) { UT_CHECK(block_has(BLK_ONE, 0x51u) == TRUE); }
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void test_init_on_blank_flash(void)
{
    uint8 buffer[128];

    Det_Init(NULL_PTR);
    Fls_Hw_Sim_Reset();
    Fls_Hw_Sim_SetPageSize(PAGE_SIZE);
    Fls_Init(fls_config());
    Fee_Init(&fee_config);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_BUSY_INTERNAL);
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK(pump() > 0);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);

    /* Nothing was ever written: inconsistent, and the scan did not touch the flash. */
    nvm_error_calls = 0;
    UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK_EQ(nvm_error_calls, 1);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 0);
    UT_CHECK_EQ(Fls_Hw_Sim_GetProgrammedBytes(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_write_and_read(void)
{
    uint8 expected[128];
    uint8 buffer[128];

    setup();
    write_all_v1();
    UT_CHECK_EQ(nvm_end_calls, 5);
    UT_CHECK_EQ(nvm_error_calls, 0);
    check_v1_except(0u, 0u);

    /* Partial read with offset (verified against the stored checksum first). */
    fill(expected, 100u, 0x41u);
    (void)memset(buffer, 0, sizeof(buffer));
    UT_REQUIRE_EQ(Fee_Read(BLK_BIG, 37u, buffer, 50u), E_OK);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_BUSY);
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_PENDING);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_MEM(buffer, &expected[37], 50u);
    UT_CHECK_EQ(buffer[50], 0);

    /* The last byte of a block. */
    UT_REQUIRE_EQ(Fee_Read(BLK_A, 9u, buffer, 1u), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    fill(expected, 10u, 0x11u);
    UT_CHECK_EQ(buffer[0], expected[9]);

    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_newest_record_wins(void)
{
    setup();
    UT_CHECK_EQ(write_block(BLK_A, 1u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_A, 2u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_B, 9u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_A, 3u), MEMIF_JOB_OK);
    UT_CHECK(block_has(BLK_A, 3u) == TRUE);
    UT_CHECK(block_has(BLK_B, 9u) == TRUE);

    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 3u) == TRUE);
    UT_CHECK(block_has(BLK_B, 9u) == TRUE);
}

static void test_invalidate_and_erase_immediate(void)
{
    uint8 buffer[128];
    uint32 programmed;

    setup();
    write_all_v1();

    nvm_end_calls   = 0;
    nvm_error_calls = 0;
    UT_REQUIRE_EQ(Fee_InvalidateBlock(BLK_B), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(nvm_end_calls, 1);
    UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INVALID);
    UT_CHECK_EQ(nvm_error_calls, 1);

    /* Invalidating again does not consume flash. */
    programmed = Fls_Hw_Sim_GetProgrammedBytes();
    UT_REQUIRE_EQ(Fee_InvalidateBlock(BLK_B), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetProgrammedBytes(), programmed);

    /* A block that was never written can be invalidated as well. */
    setup();
    UT_REQUIRE_EQ(Fee_InvalidateBlock(BLK_A), E_OK);
    (void)pump();
    UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_BLOCK_INVALID);
    write_all_v1();

    /* Erase is offered for immediate blocks only. */
    UT_CHECK_EQ(Fee_EraseImmediateBlock(BLK_B), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_NO);
    UT_REQUIRE_EQ(Fee_EraseImmediateBlock(BLK_IMM), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(read_block(BLK_IMM, buffer), MEMIF_BLOCK_INVALID);

    /* The states survive a power cycle, and a new write makes the block valid again. */
    UT_REQUIRE_EQ(Fee_InvalidateBlock(BLK_B), E_OK);
    (void)pump();
    boot(&fee_config);
    UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INVALID);
    UT_CHECK_EQ(read_block(BLK_IMM, buffer), MEMIF_BLOCK_INVALID);
    check_v1_except(BLK_B, BLK_IMM);
    UT_CHECK_EQ(write_block(BLK_B, 0x77u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_IMM, 0x78u), MEMIF_JOB_OK);
    UT_CHECK(block_has(BLK_B, 0x77u) == TRUE);
    UT_CHECK(block_has(BLK_IMM, 0x78u) == TRUE);
}

static void test_persistence_across_power_cycles(void)
{
    uint8 buffer[128];

    setup();
    UT_CHECK_EQ(write_block(BLK_A, 0x11u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x41u), MEMIF_JOB_OK);

    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 0x11u) == TRUE);
    UT_CHECK(block_has(BLK_BIG, 0x41u) == TRUE);
    UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INCONSISTENT);

    /* Writing continues behind the existing records. */
    UT_CHECK_EQ(write_block(BLK_B, 0x21u), MEMIF_JOB_OK);
    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 0x11u) == TRUE);
    UT_CHECK(block_has(BLK_B, 0x21u) == TRUE);
    UT_CHECK(block_has(BLK_BIG, 0x41u) == TRUE);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 4);         /* one logical sector, formatted once */
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_garbage_collection(void)
{
    uint8 seed;
    uint32 erases;

    setup();
    write_all_v1();
    erases = Fls_Hw_Sim_GetEraseCount();

    /* 150 rewrites of two blocks force many sector swaps. */
    for (seed = 1u; seed <= 150u; seed++) {
        UT_REQUIRE_EQ(write_block(BLK_A, seed), MEMIF_JOB_OK);
        if ((seed % 3u) == 0u) {
            UT_REQUIRE_EQ(write_block(BLK_BIG, (uint8)(seed + 100u)), MEMIF_JOB_OK);
        }
        if ((seed % 25u) == 0u) {
            /* Power cycle in between: the newest of several active-marked sectors is used. */
            boot(&fee_config);
        }
    }
    UT_CHECK(Fls_Hw_Sim_GetEraseCount() > (erases + 20u));
    UT_CHECK(block_has(BLK_A, 150u) == TRUE);
    UT_CHECK(block_has(BLK_BIG, 250u) == TRUE);
    check_v1_except(BLK_A, BLK_BIG);

    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 150u) == TRUE);
    UT_CHECK(block_has(BLK_BIG, 250u) == TRUE);
    check_v1_except(BLK_A, BLK_BIG);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 0);
}

static void test_three_sectors_rotate(void)
{
    uint8 seed;
    const uint8* image;

    Det_Init(NULL_PTR);
    Fls_Hw_Sim_Reset();
    Fls_Hw_Sim_SetPageSize(PAGE_SIZE);
    boot(&fee_config3);
    write_all_v1();
    for (seed = 1u; seed <= 60u; seed++) {
        UT_REQUIRE_EQ(write_block(BLK_BIG, seed), MEMIF_JOB_OK);
    }
    /* All three sectors have been used. */
    image = Fls_Hw_Sim_GetImage();
    UT_CHECK_EQ(image[0], 0x46);
    UT_CHECK_EQ(image[512], 0x46);
    UT_CHECK_EQ(image[1024], 0x46);
    UT_CHECK(Fls_Hw_Sim_GetEraseCount() >= 12u);

    boot(&fee_config3);
    UT_CHECK(block_has(BLK_BIG, 60u) == TRUE);
    check_v1_except(BLK_BIG, 0u);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_power_loss_during_write(void)
{
    uint32 cut;
    boolean completed = FALSE;

    /* Cut the power after every possible number of programmed bytes of one record. */
    for (cut = 0u; (cut < 400u) && (completed == FALSE); cut++) {
        MemIf_JobResultType result;
        boolean has_old;
        boolean has_new;

        setup();
        write_all_v1();
        Fls_Hw_Sim_PowerLossAfterProgramBytes(cut);
        result    = write_block(BLK_B, 0x99u);
        completed = (boolean)(Fls_Hw_Sim_IsPowerLost() == FALSE);
        UT_CHECK_EQ(result, (completed == TRUE) ? MEMIF_JOB_OK : MEMIF_JOB_FAILED);

        boot(&fee_config);
        has_old = block_has(BLK_B, 0x21u);
        has_new = block_has(BLK_B, 0x99u);
        if (completed == TRUE) {
            UT_CHECK(has_new == TRUE);
        } else {
            UT_CHECK((has_old == TRUE) || (has_new == TRUE));   /* never garbage, never lost */
        }
        check_v1_except(BLK_B, 0u);

        /* The store keeps working, across another power cycle as well. */
        UT_CHECK_EQ(write_block(BLK_B, 0xA5u), MEMIF_JOB_OK);
        UT_CHECK_EQ(write_block(BLK_A, 0xA6u), MEMIF_JOB_OK);
        boot(&fee_config);
        UT_CHECK(block_has(BLK_B, 0xA5u) == TRUE);
        UT_CHECK(block_has(BLK_A, 0xA6u) == TRUE);
        check_v1_except(BLK_A, BLK_B);
        if (Fls_Hw_Sim_GetViolationCount() != 0u) {
            UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
            break;
        }
    }
    UT_CHECK(completed == TRUE);
    UT_CHECK_EQ(cut, 56u + 1u);     /* header 16 + data 32 + commit 8 bytes, then one clean run */
}

static void test_power_loss_during_first_write(void)
{
    uint32 cut;
    boolean completed = FALSE;

    /* Blank device: the first write formats a sector (header 24 bytes) and appends its record. */
    for (cut = 0u; (cut < 400u) && (completed == FALSE); cut++) {
        MemIf_JobResultType result;
        uint8 buffer[128];

        Det_Init(NULL_PTR);
        Fls_Hw_Sim_Reset();
        Fls_Hw_Sim_SetPageSize(PAGE_SIZE);
        boot(&fee_config);
        Fls_Hw_Sim_PowerLossAfterProgramBytes(cut);
        result    = write_block(BLK_B, 0x21u);
        completed = (boolean)(Fls_Hw_Sim_IsPowerLost() == FALSE);
        UT_CHECK_EQ(result, (completed == TRUE) ? MEMIF_JOB_OK : MEMIF_JOB_FAILED);

        boot(&fee_config);
        result = read_block(BLK_B, buffer);
        if (completed == TRUE) {
            UT_CHECK_EQ(result, MEMIF_JOB_OK);
        } else {
            UT_CHECK((result == MEMIF_BLOCK_INCONSISTENT) || (block_has(BLK_B, 0x21u) == TRUE));
        }
        UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_BLOCK_INCONSISTENT);

        UT_CHECK_EQ(write_block(BLK_A, 0x11u), MEMIF_JOB_OK);
        UT_CHECK_EQ(write_block(BLK_B, 0x22u), MEMIF_JOB_OK);
        boot(&fee_config);
        UT_CHECK(block_has(BLK_A, 0x11u) == TRUE);
        UT_CHECK(block_has(BLK_B, 0x22u) == TRUE);
        if (Fls_Hw_Sim_GetViolationCount() != 0u) {
            UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
            break;
        }
    }
    UT_CHECK(completed == TRUE);
    UT_CHECK_EQ(cut, 24u + 56u + 1u);
}

/* Fills the active sector until the next write of BLK_BIG needs a sector swap. */
static void fill_until_swap_is_due(void)
{
    uint32 erases = Fls_Hw_Sim_GetEraseCount();
    uint8  seed = 0x60u;
    int    guard = 0;

    /* After the swap caused here the new sector holds 24 + 288 + 128 = 440 bytes:
     * the following BLK_BIG record (128 bytes) does not fit into the 512 bytes.   */
    while ((Fls_Hw_Sim_GetEraseCount() == erases) && (guard < 50)) {
        UT_REQUIRE_EQ(write_block(BLK_BIG, seed), MEMIF_JOB_OK);
        seed++;
        guard++;
    }
    UT_CHECK_EQ(write_block(BLK_BIG, 0x41u), MEMIF_JOB_OK);
}

static void test_power_loss_during_swap(void)
{
    uint32 cut;
    uint32 lost_runs = 0u;
    boolean completed = FALSE;

    /* Interrupted erase of the swap target. */
    setup();
    write_all_v1();
    fill_until_swap_is_due();
    Fls_Hw_Sim_PowerLossAtErase(1u);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x99u), MEMIF_JOB_FAILED);
    UT_CHECK(Fls_Hw_Sim_IsPowerLost() == TRUE);
    boot(&fee_config);
    check_v1_except(0u, 0u);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x9Au), MEMIF_JOB_OK);
    boot(&fee_config);
    UT_CHECK(block_has(BLK_BIG, 0x9Au) == TRUE);
    check_v1_except(BLK_BIG, 0u);

    /* Power loss after every 3rd programmed byte of the swap and of the write behind it. */
    for (cut = 0u; (cut < 1500u) && (completed == FALSE); cut += 3u) {
        MemIf_JobResultType result;
        uint32 erases;

        setup();
        write_all_v1();
        fill_until_swap_is_due();
        erases = Fls_Hw_Sim_GetEraseCount();

        Fls_Hw_Sim_PowerLossAfterProgramBytes(cut);
        result    = write_block(BLK_BIG, 0x99u);
        completed = (boolean)(Fls_Hw_Sim_IsPowerLost() == FALSE);
        UT_CHECK_EQ(result, (completed == TRUE) ? MEMIF_JOB_OK : MEMIF_JOB_FAILED);
        UT_CHECK(Fls_Hw_Sim_GetEraseCount() > erases);          /* the write did swap */
        if (completed == FALSE) {
            lost_runs++;
        }

        boot(&fee_config);
        UT_CHECK((block_has(BLK_BIG, 0x41u) == TRUE) || (block_has(BLK_BIG, 0x99u) == TRUE));
        check_v1_except(BLK_BIG, 0u);

        UT_CHECK_EQ(write_block(BLK_BIG, 0xA5u), MEMIF_JOB_OK);
        UT_CHECK_EQ(write_block(BLK_ONE, 0xA6u), MEMIF_JOB_OK);
        boot(&fee_config);
        UT_CHECK(block_has(BLK_BIG, 0xA5u) == TRUE);
        UT_CHECK(block_has(BLK_ONE, 0xA6u) == TRUE);
        check_v1_except(BLK_BIG, BLK_ONE);
        if (Fls_Hw_Sim_GetViolationCount() != 0u) {
            UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
            break;
        }
    }
    UT_CHECK(completed == TRUE);
    UT_CHECK(lost_runs > 100u);     /* sector header + 5 copied records + the new record */
}

static void test_torn_header_forces_swap(void)
{
    uint32 erases;

    setup();
    write_all_v1();
    erases = Fls_Hw_Sim_GetEraseCount();

    /* 5 of the 16 header bytes get programmed. */
    Fls_Hw_Sim_PowerLossAfterProgramBytes(5u);
    UT_CHECK_EQ(write_block(BLK_A, 0x99u), MEMIF_JOB_FAILED);
    boot(&fee_config);
    check_v1_except(0u, 0u);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);

    /* The tail of the sector is not trusted any more: the next write moves to a fresh sector. */
    UT_CHECK_EQ(write_block(BLK_A, 0x9Au), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases + 4u);
    UT_CHECK(block_has(BLK_A, 0x9Au) == TRUE);
    check_v1_except(BLK_A, 0u);
    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 0x9Au) == TRUE);
    check_v1_except(BLK_A, 0u);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_flash_failure_during_write(void)
{
    uint32 erases;

    setup();
    write_all_v1();
    erases = Fls_Hw_Sim_GetEraseCount();
    nvm_error_calls = 0;

    Fls_Hw_Sim_FailProgram(1u);
    UT_CHECK_EQ(write_block(BLK_B, 0x99u), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(nvm_error_calls, 1);
    UT_CHECK(block_has(BLK_B, 0x21u) == TRUE);

    /* The retry goes to a fresh sector. */
    UT_CHECK_EQ(write_block(BLK_B, 0x9Au), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases + 4u);
    check_v1_except(BLK_B, 0u);
    UT_CHECK(block_has(BLK_B, 0x9Au) == TRUE);

    /* A failing erase fails the job but keeps everything readable. */
    fill_until_swap_is_due();
    Fls_Hw_Sim_FailErase(1u);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x99u), MEMIF_JOB_FAILED);
    UT_CHECK(block_has(BLK_BIG, 0x41u) == TRUE);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x9Bu), MEMIF_JOB_OK);
    UT_CHECK(block_has(BLK_BIG, 0x9Bu) == TRUE);
    UT_CHECK(block_has(BLK_B, 0x9Au) == TRUE);

    /* A read error is reported as a failed job. */
    {
        uint8 buffer[128];

        Fls_Hw_Sim_FailRead(1u);
        UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_JOB_FAILED);
        UT_CHECK(block_has(BLK_A, 0x11u) == TRUE);
    }
}

static void test_unreadable_record_does_not_block_the_store(void)
{
    uint8 buffer[128];

    setup();
    write_all_v1();
    fill_until_swap_is_due();

    /* The swap copies BLK_A first; its data cannot be read (twice). */
    Fls_Hw_Sim_FailRead(1u);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x99u), MEMIF_JOB_FAILED);
    check_v1_except(0u, 0u);                        /* a single read fault loses nothing */
    Fls_Hw_Sim_FailRead(1u);
    UT_CHECK_EQ(write_block(BLK_BIG, 0x99u), MEMIF_JOB_FAILED);

    /* The block is given up, the store works again. */
    UT_CHECK_EQ(write_block(BLK_BIG, 0x9Au), MEMIF_JOB_OK);
    UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK(block_has(BLK_BIG, 0x9Au) == TRUE);
    check_v1_except(BLK_A, BLK_BIG);
    boot(&fee_config);
    UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK(block_has(BLK_BIG, 0x9Au) == TRUE);
    check_v1_except(BLK_A, BLK_BIG);
}

static void test_corrupted_data_is_detected(void)
{
    uint8 buffer[128];
    uint8* image;
    uint32 i;
    uint32 found = 0u;

    setup();
    write_all_v1();
    fill(buffer, 32u, 0x21u);

    /* Locate the data of BLK_B in the image and flip one bit of it. */
    image = Fls_Hw_Sim_GetImage();
    for (i = 0u; i < (SECTOR_SIZE - 32u); i++) {
        if (memcmp(&image[i], buffer, 32u) == 0) {
            found = i;
            break;
        }
    }
    UT_REQUIRE(found != 0u);
    image[found + 20u] ^= 0x04u;

    UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INCONSISTENT);
    UT_REQUIRE_EQ(Fee_Read(BLK_B, 2u, buffer, 4u), E_OK);       /* partial read of intact bytes */
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_BLOCK_INCONSISTENT);
    check_v1_except(BLK_B, 0u);

    boot(&fee_config);
    UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK_EQ(write_block(BLK_B, 0x55u), MEMIF_JOB_OK);
    UT_CHECK(block_has(BLK_B, 0x55u) == TRUE);
}

static void test_cancel(void)
{
    static uint8 data[128];
    uint32 erases;

    setup();
    write_all_v1();
    erases = Fls_Hw_Sim_GetEraseCount();

    Fee_Cancel();                                   /* nothing to cancel */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_CANCEL);
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);

    /* Cancel a write after its header has been programmed. */
    fill(data, 100u, 0x99u);
    UT_REQUIRE_EQ(Fee_Write(BLK_BIG, data), E_OK);
    Fee_MainFunction();
    Fls_MainFunction();
    Fee_MainFunction();
    Fee_Cancel();
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_CANCELED);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_IDLE);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_CANCELED);
    check_v1_except(0u, 0u);

    /* The next write is complete again (on a fresh sector) and survives a power cycle. */
    UT_CHECK_EQ(write_block(BLK_BIG, 0x9Au), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases + 4u);
    boot(&fee_config);
    UT_CHECK(block_has(BLK_BIG, 0x9Au) == TRUE);
    check_v1_except(BLK_BIG, 0u);

    /* Cancel a read: nothing changes on the flash. */
    erases = Fls_Hw_Sim_GetEraseCount();
    UT_REQUIRE_EQ(Fee_Read(BLK_BIG, 0u, data, 100u), E_OK);
    Fee_MainFunction();
    Fee_Cancel();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_CANCELED);
    UT_CHECK_EQ(write_block(BLK_A, 0x9Bu), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_busy_and_jobs_during_startup(void)
{
    static uint8 data[128];
    uint8 buffer[128];

    setup();
    write_all_v1();

    /* A second job is rejected while one is pending. */
    fill(data, 10u, 0x99u);
    UT_REQUIRE_EQ(Fee_Write(BLK_A, data), E_OK);
    UT_CHECK_EQ(Fee_Read(BLK_B, 0u, buffer, 32u), E_NOT_OK);
    UT_CHECK_EQ(Fee_InvalidateBlock(BLK_B), E_NOT_OK);
    UT_CHECK_EQ(Fee_Write(BLK_B, data), E_NOT_OK);
    Fee_SetMode(MEMIF_MODE_FAST);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 4);
    UT_CHECK_EQ(last_det_error(), FEE_E_BUSY);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    Fee_SetMode(MEMIF_MODE_FAST);                   /* accepted when idle */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 4);

    /* A job requested during the start-up scan is accepted and executed afterwards. */
    Fls_Init(fls_config());
    Fee_Init(&fee_config);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_BUSY_INTERNAL);
    UT_REQUIRE_EQ(Fee_Read(BLK_A, 0u, buffer, 10u), E_OK);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_BUSY);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_MEM(buffer, data, 10u);

    /* Cancelling a job that still waits for the scan leaves the scan alone. */
    Fls_Init(fls_config());
    Fee_Init(&fee_config);
    UT_REQUIRE_EQ(Fee_Read(BLK_A, 0u, buffer, 10u), E_OK);
    Fee_MainFunction();
    Fee_Cancel();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_CANCELED);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_BUSY_INTERNAL);
    (void)pump();
    UT_CHECK(block_has(BLK_A, 0x99u) == TRUE);
    check_v1_except(BLK_A, 0u);
}

/* Writes BLK_ONE until a write has to swap sectors; returns the number of writes done. */
static int write_until_swap(uint8* seed)
{
    int retVal;
    boolean retDone = FALSE;
    uint32 erases = Fls_Hw_Sim_GetEraseCount();
    int writes = 0;

    while ((retDone == FALSE) && ((Fls_Hw_Sim_GetEraseCount() == erases) && (writes < 50))) {
        if (write_block(BLK_ONE, *seed) != MEMIF_JOB_OK) {
            retVal = -1;
            retDone = TRUE;
        } else {
            (*seed)++;
            writes++;
        }
    }
    if (retDone == FALSE) {
        retVal = writes;
    }

    return retVal;
}

static void test_immediate_block_never_waits_for_swap(void)
{
    uint32 erases;
    uint8  seed = 1u;
    int    per_sector;
    int    i;

    setup();
    write_all_v1();

    /* Measure how many normal writes one sector takes: the write that swaps plus
     * the ones that follow until the next swap is due.                           */
    UT_REQUIRE(write_until_swap(&seed) > 0);
    per_sector = write_until_swap(&seed);
    UT_REQUIRE(per_sector > 1);

    /* Fill the current sector up to the point where the next normal write swaps. */
    erases = Fls_Hw_Sim_GetEraseCount();
    for (i = 0; i < (per_sector - 1); i++) {
        UT_REQUIRE_EQ(write_block(BLK_ONE, seed), MEMIF_JOB_OK);
        seed++;
    }
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);

    /* The immediate block still fits: its room was held back from the normal writes. */
    UT_CHECK_EQ(write_block(BLK_IMM, 0xEEu), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);
    UT_CHECK(block_has(BLK_IMM, 0xEEu) == TRUE);

    /* A normal write swaps now and nothing is lost. */
    UT_CHECK_EQ(write_block(BLK_ONE, 0xEFu), MEMIF_JOB_OK);
    UT_CHECK(Fls_Hw_Sim_GetEraseCount() > erases);
    UT_CHECK(block_has(BLK_IMM, 0xEEu) == TRUE);
    UT_CHECK(block_has(BLK_ONE, 0xEFu) == TRUE);
    check_v1_except(BLK_IMM, BLK_ONE);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_changed_configuration(void)
{
    static const Fee_BlockConfigType other_blocks[] = {
        { BLK_A,   12u,  FALSE },       /* size changed */
        { BLK_B,   32u,  FALSE },
        { 0x0040u, 16u,  FALSE },       /* new block; BLK_IMM, BLK_BIG and BLK_ONE removed */
    };
    static const Fee_ConfigType other_config = { other_blocks, 3u, sectors2, 2u, PAGE_SIZE, NULL_PTR, NULL_PTR };
    static uint8 data[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    uint8 buffer[128];

    setup();
    write_all_v1();

    boot(&other_config);
    UT_REQUIRE_EQ(Fee_Read(BLK_A, 0u, buffer, 12u), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK(block_has(BLK_B, 0x21u) == TRUE);
    UT_REQUIRE_EQ(Fee_Read(0x0040u, 0u, buffer, 16u), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK_EQ(Fee_Read(BLK_BIG, 0u, buffer, 100u), E_NOT_OK);

    UT_REQUIRE_EQ(Fee_Write(0x0040u, data), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_REQUIRE_EQ(Fee_Read(0x0040u, 0u, buffer, 16u), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_MEM(buffer, data, 16u);

    /* Another page size makes the stored layout unreadable: the store starts empty. */
    {
        static const Fee_ConfigType page16 = { blocks, 2u, sectors2, 2u, 16u, NULL_PTR, NULL_PTR };

        boot(&page16);
        UT_CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);
        UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INCONSISTENT);
        UT_CHECK_EQ(write_block(BLK_B, 0x66u), MEMIF_JOB_OK);
        boot(&page16);
        UT_CHECK(block_has(BLK_B, 0x66u) == TRUE);
        UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
    }
}

/* Offset of the newest record header of a block in the active sector (0 = not found). */
static uint32 find_record(uint16 block)
{
    const uint8* image = Fls_Hw_Sim_GetImage();
    uint32 base = ((image[512] == 0x46u) && (image[512 + 11] > image[11])) ? 512u : 0u;
    uint32 offset;
    uint32 found = 0u;

    for (offset = 24u; offset < (SECTOR_SIZE - 16u); offset += PAGE_SIZE) {
        const uint8* header = &image[base + offset];

        if ((header[0] == 0x52u) && (header[1] == 0x01u) && (header[2] == (uint8)(block >> 8u)) &&
            (header[3] == (uint8)block)) {
            found = base + offset;
        }
    }
    return found;
}

static void test_unreadable_flash_at_startup(void)
{
    uint8 buffer[128];
    uint32 erases;

    setup();
    write_all_v1();
    erases = Fls_Hw_Sim_GetEraseCount();

    /* Transient read faults during the scan are retried. */
    Fls_Init(fls_config());
    Fee_Init(&fee_config);
    Fls_Hw_Sim_FailRead(3u);
    (void)pump();
    check_v1_except(0u, 0u);
    UT_CHECK_EQ(write_block(BLK_ONE, 0x52u), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);         /* no swap was needed */

    /* A sector header that stays unreadable: all jobs fail, the device is left untouched. */
    Fls_Init(fls_config());
    Fee_Init(&fee_config);
    Fls_Hw_Sim_FailRead(4u);
    (void)pump();
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);
    UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(write_block(BLK_A, 0x99u), MEMIF_JOB_FAILED);
    UT_REQUIRE_EQ(Fee_InvalidateBlock(BLK_A), E_OK);
    (void)pump();
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases);

    /* After the fault has gone everything is still there. */
    boot(&fee_config);
    check_v1_except(BLK_ONE, 0u);
    UT_CHECK(block_has(BLK_ONE, 0x52u) == TRUE);
}

static void test_damaged_log_is_searched_for_records(void)
{
    uint8 buffer[128];
    uint32 erases;
    uint32 position;

    /* (a) The header of a record in the middle of the log is damaged. */
    setup();
    write_all_v1();
    erases   = Fls_Hw_Sim_GetEraseCount();
    position = find_record(BLK_B);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 4u] ^= 0x01u;          /* length field: header CRC fails */
    boot(&fee_config);
    UT_CHECK_EQ(read_block(BLK_B, buffer), MEMIF_BLOCK_INCONSISTENT);
    check_v1_except(BLK_B, 0u);                             /* the records behind it are found */
    /* The sector is not trusted any more: the next write moves to a fresh one. */
    UT_CHECK_EQ(write_block(BLK_B, 0x2Au), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), erases + 4u);
    boot(&fee_config);
    UT_CHECK(block_has(BLK_B, 0x2Au) == TRUE);
    check_v1_except(BLK_B, 0u);

    /* (b) An older copy in the same sector takes over when the newest record is lost. */
    setup();
    write_all_v1();
    UT_CHECK_EQ(write_block(BLK_A, 0x12u), MEMIF_JOB_OK);
    UT_CHECK_EQ(write_block(BLK_ONE, 0x52u), MEMIF_JOB_OK);
    position = find_record(BLK_A);
    UT_REQUIRE(position != 0u);
    Fls_Hw_Sim_GetImage()[position + 1u] = 0x7Fu;           /* unknown record type */
    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 0x11u) == TRUE);
    UT_CHECK(block_has(BLK_ONE, 0x52u) == TRUE);
    check_v1_except(BLK_A, BLK_ONE);

    /* (c) A page of the log that cannot be read: the first record is lost, the rest is found. */
    setup();
    write_all_v1();
    Fls_Init(fls_config());
    Fee_Init(&fee_config);
    Fee_MainFunction();
    Fls_MainFunction();
    Fee_MainFunction();
    Fls_MainFunction();                                     /* both sector headers have been read */
    Fee_MainFunction();
    Fls_Hw_Sim_FailRead(4u);                                /* first chunk of the log, with retries */
    (void)pump();
    UT_CHECK_EQ(read_block(BLK_A, buffer), MEMIF_BLOCK_INCONSISTENT);
    check_v1_except(BLK_A, 0u);
    UT_CHECK_EQ(write_block(BLK_A, 0x1Au), MEMIF_JOB_OK);
    boot(&fee_config);
    UT_CHECK(block_has(BLK_A, 0x1Au) == TRUE);
    check_v1_except(BLK_A, 0u);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_waits_for_busy_flash_driver(void)
{
    static uint8 scratch[64];

    setup();
    write_all_v1();

    /* Somebody else still uses the flash driver when the Fee starts. */
    Fls_Init(fls_config());
    UT_REQUIRE_EQ(Fls_Read(0u, scratch, 64u), E_OK);
    Fee_Init(&fee_config);
    Fee_MainFunction();
    Fee_MainFunction();
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_BUSY_INTERNAL);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_BUSY);
    (void)pump();
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);
    check_v1_except(0u, 0u);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_development_errors(void)
{
    static const Fee_BlockConfigType too_big[] = { { 1u, 300u, FALSE } };
    static const Fee_BlockConfigType twice[]   = { { 1u, 8u, FALSE }, { 1u, 8u, FALSE } };
    static const Fee_SectorConfigType one_sector[] = { { 0u, SECTOR_SIZE } };
    static const Fee_SectorConfigType odd_sectors[] = { { 0u, 512u }, { 512u, 256u } };
    static const Fee_ConfigType cfg_too_big = { too_big, 1u, sectors2, 2u, PAGE_SIZE, NULL_PTR, NULL_PTR };
    static const Fee_ConfigType cfg_twice   = { twice, 2u, sectors2, 2u, PAGE_SIZE, NULL_PTR, NULL_PTR };
    static const Fee_ConfigType cfg_one     = { blocks, 5u, one_sector, 1u, PAGE_SIZE, NULL_PTR, NULL_PTR };
    static const Fee_ConfigType cfg_odd     = { blocks, 5u, odd_sectors, 2u, PAGE_SIZE, NULL_PTR, NULL_PTR };
    static const Fee_ConfigType cfg_page    = { blocks, 5u, sectors2, 2u, 64u, NULL_PTR, NULL_PTR };
    uint8 buffer[128] = { 0 };
    Std_VersionInfoType info;

    setup();
    Det_Init(NULL_PTR);

    Fee_Init(NULL_PTR);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_UNINIT);
    Fee_Init(&cfg_too_big);     /* 24 + 2 * 328 > 512 */
    Fee_Init(&cfg_twice);
    Fee_Init(&cfg_one);
    Fee_Init(&cfg_odd);
    Fee_Init(&cfg_page);        /* page larger than the work buffer */
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_UNINIT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 6);
    UT_CHECK_EQ(last_det_error(), FEE_E_INIT_FAILED);

    /* Not initialised */
    UT_CHECK_EQ(Fee_Read(BLK_A, 0u, buffer, 10u), E_NOT_OK);
    UT_CHECK_EQ(Fee_Write(BLK_A, buffer), E_NOT_OK);
    UT_CHECK_EQ(Fee_InvalidateBlock(BLK_A), E_NOT_OK);
    UT_CHECK_EQ(Fee_EraseImmediateBlock(BLK_IMM), E_NOT_OK);
    UT_CHECK_EQ(Fee_GetJobResult(), MEMIF_JOB_FAILED);
    Fee_Cancel();
    Fee_SetMode(MEMIF_MODE_SLOW);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 13);
    UT_CHECK_EQ(last_det_error(), FEE_E_UNINIT);
    Fee_MainFunction();
    Fee_JobEndNotification();
    Fee_JobErrorNotification();

    boot(&fee_config);
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(Fee_Read(0x0999u, 0u, buffer, 1u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_NO);
    UT_CHECK_EQ(Fee_Read(BLK_A, 10u, buffer, 1u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_OFS);
    UT_CHECK_EQ(Fee_Read(BLK_A, 4u, buffer, 7u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_LEN);
    UT_CHECK_EQ(Fee_Read(BLK_A, 0u, buffer, 0u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_LEN);
    UT_CHECK_EQ(Fee_Read(BLK_A, 0u, NULL_PTR, 10u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_PARAM_POINTER);
    UT_CHECK_EQ(Fee_Write(0x0999u, buffer), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_NO);
    UT_CHECK_EQ(Fee_Write(BLK_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_PARAM_POINTER);
    UT_CHECK_EQ(Fee_InvalidateBlock(0x0999u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FEE_E_INVALID_BLOCK_NO);
    Fee_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det_error(), FEE_E_PARAM_POINTER);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 9);
    UT_CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);

    Fee_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, FEE_MODULE_ID);
}

static void run_all(void)
{
    printf("--- flash driver %s ---\n", (use_notifications == TRUE) ? "notifications" : "polling");
    UT_RUN(test_init_on_blank_flash);
    UT_RUN(test_write_and_read);
    UT_RUN(test_newest_record_wins);
    UT_RUN(test_invalidate_and_erase_immediate);
    UT_RUN(test_persistence_across_power_cycles);
    UT_RUN(test_garbage_collection);
    UT_RUN(test_three_sectors_rotate);
    UT_RUN(test_power_loss_during_first_write);
    UT_RUN(test_power_loss_during_write);
    UT_RUN(test_power_loss_during_swap);
    UT_RUN(test_torn_header_forces_swap);
    UT_RUN(test_flash_failure_during_write);
    UT_RUN(test_unreadable_record_does_not_block_the_store);
    UT_RUN(test_corrupted_data_is_detected);
    UT_RUN(test_cancel);
    UT_RUN(test_busy_and_jobs_during_startup);
    UT_RUN(test_immediate_block_never_waits_for_swap);
    UT_RUN(test_changed_configuration);
    UT_RUN(test_unreadable_flash_at_startup);
    UT_RUN(test_damaged_log_is_searched_for_records);
    UT_RUN(test_waits_for_busy_flash_driver);
    UT_RUN(test_development_errors);
}

int main(void)
{
    use_notifications = FALSE;
    run_all();
    use_notifications = TRUE;
    run_all();
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
