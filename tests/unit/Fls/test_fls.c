/* Unit test of the flash driver on the simulated NOR device. */
#include "Fls.h"
#include "Fls_Hw_Sim.h"
#include "Det.h"
#include "utest.h"

/* 4 x 256 byte sectors with 8 byte pages, followed by 2 x 512 byte sectors with 4 byte pages. */
static const Fls_SectorType sectors[] = {
    { 0u,    256u, 8u, 4u },
    { 1024u, 512u, 4u, 2u }
};

static int end_calls;
static int error_calls;
static int chain_on_end;

static void job_end(void)
{
    end_calls++;
    if (chain_on_end > 0) {
        static uint8 chained[8];

        chain_on_end--;
        /* The driver must already be idle inside the notification. */
        UT_CHECK_EQ(Fls_Read(0u, chained, 8u), E_OK);
    }
}

static void job_error(void)
{
    error_calls++;
}

static const Fls_ConfigType config = {
    sectors, 2u,
    16u, 64u,          /* read budget normal / fast  */
    16u, 64u,          /* write budget normal / fast */
    1u, 2u,            /* erase budget normal / fast */
    MEMIF_MODE_SLOW,
    job_end, job_error
};

static void setup(void)
{
    Det_Init(NULL_PTR);
    Fls_Hw_Sim_Reset();
    Fls_Hw_Sim_SetPageSize(4u);
    end_calls    = 0;
    error_calls  = 0;
    chain_on_end = 0;
    Fls_Init(&config);
}

/* Runs the main function until the driver is idle; returns the number of calls. */
static int run_job(void)
{
    int calls = 0;

    while ((Fls_GetStatus() == MEMIF_BUSY) && (calls < 1000)) {
        Fls_MainFunction();
        calls++;
    }
    return calls;
}

static uint8 last_det_error(void)
{
    uint8 retVal;
    Det_LogEntryType entry;

    if (Det_GetLastEntry(&entry) != E_OK) {
        retVal = 0u;
    } else {
        retVal = entry.ErrorId;
    }

    return retVal;
}

static void test_init(void)
{
    static const Fls_SectorType bad_sectors[] = { { 0u, 100u, 8u, 1u } };   /* 100 % 8 != 0 */
    static const Fls_ConfigType bad_config = { bad_sectors, 1u, 16u, 16u, 16u, 16u, 1u, 1u,
                                               MEMIF_MODE_SLOW, NULL_PTR, NULL_PTR };
    static const Fls_SectorType huge_sectors[] = { { 0u, 65536u, 8u, 2u } };
    static const Fls_ConfigType huge_config = { huge_sectors, 1u, 16u, 16u, 16u, 16u, 1u, 1u,
                                                MEMIF_MODE_SLOW, NULL_PTR, NULL_PTR };

    setup();
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_IDLE);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);

    Fls_Init(NULL_PTR);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_UNINIT);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_CONFIG);

    Fls_Init(&bad_config);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_UNINIT);
    Fls_Init(&huge_config);                       /* larger than the device */
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_UNINIT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
}

static void test_uninit_is_rejected(void)
{
    uint8 buffer[8] = { 0 };

    setup();
    Fls_Init(NULL_PTR);
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(Fls_Erase(0u, 256u), E_NOT_OK);
    UT_CHECK_EQ(Fls_Write(0u, buffer, 8u), E_NOT_OK);
    UT_CHECK_EQ(Fls_Read(0u, buffer, 8u), E_NOT_OK);
    UT_CHECK_EQ(Fls_Compare(0u, buffer, 8u), E_NOT_OK);
    UT_CHECK_EQ(Fls_BlankCheck(0u, 8u), E_NOT_OK);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    Fls_Cancel();
    Fls_SetMode(MEMIF_MODE_FAST);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 8);
    UT_CHECK_EQ(last_det_error(), FLS_E_UNINIT);
    Fls_MainFunction();                            /* must be harmless */
}

