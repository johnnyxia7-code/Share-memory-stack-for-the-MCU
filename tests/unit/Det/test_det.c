#include "Det.h"
#include "utest.h"

static int      callout_calls;
static uint16   callout_module;
static uint8    callout_error;

static Std_ReturnType callout(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 ErrorId)
{
    (void)InstanceId;
    (void)ApiId;
    callout_calls++;
    callout_module = ModuleId;
    callout_error  = ErrorId;
    return E_OK;
}

static void test_counts_and_log(void)
{
    Det_LogEntryType entry;

    Det_Init(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetLastEntry(&entry), E_NOT_OK);

    UT_CHECK_EQ(Det_ReportError(50u, 1u, 0x0Au, 0x02u), E_OK);
    UT_CHECK_EQ(Det_ReportRuntimeError(35u, 0u, 0x42u, 0x84u), E_OK);
    UT_CHECK_EQ(Det_ReportTransientFault(80u, 0u, 0x06u, 0x01u), E_OK);

    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_TRANSIENT), 1);
    UT_CHECK_EQ(Det_GetLogSize(), 3);

    UT_REQUIRE_EQ(Det_GetLogEntry(0u, &entry), E_OK);
    UT_CHECK_EQ(entry.ModuleId, 50);
    UT_CHECK_EQ(entry.InstanceId, 1);
    UT_CHECK_EQ(entry.ApiId, 0x0A);
    UT_CHECK_EQ(entry.ErrorId, 0x02);
    UT_CHECK_EQ(entry.Kind, DET_KIND_DEVELOPMENT);

    UT_REQUIRE_EQ(Det_GetLastEntry(&entry), E_OK);
    UT_CHECK_EQ(entry.ModuleId, 80);
    UT_CHECK_EQ(entry.Kind, DET_KIND_TRANSIENT);
    UT_CHECK_EQ(Det_GetLogEntry(3u, &entry), E_NOT_OK);
}

static void test_ring_log_keeps_newest(void)
{
    Det_LogEntryType entry;
    uint8 i;

    Det_Init(NULL_PTR);
    for (i = 0u; i < 40u; i++) {
        (void)Det_ReportError(60u, 0u, 0u, i);
    }
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 40);
    UT_CHECK_EQ(Det_GetLogSize(), 16);
    UT_REQUIRE_EQ(Det_GetLogEntry(0u, &entry), E_OK);
    UT_CHECK_EQ(entry.ErrorId, 24);
    UT_REQUIRE_EQ(Det_GetLastEntry(&entry), E_OK);
    UT_CHECK_EQ(entry.ErrorId, 39);
}

static void test_callout(void)
{
    Det_Init(NULL_PTR);
    callout_calls = 0;
    Det_SetCallout(DET_KIND_DEVELOPMENT, callout);
    (void)Det_ReportError(53u, 0u, 1u, 7u);
    (void)Det_ReportRuntimeError(53u, 0u, 1u, 8u);
    UT_CHECK_EQ(callout_calls, 1);
    UT_CHECK_EQ(callout_module, 53);
    UT_CHECK_EQ(callout_error, 7);
    Det_SetCallout(DET_KIND_DEVELOPMENT, NULL_PTR);
    (void)Det_ReportError(53u, 0u, 1u, 9u);
    UT_CHECK_EQ(callout_calls, 1);
}

static void test_version_info(void)
{
    Std_VersionInfoType info;

    Det_Init(NULL_PTR);
    Det_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, DET_MODULE_ID);
    Det_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
}

int main(void)
{
    UT_RUN(test_counts_and_log);
    UT_RUN(test_ring_log_keeps_newest);
    UT_RUN(test_callout);
    UT_RUN(test_version_info);
    return UT_RESULT();
}
