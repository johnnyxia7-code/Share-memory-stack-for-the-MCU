/* Unit test of the FiM with a stubbed Dem. */
#include "FiM.h"
#include "FiM_Cfg.h"
#include "Det.h"
#include "utest.h"

#define EV_PRESSURE   1u
#define EV_VOLTAGE    2u
#define EV_SENSOR     3u
#define EV_MISSING    4u

static Dem_MonitorStatusType monitor_status[5];
static int                   monitor_calls;

Std_ReturnType Dem_GetMonitorStatus(Dem_EventIdType EventID, Dem_MonitorStatusType* MonitorStatus)
{
    Std_ReturnType retVal;
    monitor_calls++;
    if ((EventID == 0u) || (EventID >= EV_MISSING)) {
        retVal = E_NOT_OK;
    } else {
        *MonitorStatus = monitor_status[EventID];
        retVal = E_OK;
    }

    return retVal;
}

static const FiM_InhibitionCfgType fuel_pump[] = {
    { EV_PRESSURE, FIM_LAST_FAILED },
    { EV_VOLTAGE, FIM_TESTED_AND_FAILED },
    { EV_MISSING, FIM_LAST_FAILED }
};
static const FiM_InhibitionCfgType heater[]    = { { EV_SENSOR, FIM_NOT_TESTED } };
static const FiM_InhibitionCfgType self_test[] = { { EV_SENSOR, FIM_TESTED } };

static const FiM_FidCfgType fids[] = {
    { fuel_pump, 3u },
    { heater, 1u },
    { self_test, 1u },
    { NULL_PTR, 0u }
};

const FiM_ConfigType FiM_Config = { fids, 4u, TRUE };

static boolean permission(FiM_FunctionIdType fid)
{
    boolean result = FALSE;

    UT_CHECK_EQ(FiM_GetFunctionPermission(fid, &result), E_OK);
    return result;
}

static void start(const FiM_ConfigType* cfg)
{
    monitor_status[EV_PRESSURE] = DEM_MONITOR_STATUS_TNCTOC;
    monitor_status[EV_VOLTAGE]  = DEM_MONITOR_STATUS_TNCTOC;
    monitor_status[EV_SENSOR]   = DEM_MONITOR_STATUS_TNCTOC;
    Det_Init(NULL_PTR);
    FiM_Init(cfg);
    FiM_DemInit();
}

static void test_init_sequence(void)
{
    boolean result = TRUE;

    Det_Init(NULL_PTR);
    FiM_Init(&FiM_Config);
    /* Not usable before the Dem has finished its initialisation. */
    UT_CHECK_EQ(FiM_GetFunctionPermission(FiMConf_FiMFID_FuelPump, &result), E_NOT_OK);
    UT_CHECK_EQ(result, FALSE);
    FiM_DemTriggerOnMonitorStatus(EV_PRESSURE);     /* ignored until FiM_DemInit() */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);

    /* The restored monitor status is evaluated in FiM_DemInit(). */
    monitor_status[EV_PRESSURE] = DEM_MONITOR_STATUS_TF | DEM_MONITOR_STATUS_TNCTOC;
    monitor_status[EV_VOLTAGE]  = DEM_MONITOR_STATUS_TNCTOC;
    monitor_status[EV_SENSOR]   = DEM_MONITOR_STATUS_TNCTOC;
    FiM_DemInit();
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), FALSE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_Heater), FALSE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_SelfTest), TRUE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_Unrestricted), TRUE);
}