static void test_parameter_checks(void)
{
    uint8 buffer[16] = { 0 };

    setup();
    /* Erase: sector aligned start and end only. */
    UT_CHECK_EQ(Fls_Erase(8u, 256u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_ADDRESS);
    UT_CHECK_EQ(Fls_Erase(2048u, 256u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_ADDRESS);
    UT_CHECK_EQ(Fls_Erase(0u, 100u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_LENGTH);
    UT_CHECK_EQ(Fls_Erase(0u, 0u), E_NOT_OK);
    UT_CHECK_EQ(Fls_Erase(1024u, 1280u), E_NOT_OK);          /* beyond the device */
    UT_CHECK_EQ(Fls_Erase(1024u, 256u), E_NOT_OK);           /* half a 512 byte sector */
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_LENGTH);

    /* Write: page aligned start and end, data pointer. */
    UT_CHECK_EQ(Fls_Write(4u, buffer, 8u), E_NOT_OK);        /* 8 byte pages in range 0 */
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_ADDRESS);
    UT_CHECK_EQ(Fls_Write(8u, buffer, 12u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_LENGTH);
    UT_CHECK_EQ(Fls_Write(8u, NULL_PTR, 8u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_DATA);
    UT_CHECK_EQ(Fls_Write(2044u, buffer, 8u), E_NOT_OK);     /* runs off the end */
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_LENGTH);

    /* Read / compare / blank check: any address and length inside the device. */
    UT_CHECK_EQ(Fls_Read(2048u, buffer, 1u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_ADDRESS);
    UT_CHECK_EQ(Fls_Read(2040u, buffer, 9u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_LENGTH);
    UT_CHECK_EQ(Fls_Read(0u, NULL_PTR, 4u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_DATA);
    UT_CHECK_EQ(Fls_Compare(0u, NULL_PTR, 4u), E_NOT_OK);
    UT_CHECK_EQ(Fls_Compare(0u, buffer, 0u), E_NOT_OK);
    UT_CHECK_EQ(Fls_BlankCheck(0u, 0u), E_NOT_OK);
    UT_CHECK_EQ(Fls_BlankCheck(4096u, 1u), E_NOT_OK);

    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_IDLE);
    UT_CHECK_EQ(end_calls + error_calls, 0);

    Fls_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det_error(), FLS_E_PARAM_POINTER);
}

static void test_write_read_with_budget(void)
{
    uint8 data[64];
    uint8 readback[64];
    uint32 i;

    setup();
    for (i = 0u; i < sizeof(data); i++) {
        data[i] = (uint8)(i * 3u + 1u);
    }

    UT_REQUIRE_EQ(Fls_Write(16u, data, 64u), E_OK);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_BUSY);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_PENDING);
    UT_CHECK_EQ(run_job(), 4);                    /* 64 bytes, 16 per call */
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(end_calls, 1);
    UT_CHECK_MEM(&Fls_Hw_Sim_GetImage()[16], data, 64u);

    UT_REQUIRE_EQ(Fls_Read(18u, readback, 37u), E_OK);     /* unaligned read */
    UT_CHECK_EQ(run_job(), 3);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_MEM(readback, &data[2], 37u);

    /* Fast mode: 64 bytes per call. */
    Fls_SetMode(MEMIF_MODE_FAST);
    UT_REQUIRE_EQ(Fls_Read(16u, readback, 64u), E_OK);
    UT_CHECK_EQ(run_job(), 1);
    UT_CHECK_MEM(readback, data, 64u);
    UT_CHECK_EQ(end_calls, 3);
    UT_CHECK_EQ(error_calls, 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_busy_is_rejected(void)
{
    uint8 data[16] = { 1, 2, 3 };

    setup();
    UT_REQUIRE_EQ(Fls_Write(0u, data, 16u), E_OK);
    UT_CHECK_EQ(Fls_Read(0u, data, 4u), E_NOT_OK);
    UT_CHECK_EQ(Fls_Erase(256u, 256u), E_NOT_OK);
    Fls_SetMode(MEMIF_MODE_FAST);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 3);
    UT_CHECK_EQ(last_det_error(), FLS_E_BUSY);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
}

static void test_erase(void)
{
    uint8 data[8] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88 };
    uint8* image;

    setup();
    image = Fls_Hw_Sim_GetImage();
    UT_REQUIRE_EQ(Fls_Write(256u, data, 8u), E_OK);
    (void)run_job();
    UT_REQUIRE_EQ(Fls_Write(1536u, data, 8u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(image[256], 0x11);
    UT_CHECK_EQ(image[1536], 0x11);

    /* Sectors 1..3 of range 0 and both sectors of range 1: 5 sectors, 1 per call. */
    UT_REQUIRE_EQ(Fls_Erase(256u, 768u + 1024u), E_OK);
    UT_CHECK_EQ(run_job(), 5);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(image[256], 0xFF);
    UT_CHECK_EQ(image[1536], 0xFF);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 5);

    /* Fast mode erases two sectors per call. */
    Fls_SetMode(MEMIF_MODE_FAST);
    UT_REQUIRE_EQ(Fls_Erase(0u, 1024u), E_OK);
    UT_CHECK_EQ(run_job(), 2);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 9);

    /* An erased page can be programmed again. */
    UT_REQUIRE_EQ(Fls_Write(256u, data, 8u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 0);
}

static void test_write_across_ranges(void)
{
    uint8 data[24];
    uint32 i;

    setup();
    for (i = 0u; i < sizeof(data); i++) {
        data[i] = (uint8)(0xA0u + i);
    }
    /* Last 8-byte page of range 0 and four 4-byte pages of range 1. */
    UT_REQUIRE_EQ(Fls_Write(1016u, data, 24u), E_OK);
    UT_CHECK_EQ(run_job(), 2);                    /* 8 bytes up to the boundary, then 16 */
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_MEM(&Fls_Hw_Sim_GetImage()[1016], data, 24u);
    /* 4-byte alignment is enough in range 1. */
    UT_REQUIRE_EQ(Fls_Write(1044u, data, 4u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
}

static void test_compare_and_blank_check(void)
{
    uint8 data[40];
    uint8 other[40];
    uint32 i;

    setup();
    for (i = 0u; i < sizeof(data); i++) {
        data[i]  = (uint8)i;
        other[i] = (uint8)i;
    }
    other[39] ^= 0x01u;

    UT_REQUIRE_EQ(Fls_BlankCheck(0u, 2048u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);

    UT_REQUIRE_EQ(Fls_Write(512u, data, 40u), E_OK);
    (void)run_job();

    UT_REQUIRE_EQ(Fls_Compare(512u, data, 40u), E_OK);
    UT_CHECK_EQ(run_job(), 3);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);

    error_calls = 0;
    UT_REQUIRE_EQ(Fls_Compare(512u, other, 40u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_BLOCK_INCONSISTENT);
    UT_CHECK_EQ(error_calls, 1);

    UT_REQUIRE_EQ(Fls_BlankCheck(500u, 20u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_BLOCK_INCONSISTENT);
    UT_REQUIRE_EQ(Fls_BlankCheck(552u, 100u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 0);
}

static void test_cancel(void)
{
    uint8 data[64] = { 0 };

    setup();
    Fls_Cancel();                                 /* nothing pending: no effect */
    UT_CHECK_EQ(error_calls, 0);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);

    UT_REQUIRE_EQ(Fls_Write(0u, data, 64u), E_OK);
    Fls_MainFunction();
    Fls_Cancel();
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_IDLE);
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_CANCELED);
    UT_CHECK_EQ(error_calls, 1);
    UT_CHECK_EQ(end_calls, 0);
    Fls_MainFunction();
    UT_CHECK_EQ(Fls_Hw_Sim_GetProgrammedBytes(), 16);

    /* A new job is accepted right away. */
    UT_REQUIRE_EQ(Fls_Read(0u, data, 8u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
}

static void test_job_chained_from_notification(void)
{
    uint8 data[8] = { 9, 8, 7, 6, 5, 4, 3, 2 };

    setup();
    chain_on_end = 1;
    UT_REQUIRE_EQ(Fls_Write(0u, data, 8u), E_OK);
    Fls_MainFunction();
    UT_CHECK_EQ(end_calls, 1);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_BUSY);     /* the chained read */
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_PENDING);
    Fls_MainFunction();
    UT_CHECK_EQ(end_calls, 2);
    UT_CHECK_EQ(Fls_GetStatus(), MEMIF_IDLE);
}

static void test_hardware_failures(void)
{
    uint8 data[16] = { 0x5A, 0x5A };
    uint8 readback[16];

    setup();
    Fls_Hw_Sim_FailProgram(1u);
    UT_REQUIRE_EQ(Fls_Write(0u, data, 16u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(error_calls, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 1);
    UT_CHECK_EQ(last_det_error(), FLS_E_WRITE_FAILED);

    Fls_Hw_Sim_FailErase(1u);
    UT_REQUIRE_EQ(Fls_Erase(0u, 256u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(last_det_error(), FLS_E_ERASE_FAILED);

    Fls_Hw_Sim_FailRead(1u);
    UT_REQUIRE_EQ(Fls_Read(0u, readback, 16u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(last_det_error(), FLS_E_READ_FAILED);

    Fls_Hw_Sim_FailRead(1u);
    UT_REQUIRE_EQ(Fls_Compare(0u, data, 16u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(last_det_error(), FLS_E_COMPARE_FAILED);
    UT_CHECK_EQ(error_calls, 4);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 4);

    /* The driver recovers. */
    UT_REQUIRE_EQ(Fls_Write(0u, data, 16u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
}

static void test_nor_rules_are_enforced(void)
{
    uint8 data[8]  = { 1, 2, 3, 4, 5, 6, 7, 8 };
    uint8 zeros[8] = { 0 };

    setup();
    UT_REQUIRE_EQ(Fls_Write(1024u, data, 4u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);

    /* Same page again, even with a value that only clears bits. */
    UT_REQUIRE_EQ(Fls_Write(1024u, zeros, 4u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK_EQ(Fls_Hw_Sim_GetViolationCount(), 1);
    UT_CHECK_EQ(Fls_Hw_Sim_GetImage()[1024], 1);

    /* The neighbouring page is still free. */
    UT_REQUIRE_EQ(Fls_Write(1028u, data, 4u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
}

static void test_power_loss(void)
{
    uint8 data[32];
    uint32 i;

    setup();
    for (i = 0u; i < sizeof(data); i++) {
        data[i] = (uint8)(i + 1u);
    }
    Fls_Hw_Sim_PowerLossAfterProgramBytes(20u);
    UT_REQUIRE_EQ(Fls_Write(0u, data, 32u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    UT_CHECK(Fls_Hw_Sim_IsPowerLost() == TRUE);
    UT_CHECK_EQ(Fls_Hw_Sim_GetProgrammedBytes(), 20);
    UT_CHECK_EQ(Fls_Hw_Sim_GetImage()[19], 20);
    UT_CHECK_EQ(Fls_Hw_Sim_GetImage()[20], 0xFF);

    /* Everything fails until the power is back; the image survives the re-init. */
    UT_REQUIRE_EQ(Fls_Read(0u, data, 4u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);

    Fls_Hw_Sim_PowerOn();
    Fls_Init(&config);
    UT_REQUIRE_EQ(Fls_Read(16u, data, 8u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_OK);
    UT_CHECK_EQ(data[3], 20);
    UT_CHECK_EQ(data[4], 0xFF);

    /* Interrupted erase: first half erased, second half untouched. */
    Fls_Hw_Sim_PowerLossAtErase(1u);
    UT_REQUIRE_EQ(Fls_Erase(0u, 256u), E_OK);
    (void)run_job();
    UT_CHECK_EQ(Fls_GetJobResult(), MEMIF_JOB_FAILED);
    Fls_Hw_Sim_PowerOn();
    UT_CHECK_EQ(Fls_Hw_Sim_GetImage()[0], 0xFF);
    UT_CHECK_EQ(Fls_Hw_Sim_GetEraseCount(), 0);
}

static void test_version_info(void)
{
    Std_VersionInfoType info;

    setup();
    Fls_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, FLS_MODULE_ID);
    UT_CHECK_EQ(info.vendorID, FLS_VENDOR_ID);
}

int main(void)
{
    UT_RUN(test_init);
    UT_RUN(test_uninit_is_rejected);
    UT_RUN(test_parameter_checks);
    UT_RUN(test_write_read_with_budget);
    UT_RUN(test_busy_is_rejected);
    UT_RUN(test_erase);
    UT_RUN(test_write_across_ranges);
    UT_RUN(test_compare_and_blank_check);
    UT_RUN(test_cancel);
    UT_RUN(test_job_chained_from_notification);
    UT_RUN(test_hardware_failures);
    UT_RUN(test_nor_rules_are_enforced);
    UT_RUN(test_power_loss);
    UT_RUN(test_version_info);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