static void test_inhibition_masks(void)
{
    start(&FiM_Config);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), TRUE);

    /* LAST_FAILED: the failed bit alone inhibits. */
    monitor_status[EV_PRESSURE] = DEM_MONITOR_STATUS_TF;
    FiM_DemTriggerOnMonitorStatus(EV_PRESSURE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), FALSE);
    monitor_status[EV_PRESSURE] = 0u;
    FiM_DemTriggerOnMonitorStatus(EV_PRESSURE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), TRUE);

    /* TESTED_AND_FAILED: failed from an earlier cycle does not inhibit. */
    monitor_status[EV_VOLTAGE] = DEM_MONITOR_STATUS_TF | DEM_MONITOR_STATUS_TNCTOC;
    FiM_DemTriggerOnMonitorStatus(EV_VOLTAGE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), TRUE);
    monitor_status[EV_VOLTAGE] = DEM_MONITOR_STATUS_TF;
    FiM_DemTriggerOnMonitorStatus(EV_VOLTAGE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), FALSE);
    monitor_status[EV_VOLTAGE] = 0u;
    FiM_DemTriggerOnMonitorStatus(EV_VOLTAGE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), TRUE);

    /* NOT_TESTED and TESTED are complementary. */
    UT_CHECK_EQ(permission(FiMConf_FiMFID_Heater), FALSE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_SelfTest), TRUE);
    monitor_status[EV_SENSOR] = 0u;
    FiM_DemTriggerOnMonitorStatus(EV_SENSOR);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_Heater), TRUE);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_SelfTest), FALSE);

    /* A trigger of an unrelated event does not query the Dem. */
    monitor_calls = 0;
    FiM_DemTriggerOnMonitorStatus(9u);
    UT_CHECK_EQ(monitor_calls, 0);
    /* Permission queries are answered from the stored state. */
    (void)permission(FiMConf_FiMFID_FuelPump);
    UT_CHECK_EQ(monitor_calls, 0);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

static void test_function_availability(void)
{
    start(&FiM_Config);
    UT_CHECK_EQ(FiM_SetFunctionAvailable(FiMConf_FiMFID_Unrestricted, FALSE), E_OK);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_Unrestricted), FALSE);
    UT_CHECK_EQ(FiM_SetFunctionAvailable(FiMConf_FiMFID_Unrestricted, TRUE), E_OK);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_Unrestricted), TRUE);

    /* Not available wins over "not inhibited", and inhibition survives it. */
    monitor_status[EV_PRESSURE] = DEM_MONITOR_STATUS_TF;
    FiM_DemTriggerOnMonitorStatus(EV_PRESSURE);
    UT_CHECK_EQ(FiM_SetFunctionAvailable(FiMConf_FiMFID_FuelPump, FALSE), E_OK);
    UT_CHECK_EQ(FiM_SetFunctionAvailable(FiMConf_FiMFID_FuelPump, TRUE), E_OK);
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), FALSE);
}

static void test_polling_mode(void)
{
    FiM_ConfigType cfg = FiM_Config;

    cfg.EventUpdateTriggeredByDem = FALSE;
    start(&cfg);
    monitor_status[EV_PRESSURE] = DEM_MONITOR_STATUS_TF;
    FiM_DemTriggerOnMonitorStatus(EV_PRESSURE);     /* not used in polling mode */
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), TRUE);
    FiM_MainFunction();
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), FALSE);

    /* In triggered mode the main function does nothing. */
    start(&FiM_Config);
    monitor_status[EV_PRESSURE] = DEM_MONITOR_STATUS_TF;
    FiM_MainFunction();
    UT_CHECK_EQ(permission(FiMConf_FiMFID_FuelPump), TRUE);
}

static void test_errors(void)
{
    boolean result = TRUE;
    FiM_ConfigType bad = FiM_Config;
    Std_VersionInfoType version;

    start(&FiM_Config);
    UT_CHECK_EQ(FiM_GetFunctionPermission(4u, &result), E_NOT_OK);
    UT_CHECK_EQ(result, FALSE);
    UT_CHECK_EQ(FiM_GetFunctionPermission(FiMConf_FiMFID_FuelPump, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(FiM_SetFunctionAvailable(4u, TRUE), E_NOT_OK);
    FiM_DemTriggerOnMonitorStatus(0u);
    FiM_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 5);
    FiM_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, FIM_MODULE_ID);

    Det_Init(NULL_PTR);
    FiM_Init(NULL_PTR);
    UT_CHECK_EQ(FiM_GetFunctionPermission(FiMConf_FiMFID_FuelPump, &result), E_NOT_OK);
    FiM_DemInit();
    FiM_DemTriggerOnMonitorStatus(EV_PRESSURE);
    UT_CHECK_EQ(FiM_SetFunctionAvailable(0u, TRUE), E_NOT_OK);
    bad.NumFids = FIM_MAX_NUMBER_OF_FIDS + 1u;
    FiM_Init(&bad);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 6);
}

int main(void)
{
    UT_RUN(test_init_sequence);
    UT_RUN(test_inhibition_masks);
    UT_RUN(test_function_availability);
    UT_RUN(test_polling_mode);
    UT_RUN(test_errors);
    return UT_RESULT();
}
