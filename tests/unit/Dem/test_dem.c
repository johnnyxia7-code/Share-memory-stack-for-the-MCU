/* Unit test of the Dem with stubbed NvM and FiM. */
#include <string.h>

#include "Dem.h"
#include "Dem_Cfg.h"
#include "Dem_NvData.h"
#include "Det.h"
#include "FiM.h"
#include "NvM.h"
#include "utest.h"

#define EV_A    DemConf_DemEventParameter_EV_A
#define EV_B    DemConf_DemEventParameter_EV_B
#define EV_C1   DemConf_DemEventParameter_EV_C1
#define EV_C2   DemConf_DemEventParameter_EV_C2
#define EV_D    DemConf_DemEventParameter_EV_D
#define EV_E    DemConf_DemEventParameter_EV_E
#define EV_F    DemConf_DemEventParameter_EV_F
#define EV_G    DemConf_DemEventParameter_EV_G
#define EV_H    DemConf_DemEventParameter_EV_H

#define DTC_A   0x123456u
#define DTC_B   0x234567u
#define DTC_C   0x345678u
#define DTC_D   0x456789u
#define DTC_E   0x56789Au
#define DTC_F   0x6789ABu
#define DTC_H   0x789ABCu

#define CLIENT  DemConf_DemClient_DCM
#define OTHER   DemConf_DemClient_OTHER
#define PRIMARY DEM_DTC_ORIGIN_PRIMARY_MEMORY

#define PASSED  DEM_EVENT_STATUS_PASSED
#define FAILED  DEM_EVENT_STATUS_FAILED

/* ------------------------------------------------------------------------- */
/* Stubs and callbacks                                                        */
/* ------------------------------------------------------------------------- */
static NvM_RequestResultType nvm_status_result;
static NvM_RequestResultType nvm_memory_result;
static Std_ReturnType        nvm_write_return;
static int                   nvm_set_status_calls[2];
static int                   nvm_write_calls[2];

static int nvm_index(NvM_BlockIdType id)
{
    return (id == DemConf_NvStatusBlock) ? 0 : 1;
}

Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType* RequestResultPtr)
{
    *RequestResultPtr = (BlockId == DemConf_NvStatusBlock) ? nvm_status_result : nvm_memory_result;
    return E_OK;
}

Std_ReturnType NvM_SetRamBlockStatus(NvM_BlockIdType BlockId, boolean BlockChanged)
{
    if (BlockChanged) {
        nvm_set_status_calls[nvm_index(BlockId)]++;
    }
    return E_OK;
}

Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void* NvM_SrcPtr)
{
    (void)NvM_SrcPtr;
    nvm_write_calls[nvm_index(BlockId)]++;
    return nvm_write_return;
}

static int             fim_init_calls;
static int             fim_trigger_calls;
static Dem_EventIdType fim_last_event;

void FiM_DemInit(void)
{
    fim_init_calls++;
}

void FiM_DemTriggerOnMonitorStatus(Dem_EventIdType EventId)
{
    fim_trigger_calls++;
    fim_last_event = EventId;
}

static uint8 data_speed[2];
static uint8 data_temp;
static uint8 data_ext[2];
static Std_ReturnType data_temp_return;

static Std_ReturnType read_speed(uint8* Buffer)
{
    Buffer[0] = data_speed[0];
    Buffer[1] = data_speed[1];
    return E_OK;
}

static Std_ReturnType read_temp(uint8* Buffer)
{
    Buffer[0] = data_temp;
    return data_temp_return;
}

static Std_ReturnType read_ext(uint8* Buffer)
{
    Buffer[0] = data_ext[0];
    Buffer[1] = data_ext[1];
    return E_OK;
}

static int   cb_event_a_calls;
static uint8 cb_event_a_old;
static uint8 cb_event_a_new;
static int   cb_general_calls;
static int   cb_dtc_calls;
static uint32 cb_dtc_last;
static uint8 cb_dtc_old;
static uint8 cb_dtc_new;
static int   cb_data_changed_calls;
static int   cb_init_monitor_calls;
static uint8 cb_init_monitor_reason;
static boolean cb_clear_allowed;
static int   cb_clear_start_calls;
static int   cb_clear_finish_calls;

static Std_ReturnType cb_event_a(Dem_UdsStatusByteType o, Dem_UdsStatusByteType n)
{
    cb_event_a_calls++;
    cb_event_a_old = o;
    cb_event_a_new = n;
    return E_OK;
}

static Std_ReturnType cb_general(Dem_EventIdType id, Dem_UdsStatusByteType o, Dem_UdsStatusByteType n)
{
    (void)id; (void)o; (void)n;
    cb_general_calls++;
    return E_OK;
}

static Std_ReturnType cb_dtc(uint32 dtc, Dem_UdsStatusByteType o, Dem_UdsStatusByteType n)
{
    cb_dtc_calls++;
    cb_dtc_last = dtc;
    cb_dtc_old  = o;
    cb_dtc_new  = n;
    return E_OK;
}

static Std_ReturnType cb_data_changed(Dem_EventIdType id)
{
    (void)id;
    cb_data_changed_calls++;
    return E_OK;
}

static Std_ReturnType cb_init_monitor(Dem_InitMonitorReasonType reason)
{
    cb_init_monitor_calls++;
    cb_init_monitor_reason = reason;
    return E_OK;
}

static Std_ReturnType cb_clear_allowed_fn(boolean* Allowed)
{
    *Allowed = cb_clear_allowed;
    return E_OK;
}

static Std_ReturnType cb_clear_start(uint32 dtc, Dem_DTCFormatType f, Dem_DTCOriginType o)
{
    (void)dtc; (void)f; (void)o;
    cb_clear_start_calls++;
    return E_OK;
}

static Std_ReturnType cb_clear_finish(uint32 dtc, Dem_DTCFormatType f, Dem_DTCOriginType o)
{
    (void)dtc; (void)f; (void)o;
    cb_clear_finish_calls++;
    return E_OK;
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
static const Dem_DataElementCfgType cfg_el_speed[] = { { DEM_DATA_EXTERNAL, 2u, read_speed } };
static const Dem_DataElementCfgType cfg_el_temp[]  = { { DEM_DATA_EXTERNAL, 1u, read_temp } };
static const Dem_DidCfgType cfg_dids[] = {
    { 0xF190u, cfg_el_speed, 1u },
    { 0xF191u, cfg_el_temp, 1u }
};
static const Dem_FreezeFrameClassCfgType cfg_ff_class = { cfg_dids, 2u };
static const Dem_FreezeFrameRecordCfgType cfg_ff_records[] = {
    { 0x01u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_NO },
    { 0x02u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_YES }
};
static const Dem_DataElementCfgType cfg_ed1_elements[] = {
    { DEM_DATA_OCCCTR, 1u, NULL_PTR },
    { DEM_DATA_AGINGCTR_UPCNT, 1u, NULL_PTR }
};
static const Dem_DataElementCfgType cfg_ed2_elements[] = { { DEM_DATA_EXTERNAL, 2u, read_ext } };
static const Dem_ExtendedDataRecordCfgType cfg_ed_records[] = {
    { 0x01u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_NO, cfg_ed1_elements, 2u },
    { 0x02u, DEM_TRIGGER_ON_CONFIRMED, DEM_UPDATE_RECORD_NO, cfg_ed2_elements, 1u }
};

/*                    DTC     severity                        FU  prio aging cyc thr immed  FF class       FF records      n   ED records      n */
static const Dem_DtcCfgType cfg_dtcs[] = {
    /* 0 A */ { DTC_A, DEM_SEVERITY_CHECK_IMMEDIATELY,  0x11u, 1u, TRUE,  0u, 2u, FALSE, &cfg_ff_class, cfg_ff_records, 2u, cfg_ed_records, 2u },
    /* 1 B */ { DTC_B, DEM_SEVERITY_CHECK_AT_NEXT_HALT, 0x12u, 2u, TRUE,  0u, 3u, FALSE, NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u },
    /* 2 C */ { DTC_C, DEM_SEVERITY_MAINTENANCE_ONLY,   0x13u, 2u, FALSE, 0u, 0u, FALSE, NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u },
    /* 3 D */ { DTC_D, DEM_SEVERITY_NO_SEVERITY,        0x14u, 3u, FALSE, 0u, 0u, FALSE, NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u },
    /* 4 E */ { DTC_E, DEM_SEVERITY_NO_SEVERITY,        0x15u, 3u, FALSE, 0u, 0u, FALSE, NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u },
    /* 5 F */ { DTC_F, DEM_SEVERITY_CHECK_IMMEDIATELY,  0x16u, 1u, FALSE, 0u, 0u, TRUE,  NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u },
    /* 6 H */ { DTC_H, DEM_SEVERITY_NO_SEVERITY,        0x17u, 3u, FALSE, 0u, 0u, FALSE, NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u }
};

static const Dem_DebounceCounterCfgType cfg_debounce_a = { 1, 1, 3, -3, TRUE, 0, TRUE, 0, DEM_DEBOUNCE_FREEZE };
static const Dem_DebounceCounterCfgType cfg_debounce_h = { 2, 1, 4, -2, FALSE, 0, FALSE, 0, DEM_DEBOUNCE_RESET };

#define NO_IND  DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 0u, 0u
#define MON_INT DEM_DEBOUNCE_MONITOR_INTERNAL, NULL_PTR, NULL_PTR

/*            DTC idx          cycle thr debounce                                              EC     SC     indicator                                           init-monitor     status      data             clear-allowed */
static const Dem_EventCfgType cfg_events[] = {
    /* A  */ { 0u, 0u, 2u, DEM_DEBOUNCE_COUNTER_BASED, &cfg_debounce_a, NULL_PTR, 0u, 0u, NO_IND, cb_init_monitor, cb_event_a, cb_data_changed, NULL_PTR },
    /* B  */ { 1u, 0u, 2u, MON_INT, 0u, 0u, DemConf_DemIndicator_MIL, DEM_INDICATOR_CONTINUOUS, 2u, 2u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* C1 */ { 2u, 0u, 1u, MON_INT, 0u, 0u, NO_IND, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* C2 */ { 2u, 0u, 1u, MON_INT, 0u, 0u, NO_IND, NULL_PTR, NULL_PTR, NULL_PTR, cb_clear_allowed_fn },
    /* D  */ { 3u, 0u, 1u, MON_INT, 0x01u, 0x01u, NO_IND, cb_init_monitor, NULL_PTR, NULL_PTR, NULL_PTR },
    /* E  */ { 4u, 0u, 1u, MON_INT, 0u, 0u, NO_IND, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* F  */ { 5u, 0u, 1u, MON_INT, 0u, 0u, NO_IND, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* G  */ { DEM_DTC_INDEX_NONE, 1u, 1u, MON_INT, 0u, 0u, NO_IND, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* H  */ { 6u, 0u, 1u, DEM_DEBOUNCE_COUNTER_BASED, &cfg_debounce_h, NULL_PTR, 0x02u, 0u, NO_IND, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR }
};

static const Dem_GeneralEventStatusChangedFncType cfg_general_fncs[] = { cb_general };
static const Dem_DtcStatusChangedFncType          cfg_dtc_fncs[]     = { cb_dtc };

const Dem_ConfigType Dem_Config = {
    cfg_events, 9u,
    cfg_dtcs, 7u,
    2u, 0x01u,              /* operation cycles, cycle 0 starts automatically */
    2u, 0x03u,              /* enable conditions, all fulfilled */
    1u, 0x01u,              /* storage conditions */
    1u,                     /* indicators */
    2u,                     /* clients */
    3u,                     /* event memory entries */
    DEM_TRIGGER_ON_TEST_FAILED,
    DEM_DISPLACEMENT_PRIO_OCC,
    DEM_PROCESS_OCCCTR_TF,
    TRUE,                   /* reset confirmed bit on overflow */
    DEM_STATUS_BIT_NORMAL,
    TRUE,                   /* store testFailed */
    TRUE,                   /* aging requires tested cycle */
    0xFFu,
    DEM_DTC_TRANSLATION_ISO14229_1,
    DemConf_NvStatusBlock, DemConf_NvPrimaryBlock,
    cfg_general_fncs, 1u,
    cfg_dtc_fncs, 1u,
    cb_clear_start, cb_clear_finish
};

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static void reset_counters(void)
{
    memset(nvm_set_status_calls, 0, sizeof(nvm_set_status_calls));
    memset(nvm_write_calls, 0, sizeof(nvm_write_calls));
    fim_init_calls = 0;
    fim_trigger_calls = 0;
    cb_event_a_calls = 0;
    cb_general_calls = 0;
    cb_dtc_calls = 0;
    cb_data_changed_calls = 0;
    cb_init_monitor_calls = 0;
    cb_clear_start_calls = 0;
    cb_clear_finish_calls = 0;
}

static void cold_start_with(const Dem_ConfigType* cfg)
{
    memset(&Dem_NvStatusData, 0, sizeof(Dem_NvStatusData));
    memset(&Dem_NvPrimaryMemory, 0, sizeof(Dem_NvPrimaryMemory));
    nvm_status_result = NVM_REQ_OK;
    nvm_memory_result = NVM_REQ_OK;
    nvm_write_return  = E_OK;
    data_speed[0] = 0x12u;
    data_speed[1] = 0x34u;
    data_temp     = 0x56u;
    data_ext[0]   = 0xA1u;
    data_ext[1]   = 0xA2u;
    data_temp_return = E_OK;
    cb_clear_allowed = TRUE;
    Det_Init(NULL_PTR);
    Dem_PreInit();
    Dem_Init(cfg);
    reset_counters();
}

static void cold_start(void)
{
    cold_start_with(&Dem_Config);
}

static void power_cycle(void)
{
    Dem_Shutdown();
    Dem_PreInit();
    Dem_Init(&Dem_Config);
}

static uint8 status_of(Dem_EventIdType id)
{
    Dem_UdsStatusByteType status = 0u;

    UT_CHECK_EQ(Dem_GetEventUdsStatus(id, &status), E_OK);
    return status;
}

static uint8 dtc_status(uint32 dtc)
{
    uint8 status = 0u;

    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, dtc, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_GetStatusOfDTC(CLIENT, &status), E_OK);
    return status;
}

static uint8 entries(void)
{
    uint8 count = 0xFFu;

    UT_CHECK_EQ(Dem_GetNumberOfEventMemoryEntries(CLIENT, PRIMARY, &count), E_OK);
    return count;
}

static void restart_power_cycle(void)
{
    UT_CHECK_EQ(Dem_RestartOperationCycle(DemConf_DemOperationCycle_POWER), E_OK);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_init_defaults(void)
{
    Dem_EventIdType id;
    boolean overflow = TRUE;
    Dem_UdsStatusByteType mask = 0u;
    Std_VersionInfoType version;

    memset(&Dem_NvStatusData, 0, sizeof(Dem_NvStatusData));
    memset(&Dem_NvPrimaryMemory, 0, sizeof(Dem_NvPrimaryMemory));
    nvm_status_result = NVM_REQ_OK;
    nvm_memory_result = NVM_REQ_OK;
    reset_counters();
    Det_Init(NULL_PTR);
    Dem_PreInit();
    Dem_Init(&Dem_Config);

    for (id = EV_A; id <= EV_H; id++) {
        UT_CHECK_EQ(status_of(id), 0x50);
    }
    UT_CHECK_EQ(entries(), 0);
    UT_CHECK_EQ(Dem_GetEventMemoryOverflow(CLIENT, PRIMARY, &overflow), E_OK);
    UT_CHECK_EQ(overflow, FALSE);
    UT_CHECK_EQ(Dem_GetDTCStatusAvailabilityMask(CLIENT, &mask, PRIMARY), E_OK);
    UT_CHECK_EQ(mask, 0xFF);
    UT_CHECK_EQ(Dem_GetTranslationType(CLIENT), DEM_DTC_TRANSLATION_ISO14229_1);
    UT_CHECK_EQ(fim_init_calls, 1);
    /* Freshly created images are announced to the NvM. */
    UT_CHECK(nvm_set_status_calls[0] >= 1);
    UT_CHECK(nvm_set_status_calls[1] >= 1);
    Dem_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, DEM_MODULE_ID);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_counter_debounce(void)
{
    sint8 fdc = 0;
    Dem_DebouncingStateType state = 0u;
    Dem_MonitorStatusType monitor = 0u;

    cold_start();
    UT_CHECK_EQ(Dem_GetMonitorStatus(EV_A, &monitor), E_OK);
    UT_CHECK_EQ(monitor, DEM_MONITOR_STATUS_TNCTOC);

    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_A, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 42);
    UT_CHECK_EQ(Dem_GetDebouncingOfEvent(EV_A, &state), E_OK);
    UT_CHECK_EQ(state, DEM_TEMPORARILY_DEFECTIVE);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x50);
    UT_CHECK_EQ(fim_trigger_calls, 0);

    /* Third step reaches the threshold: qualified as failed. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x27);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_A, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 127);
    UT_CHECK_EQ(Dem_GetDebouncingOfEvent(EV_A, &state), E_OK);
    UT_CHECK_EQ(state, DEM_FINALLY_DEFECTIVE | DEM_TEST_COMPLETE);
    UT_CHECK_EQ(Dem_GetMonitorStatus(EV_A, &monitor), E_OK);
    UT_CHECK_EQ(monitor, DEM_MONITOR_STATUS_TF);
    UT_CHECK_EQ(fim_trigger_calls, 1);
    UT_CHECK_EQ(fim_last_event, EV_A);
    UT_CHECK_EQ(cb_event_a_calls, 1);
    UT_CHECK_EQ(cb_event_a_old, 0x50);
    UT_CHECK_EQ(cb_event_a_new, 0x27);

    /* Jump down: the first PREPASSED restarts from 0. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREPASSED), E_OK);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_A, &fdc), E_OK);
    UT_CHECK_EQ(fdc, -42);
    UT_CHECK_EQ(Dem_GetDebouncingOfEvent(EV_A, &state), E_OK);
    UT_CHECK_EQ(state, DEM_TEMPORARILY_HEALED);
    UT_CHECK_EQ(status_of(EV_A), 0x27);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREPASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREPASSED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x26);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_A, &fdc), E_OK);
    UT_CHECK_EQ(fdc, -128);

    /* Direct qualification and debounce reset. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(Dem_ResetEventDebounceStatus(EV_A, DEM_DEBOUNCE_STATUS_RESET), E_OK);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_A, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 0);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x27);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED), E_NOT_OK);
    UT_CHECK_EQ(Dem_ResetEventDebounceStatus(EV_B, DEM_DEBOUNCE_STATUS_RESET), E_NOT_OK);
}

static void test_monitor_internal_debounce(void)
{
    sint8 fdc = 0;
    boolean flag = FALSE;

    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, DEM_EVENT_STATUS_PREFAILED), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
    UT_CHECK_EQ(status_of(EV_C1), 0x50);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_C1, &fdc), DEM_E_NO_FDC_AVAILABLE);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0x50);

    UT_CHECK_EQ(Dem_GetEventTested(EV_C1, &flag), E_OK);
    UT_CHECK_EQ(flag, FALSE);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0x2F);
    UT_CHECK_EQ(Dem_GetEventFailed(EV_C1, &flag), E_OK);
    UT_CHECK_EQ(flag, TRUE);
    UT_CHECK_EQ(Dem_GetEventTested(EV_C1, &flag), E_OK);
    UT_CHECK_EQ(flag, TRUE);
}

/* Event B: confirmed after two failed cycles, indicator on after two failed
 * cycles and off after two healed cycles, aged after three further cycles.  */
static void test_status_bits_confirmation_healing_aging(void)
{
    Dem_IndicatorStatusType indicator = DEM_INDICATOR_BLINKING;

    cold_start();

    /* Cycle 1: failed, then passed. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0x27);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0x26);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0x64);

    /* Cycle 2: second failed cycle confirms and requests the indicator. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0xAF);
    UT_CHECK_EQ(Dem_GetIndicatorStatus(DemConf_DemIndicator_MIL, &indicator), E_OK);
    UT_CHECK_EQ(indicator, DEM_INDICATOR_CONTINUOUS);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0xAE);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0xEC);

    /* Cycle 3: not tested at all -> nothing heals. */
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0xEC);

    /* Cycle 4: tested and passed -> pending cleared, first healing cycle. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0xAC);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0xE8);

    /* Cycle 5: second healing cycle switches the indicator off. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0x68);
    UT_CHECK_EQ(Dem_GetIndicatorStatus(DemConf_DemIndicator_MIL, &indicator), E_OK);
    UT_CHECK_EQ(indicator, DEM_INDICATOR_OFF);
    UT_CHECK_EQ(entries(), 1);

    /* Cycle 6 is not tested: aging needs a tested cycle. */
    restart_power_cycle();
    UT_CHECK_EQ(Dem_NvPrimaryMemory.Entries[0].AgingCounter, 0);

    /* Cycles 7..9: three tested cycles age the entry. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    restart_power_cycle();
    UT_CHECK_EQ(Dem_NvPrimaryMemory.Entries[0].AgingCounter, 1);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0x68);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0x60);
    UT_CHECK_EQ(entries(), 0);

    /* A reoccurrence is handled like a new fault. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0x27);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(Dem_NvPrimaryMemory.Entries[0].OccurrenceCounter, 1);
}

static void test_passed_cycle_resets_confirmation(void)
{
    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    restart_power_cycle();
    /* A completely passed cycle clears pending and the trip counter. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, PASSED), E_OK);
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_B), 0x60);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_B), 0x27);     /* pending again, still not confirmed */
}

static void test_aging_with_tfslc_handling(void)
{
    Dem_ConfigType cfg = Dem_Config;

    cfg.StatusBitHandlingTfslc   = DEM_STATUS_BIT_AGING_AND_DISPLACEMENT;
    cfg.AgingRequiresTestedCycle = FALSE;
    cold_start_with(&cfg);

    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, PASSED), E_OK);
    restart_power_cycle();                  /* cycle with a failure: no aging */
    UT_CHECK_EQ(status_of(EV_A), 0x64);
    restart_power_cycle();                  /* untested cycles count here */
    UT_CHECK_EQ(entries(), 1);
    restart_power_cycle();
    UT_CHECK_EQ(entries(), 0);
    UT_CHECK_EQ(status_of(EV_A), 0x44);     /* bit 5 aged as well, pending stays (never tested passed) */
}

static void test_event_memory_data(void)
{
    uint8  buffer[32];
    uint16 size;
    uint32 total = 0u;
    static const uint8 ff1[] = { 0x01, 0x02, 0xF1, 0x90, 0x12, 0x34, 0xF1, 0x91, 0x56 };
    static const uint8 ff2_new[] = { 0x02, 0x02, 0xF1, 0x90, 0x77, 0x88, 0xF1, 0x91, 0x99 };

    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(cb_data_changed_calls, 1);
    UT_CHECK_EQ(dtc_status(DTC_A), 0x27);

    /* All freeze frame records. */
    UT_CHECK_EQ(Dem_DisableDTCRecordUpdate(CLIENT), E_OK);
    UT_CHECK_EQ(Dem_SelectFreezeFrameData(CLIENT, 0xFFu), E_OK);
    UT_CHECK_EQ(Dem_GetSizeOfFreezeFrameSelection(CLIENT, &total), E_OK);
    UT_CHECK_EQ(total, 18);
    size = 4u;
    UT_CHECK_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), DEM_BUFFER_TOO_SMALL);
    size = sizeof(buffer);
    UT_REQUIRE_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), E_OK);
    UT_CHECK_EQ(size, 9);
    UT_CHECK_MEM(buffer, ff1, 9);
    size = sizeof(buffer);
    UT_REQUIRE_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), E_OK);
    UT_CHECK_EQ(buffer[0], 0x02);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), DEM_NO_SUCH_ELEMENT);
    UT_CHECK_EQ(Dem_EnableDTCRecordUpdate(CLIENT), E_OK);

    /* Extended data: record 1 holds live counters, record 2 waits for confirmation. */
    UT_CHECK_EQ(Dem_SelectExtendedDataRecord(CLIENT, 0xFFu), E_OK);
    UT_CHECK_EQ(Dem_GetSizeOfExtendedDataRecordSelection(CLIENT, &total), E_OK);
    UT_CHECK_EQ(total, 3);
    size = sizeof(buffer);
    UT_REQUIRE_EQ(Dem_GetNextExtendedDataRecord(CLIENT, buffer, &size), E_OK);
    UT_CHECK_EQ(size, 3);
    UT_CHECK_EQ(buffer[0], 0x01);
    UT_CHECK_EQ(buffer[1], 1);              /* occurrence counter */
    UT_CHECK_EQ(buffer[2], 0);              /* aging counter */
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetNextExtendedDataRecord(CLIENT, buffer, &size), DEM_NO_SUCH_ELEMENT);
    UT_CHECK_EQ(Dem_SelectExtendedDataRecord(CLIENT, 0x02u), E_OK);
    UT_CHECK_EQ(Dem_GetSizeOfExtendedDataRecordSelection(CLIENT, &total), E_OK);
    UT_CHECK_EQ(total, 0);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetNextExtendedDataRecord(CLIENT, buffer, &size), E_OK);
    UT_CHECK_EQ(size, 0);                   /* configured, not stored yet */
    UT_CHECK_EQ(Dem_SelectExtendedDataRecord(CLIENT, 0x05u), E_OK);
    UT_CHECK_EQ(Dem_GetSizeOfExtendedDataRecordSelection(CLIENT, &total), DEM_NO_SUCH_ELEMENT);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetNextExtendedDataRecord(CLIENT, buffer, &size), DEM_NO_SUCH_ELEMENT);

    /* Second occurrence in the same cycle: record 2 is updated, record 1 kept. */
    data_speed[0] = 0x77u;
    data_speed[1] = 0x88u;
    data_temp     = 0x99u;
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_A, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_SelectFreezeFrameData(CLIENT, 0x01u), E_OK);
    size = sizeof(buffer);
    UT_REQUIRE_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), E_OK);
    UT_CHECK_MEM(buffer, ff1, 9);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), DEM_NO_SUCH_ELEMENT);
    UT_CHECK_EQ(Dem_SelectFreezeFrameData(CLIENT, 0x02u), E_OK);
    UT_CHECK_EQ(Dem_GetSizeOfFreezeFrameSelection(CLIENT, &total), E_OK);
    UT_CHECK_EQ(total, 9);
    size = sizeof(buffer);
    UT_REQUIRE_EQ(Dem_GetNextFreezeFrameData(CLIENT, buffer, &size), E_OK);
    UT_CHECK_MEM(buffer, ff2_new, 9);
    UT_CHECK_EQ(Dem_SelectFreezeFrameData(CLIENT, 0x07u), E_OK);
    UT_CHECK_EQ(Dem_GetSizeOfFreezeFrameSelection(CLIENT, &total), DEM_NO_SUCH_ELEMENT);

    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventExtendedDataRecordEx(EV_A, 0x01u, buffer, &size), E_OK);
    UT_CHECK_EQ(size, 2);
    UT_CHECK_EQ(buffer[0], 2);              /* occurrence counter */
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventExtendedDataRecordEx(EV_A, 0x02u, buffer, &size), DEM_NO_SUCH_ELEMENT);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventFreezeFrameDataEx(EV_A, 0x01u, 0xF191u, buffer, &size), E_OK);
    UT_CHECK_EQ(size, 1);
    UT_CHECK_EQ(buffer[0], 0x56);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventFreezeFrameDataEx(EV_A, 0xFFu, 0xF190u, buffer, &size), E_OK);
    UT_CHECK_EQ(buffer[0], 0x77);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventFreezeFrameDataEx(EV_A, 0x01u, 0xF1AAu, buffer, &size), DEM_NO_SUCH_ELEMENT);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventFreezeFrameDataEx(EV_B, 0x01u, 0xF190u, buffer, &size), DEM_NO_SUCH_ELEMENT);

    /* Confirmation in the next cycle captures extended data record 2. */
    restart_power_cycle();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x2F);
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_A, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_SelectExtendedDataRecord(CLIENT, 0x02u), E_OK);
    size = sizeof(buffer);
    UT_REQUIRE_EQ(Dem_GetNextExtendedDataRecord(CLIENT, buffer, &size), E_OK);
    UT_CHECK_EQ(size, 3);
    UT_CHECK_EQ(buffer[0], 0x02);
    UT_CHECK_EQ(buffer[1], 0xA1);
    UT_CHECK_EQ(buffer[2], 0xA2);
    UT_CHECK_EQ(Dem_NvPrimaryMemory.Entries[0].OccurrenceCounter, 3);

    /* A failing data callback yields 0xFF padding and a runtime error. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, PASSED), E_OK);
    data_temp_return = E_NOT_OK;
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    size = sizeof(buffer);
    UT_CHECK_EQ(Dem_GetEventFreezeFrameDataEx(EV_A, 0x02u, 0xF191u, buffer, &size), E_OK);
    UT_CHECK_EQ(buffer[0], 0xFF);
}

static void test_record_update_disable(void)
{
    cold_start();
    UT_CHECK_EQ(Dem_SelectDTC(OTHER, DTC_A, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_DisableDTCRecordUpdate(OTHER), E_OK);
    /* While the data of the DTC is being read no entry is created or changed. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x27);
    UT_CHECK_EQ(entries(), 0);
    /* Another client cannot clear it meanwhile. */
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_A, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), DEM_CLEAR_BUSY);
    UT_CHECK_EQ(Dem_EnableDTCRecordUpdate(OTHER), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), E_OK);
    UT_CHECK_EQ(entries(), 0);
}

static void test_displacement(void)
{
    boolean overflow = FALSE;

    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);   /* priority 2 */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);    /* priority 3, older */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);    /* priority 3, newer */
    UT_CHECK_EQ(entries(), 3);
    UT_CHECK_EQ(Dem_GetEventMemoryOverflow(CLIENT, PRIMARY, &overflow), E_OK);
    UT_CHECK_EQ(overflow, FALSE);

    /* Priority 1 displaces the oldest entry of the lowest priority. */
    reset_counters();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 3);
    UT_CHECK_EQ(status_of(EV_F), 0x2F);
    UT_CHECK_EQ(status_of(EV_D), 0x23);                     /* pending and confirmed reset */
    UT_CHECK_EQ(status_of(EV_E), 0x2F);
    UT_CHECK_EQ(status_of(EV_C1), 0x2F);
    UT_CHECK_EQ(Dem_GetEventMemoryOverflow(CLIENT, PRIMARY, &overflow), E_OK);
    UT_CHECK_EQ(overflow, TRUE);
    UT_CHECK_EQ(cb_dtc_calls, 2);                           /* DTC F set, DTC D changed */

    /* Same priority and already tested in this cycle: no displacement. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_H), 0x2F);
    UT_CHECK_EQ(status_of(EV_E), 0x2F);
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_H, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_SelectExtendedDataRecord(CLIENT, 0xFFu), E_OK);

    /* In the next cycle the untested entry of the same priority gives way. */
    restart_power_cycle();
    UT_CHECK_EQ(status_of(EV_E), 0x6D);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_E), 0x61);
    UT_CHECK_EQ(entries(), 3);

    /* Lower priority than everything stored: discarded. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_H), 0x2F);                     /* H was tested: E cannot displace it */
}

static void test_displacement_none_and_confirmed_trigger(void)
{
    Dem_ConfigType cfg = Dem_Config;
    boolean overflow = FALSE;

    cfg.DisplacementStrategy            = DEM_DISPLACEMENT_NONE;
    cfg.EventMemoryEntryStorageTrigger  = DEM_TRIGGER_ON_CONFIRMED;
    cold_start_with(&cfg);

    /* Event B needs two cycles: no entry before it is confirmed. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 0);
    restart_power_cycle();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 1);

    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 3);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);    /* highest priority, but no displacement */
    UT_CHECK_EQ(entries(), 3);
    UT_CHECK_EQ(status_of(EV_F), 0x2F);
    UT_CHECK_EQ(status_of(EV_D), 0x2F);
    UT_CHECK_EQ(Dem_GetEventMemoryOverflow(CLIENT, PRIMARY, &overflow), E_OK);
    UT_CHECK_EQ(overflow, TRUE);
}

static void test_displacement_full_prefers_passive(void)
{
    Dem_ConfigType cfg = Dem_Config;

    cfg.DisplacementStrategy = DEM_DISPLACEMENT_FULL;
    cold_start_with(&cfg);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);    /* priority 3, active, oldest */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);    /* priority 3 */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, FAILED), E_OK);    /* priority 3 */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, PASSED), E_OK);    /* E becomes passive */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_E), 0x22);                     /* the passive entry was displaced */
    UT_CHECK_EQ(status_of(EV_D), 0x2F);
    /* Same priority: a passive entry may be displaced as well. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_D), 0x22);
    UT_CHECK_EQ(entries(), 3);
}

static void test_filters(void)
{
    uint16 count = 0u;
    uint32 dtc = 0u;
    uint8  status = 0u;
    sint8  fdc = 0;
    Dem_DTCSeverityType severity = 0u;
    uint8  unit = 0u;

    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);   /* entry, priority 2 */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);    /* entry, priority 3 */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);    /* entry, priority 1 */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_B, FAILED), E_OK);    /* pending only, displaces DTC D */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);    /* confirmed, but no entry is free */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_D), 0x23);
    UT_CHECK_EQ(entries(), 3);

    /* Confirmed DTCs: stored ones in chronological order (newest first), then the rest. */
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x08u, DEM_DTC_FORMAT_UDS, PRIMARY, FALSE, 0u, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 3);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_F);
    UT_CHECK_EQ(status, 0x2F);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_C);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_E);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), DEM_NO_SUCH_ELEMENT);

    /* Pending DTCs. */
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x04u, DEM_DTC_FORMAT_UDS, PRIMARY, FALSE, 0u, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 4);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_B);
    UT_CHECK_EQ(status, 0x27);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_F);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_C);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_E);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), DEM_NO_SUCH_ELEMENT);

    /* Mask 0: every supported DTC in configuration order. */
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x00u, DEM_DTC_FORMAT_UDS, PRIMARY, FALSE, 0u, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 7);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_A);
    UT_CHECK_EQ(status, 0x50);

    /* testFailed mask with severity. */
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x01u, DEM_DTC_FORMAT_UDS, PRIMARY, TRUE,
                                 DEM_SEVERITY_CHECK_IMMEDIATELY, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 1);
    UT_CHECK_EQ(Dem_GetNextFilteredDTCAndSeverity(CLIENT, &dtc, &status, &severity, &unit), E_OK);
    UT_CHECK_EQ(dtc, DTC_F);
    UT_CHECK_EQ(severity, DEM_SEVERITY_CHECK_IMMEDIATELY);
    UT_CHECK_EQ(unit, 0x16);

    /* Fault detection counter filter: only DTC A is pre-failed. */
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x00u, DEM_DTC_FORMAT_UDS, PRIMARY, FALSE, 0u, TRUE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 1);
    UT_CHECK_EQ(Dem_GetNextFilteredDTCAndFDC(CLIENT, &dtc, &fdc), E_OK);
    UT_CHECK_EQ(dtc, DTC_A);
    UT_CHECK_EQ(fdc, 42);
    UT_CHECK_EQ(Dem_GetNextFilteredDTCAndFDC(CLIENT, &dtc, &fdc), DEM_NO_SUCH_ELEMENT);

    /* Unsupported format / origin. */
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x08u, DEM_DTC_FORMAT_OBD, PRIMARY, FALSE, 0u, FALSE), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x08u, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_MIRROR_MEMORY, FALSE, 0u,
                                 FALSE), E_NOT_OK);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_NOT_OK);   /* no valid filter */

    /* Single DTC information. */
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_B, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_GetDTCSelectionResult(CLIENT), E_OK);
    UT_CHECK_EQ(Dem_GetSeverityOfDTC(&severity, CLIENT), E_OK);
    UT_CHECK_EQ(severity, DEM_SEVERITY_CHECK_AT_NEXT_HALT);
    UT_CHECK_EQ(Dem_GetFunctionalUnitOfDTC(CLIENT, &unit), E_OK);
    UT_CHECK_EQ(unit, 0x12);
    UT_CHECK_EQ(Dem_GetDTCOfEvent(EV_B, DEM_DTC_FORMAT_UDS, &dtc), E_OK);
    UT_CHECK_EQ(dtc, DTC_B);
    UT_CHECK_EQ(Dem_GetDTCOfEvent(EV_G, DEM_DTC_FORMAT_UDS, &dtc), DEM_E_NO_DTC_AVAILABLE);
    UT_CHECK_EQ(Dem_GetDTCOfEvent(EV_B, DEM_DTC_FORMAT_OBD, &dtc), DEM_E_NO_DTC_AVAILABLE);
}

static void test_selection_errors(void)
{
    uint8 status = 0u;

    cold_start();
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, 0xABCDEFu, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_GetDTCSelectionResult(CLIENT), DEM_WRONG_DTC);
    UT_CHECK_EQ(Dem_GetStatusOfDTC(CLIENT, &status), DEM_WRONG_DTC);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), DEM_WRONG_DTC);
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_A, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PERMANENT_MEMORY), E_OK);
    UT_CHECK_EQ(Dem_GetDTCSelectionResultForClearDTC(CLIENT), DEM_WRONG_DTCORIGIN);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), DEM_WRONG_DTCORIGIN);
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DEM_DTC_GROUP_ALL_DTCS, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_GetDTCSelectionResultForClearDTC(CLIENT), E_OK);
    UT_CHECK_EQ(Dem_GetStatusOfDTC(CLIENT, &status), DEM_WRONG_DTC);    /* a group has no status */
    UT_CHECK_EQ(Dem_SelectFreezeFrameData(CLIENT, 0xFFu), DEM_WRONG_DTC);
    UT_CHECK_EQ(Dem_SelectExtendedDataRecord(CLIENT, 0xFFu), DEM_WRONG_DTC);
}

static void test_clear(void)
{
    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C2, FAILED), E_OK);
    UT_CHECK_EQ(Dem_RestartOperationCycle(DemConf_DemOperationCycle_DRIVING), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_G, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 2);
    reset_counters();

    /* Single DTC. */
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_A, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x50);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(cb_init_monitor_calls, 1);
    UT_CHECK_EQ(cb_init_monitor_reason, DEM_INIT_MONITOR_CLEAR);
    UT_CHECK_EQ(cb_clear_start_calls, 1);
    UT_CHECK_EQ(cb_clear_finish_calls, 1);
    UT_CHECK_EQ(cb_dtc_calls, 1);
    UT_CHECK_EQ(cb_dtc_last, DTC_A);
    UT_CHECK_EQ(cb_dtc_new, 0x50);
    UT_CHECK_EQ(status_of(EV_C1), 0x2F);

    /* The application vetoes clearing of event C2: its DTC keeps the entry. */
    cb_clear_allowed = FALSE;
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DEM_DTC_GROUP_ALL_DTCS, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0x50);
    UT_CHECK_EQ(status_of(EV_C2), 0x2F);
    UT_CHECK_EQ(status_of(EV_G), 0x50);     /* events without DTC are cleared with "all" */
    UT_CHECK_EQ(entries(), 1);
    cb_clear_allowed = TRUE;
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), E_OK);
    UT_CHECK_EQ(status_of(EV_C2), 0x50);
    UT_CHECK_EQ(entries(), 0);

    /* Clearing is written to non-volatile memory right away. */
    Dem_MainFunction();
    UT_CHECK(nvm_write_calls[0] >= 1);
    UT_CHECK(nvm_write_calls[1] >= 1);
}

static void test_enable_and_storage_conditions(void)
{
    sint8 fdc = 0;

    cold_start();
    /* Enable condition of event D not fulfilled: reports are ignored. */
    UT_CHECK_EQ(Dem_SetEnableCondition(DemConf_DemEnableCondition_EC0, FALSE), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_NOT_OK);
    UT_CHECK_EQ(status_of(EV_D), 0x50);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);   /* other events are not affected */
    UT_CHECK_EQ(cb_init_monitor_calls, 0);
    UT_CHECK_EQ(Dem_SetEnableCondition(DemConf_DemEnableCondition_EC0, TRUE), E_OK);
    UT_CHECK_EQ(cb_init_monitor_calls, 1);
    UT_CHECK_EQ(cb_init_monitor_reason, DEM_INIT_MONITOR_REENABLED);

    /* Storage condition not fulfilled: status is updated, nothing is stored. */
    UT_CHECK_EQ(Dem_SetStorageCondition(DemConf_DemStorageCondition_SC0, FALSE), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_D), 0x2F);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(Dem_SetStorageCondition(DemConf_DemStorageCondition_SC0, TRUE), E_OK);
    UT_CHECK_EQ(cb_init_monitor_reason, DEM_INIT_MONITOR_STORAGE_REENABLED);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 2);

    /* Debounce behaviour RESET (event H) versus FREEZE (event A). */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_H, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 63);
    UT_CHECK_EQ(Dem_SetEnableCondition(DemConf_DemEnableCondition_EC1, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_H, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 0);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, DEM_EVENT_STATUS_PREFAILED), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetEnableCondition(DemConf_DemEnableCondition_EC1, TRUE), E_OK);

    UT_CHECK_EQ(Dem_SetEnableCondition(7u, TRUE), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetStorageCondition(7u, TRUE), E_NOT_OK);
}

static void test_dtc_setting(void)
{
    sint8 fdc = 0;

    cold_start();
    UT_CHECK_EQ(Dem_RestartOperationCycle(DemConf_DemOperationCycle_DRIVING), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_H, DEM_EVENT_STATUS_PREFAILED), E_OK);
    reset_counters();

    UT_CHECK_EQ(Dem_DisableDTCSetting(CLIENT), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_NOT_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x50);
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_A, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 42);                                   /* frozen */
    UT_CHECK_EQ(Dem_GetFaultDetectionCounter(EV_H, &fdc), E_OK);
    UT_CHECK_EQ(fdc, 0);                                    /* reset */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_G, FAILED), E_OK);    /* no DTC: not affected */
    UT_CHECK_EQ(status_of(EV_G), 0x2F);
    UT_CHECK_EQ(Dem_SetWIRStatus(EV_A, TRUE), E_NOT_OK);

    /* Enabled again only when no client keeps it disabled. */
    UT_CHECK_EQ(Dem_DisableDTCSetting(OTHER), E_OK);
    UT_CHECK_EQ(Dem_EnableDTCSetting(CLIENT), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_NOT_OK);
    UT_CHECK_EQ(cb_init_monitor_calls, 0);
    UT_CHECK_EQ(Dem_EnableDTCSetting(OTHER), E_OK);
    UT_CHECK_EQ(cb_init_monitor_calls, 2);                  /* events A and D have the callback */
    UT_CHECK_EQ(cb_init_monitor_reason, DEM_INIT_MONITOR_REENABLED);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_A), 0x27);
}

static void test_combined_dtc(void)
{
    cold_start();
    /* C1 tested and passed, C2 untested: the DTC is still "not completed". */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, PASSED), E_OK);
    UT_CHECK_EQ(dtc_status(DTC_C), 0x50);
    reset_counters();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C2, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0x00);
    UT_CHECK_EQ(status_of(EV_C2), 0x2F);
    UT_CHECK_EQ(dtc_status(DTC_C), 0x2F);
    UT_CHECK_EQ(cb_dtc_calls, 1);
    UT_CHECK_EQ(cb_dtc_old, 0x50);
    UT_CHECK_EQ(cb_dtc_new, 0x2F);
    UT_CHECK_EQ(entries(), 1);

    /* A second failing event of the same DTC shares the entry. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(entries(), 1);
    UT_CHECK_EQ(cb_dtc_calls, 1);                           /* combined status unchanged */
    UT_CHECK_EQ(Dem_NvPrimaryMemory.Entries[0].OccurrenceCounter, 1);

    /* The DTC stays failed until all its events passed. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C2, PASSED), E_OK);
    UT_CHECK_EQ(dtc_status(DTC_C), 0x2F);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, PASSED), E_OK);
    UT_CHECK_EQ(dtc_status(DTC_C), 0x2E);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(Dem_NvPrimaryMemory.Entries[0].OccurrenceCounter, 2);

    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_C, DEM_DTC_FORMAT_UDS, PRIMARY), E_OK);
    UT_CHECK_EQ(Dem_ClearDTC(CLIENT), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0x50);
    UT_CHECK_EQ(status_of(EV_C2), 0x50);
    UT_CHECK_EQ(entries(), 0);
}

static void test_operation_cycle_and_reset_event_status(void)
{
    cold_start();
    /* Cycle 1 has not been started yet. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_G, FAILED), E_NOT_OK);
    UT_CHECK_EQ(Dem_RestartOperationCycle(DemConf_DemOperationCycle_DRIVING), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_G, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_G), 0x2F);
    UT_CHECK_EQ(Dem_RestartOperationCycle(5u), E_NOT_OK);

    /* Dem_ResetEventStatus only before the event is tested in the cycle. */
    UT_CHECK_EQ(Dem_ResetEventStatus(EV_G), E_NOT_OK);
    UT_CHECK_EQ(Dem_RestartOperationCycle(DemConf_DemOperationCycle_DRIVING), E_OK);
    UT_CHECK_EQ(status_of(EV_G), 0x6D);
    UT_CHECK_EQ(Dem_ResetEventStatus(EV_G), E_OK);
    UT_CHECK_EQ(status_of(EV_G), 0x6C);

    /* The restart re-initialises the monitors of the cycle. */
    reset_counters();
    restart_power_cycle();
    UT_CHECK_EQ(cb_init_monitor_calls, 2);
    UT_CHECK_EQ(cb_init_monitor_reason, DEM_INIT_MONITOR_RESTART);
}

static void test_user_wir_and_availability(void)
{
    boolean available = FALSE;
    Dem_UdsStatusByteType status = 0u;

    cold_start();
    UT_CHECK_EQ(Dem_SetWIRStatus(EV_C1, TRUE), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0xD0);
    UT_CHECK_EQ(dtc_status(DTC_C), 0xD0);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0xAF);
    UT_CHECK_EQ(Dem_SetWIRStatus(EV_C1, FALSE), E_OK);
    UT_CHECK_EQ(status_of(EV_C1), 0x2F);

    /* An event with stored information cannot be switched off. */
    UT_CHECK_EQ(Dem_SetEventAvailable(EV_C1, FALSE), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetEventAvailable(EV_E, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetEventAvailable(EV_E, &available), E_OK);
    UT_CHECK_EQ(available, FALSE);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_NOT_OK);
    UT_CHECK_EQ(Dem_GetEventUdsStatus(EV_E, &status), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetEventAvailable(EV_E, TRUE), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);
}

/* While the NvM works on a block it rejects further requests for it: the Dem
 * keeps its request and repeats it once the job is finished.                 */
static void test_nvm_requests_wait_for_pending_jobs(void)
{
    cold_start();
    reset_counters();
    nvm_status_result = NVM_REQ_PENDING;
    nvm_memory_result = NVM_REQ_PENDING;

    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);    /* immediate storage configured */
    Dem_MainFunction();
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_set_status_calls[0], 0);
    UT_CHECK_EQ(nvm_set_status_calls[1], 0);
    UT_CHECK_EQ(nvm_write_calls[0], 0);
    UT_CHECK_EQ(nvm_write_calls[1], 0);

    nvm_status_result = NVM_REQ_OK;                         /* status block idle again */
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_set_status_calls[0], 1);
    UT_CHECK_EQ(nvm_write_calls[0], 1);
    UT_CHECK_EQ(nvm_set_status_calls[1], 0);
    UT_CHECK_EQ(nvm_write_calls[1], 0);

    nvm_memory_result = NVM_REQ_OK;
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_set_status_calls[1], 1);
    UT_CHECK_EQ(nvm_write_calls[1], 1);
    Dem_MainFunction();                                     /* nothing left to do */
    UT_CHECK_EQ(nvm_set_status_calls[0], 1);
    UT_CHECK_EQ(nvm_write_calls[1], 1);
}

/* Dem_Shutdown() during a pending NvM job: the mark for NvM_WriteAll() is set
 * when the job has finished, by the job end callback or the main function.    */
static void test_shutdown_during_pending_nvm_job(void)
{
    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    Dem_MainFunction();
    reset_counters();

    nvm_status_result = NVM_REQ_PENDING;
    nvm_memory_result = NVM_REQ_PENDING;
    Dem_Shutdown();
    UT_CHECK_EQ(nvm_set_status_calls[0], 0);
    UT_CHECK_EQ(nvm_set_status_calls[1], 0);

    nvm_status_result = NVM_REQ_OK;                 /* job of the status block finished */
    UT_CHECK_EQ(Dem_NvM_JobFinished(NVM_WRITE_BLOCK, NVM_REQ_OK), E_OK);
    UT_CHECK_EQ(nvm_set_status_calls[0], 1);
    UT_CHECK_EQ(nvm_set_status_calls[1], 0);

    nvm_memory_result = NVM_REQ_OK;                 /* no callback configured: main function */
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_set_status_calls[1], 1);
    Dem_MainFunction();
    (void)Dem_NvM_JobFinished(NVM_WRITE_BLOCK, NVM_REQ_OK);
    UT_CHECK_EQ(nvm_set_status_calls[0], 1);        /* marked once */
    UT_CHECK_EQ(nvm_set_status_calls[1], 1);
    UT_CHECK_EQ(nvm_write_calls[0], 0);             /* no single block writes after shutdown */
    UT_CHECK_EQ(nvm_write_calls[1], 0);

    Dem_PreInit();
    Dem_Init(&Dem_Config);
}

static void test_nvm_interaction(void)
{
    cold_start();

    /* A status change marks the status block, an entry marks the memory block. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK(nvm_set_status_calls[0] >= 1);
    UT_CHECK(nvm_set_status_calls[1] >= 1);
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_write_calls[0], 0);     /* no immediate storage configured for DTC C */
    UT_CHECK_EQ(nvm_write_calls[1], 0);

    /* DTC F is stored immediately; a busy NvM is retried. */
    nvm_write_return = E_NOT_OK;
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_write_calls[0], 1);
    UT_CHECK_EQ(nvm_write_calls[1], 1);
    nvm_write_return = E_OK;
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_write_calls[0], 2);
    UT_CHECK_EQ(nvm_write_calls[1], 2);
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_write_calls[0], 2);

    /* Shutdown marks both blocks for NvM_WriteAll(). */
    reset_counters();
    Dem_Shutdown();
    UT_CHECK_EQ(nvm_set_status_calls[0], 1);
    UT_CHECK_EQ(nvm_set_status_calls[1], 1);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, PASSED), E_NOT_OK);

    /* The images survive the power cycle (testFailed is stored as configured). */
    Dem_PreInit();
    Dem_Init(&Dem_Config);
    UT_CHECK_EQ(status_of(EV_C1), 0x6D);
    UT_CHECK_EQ(status_of(EV_F), 0x6D);
    UT_CHECK_EQ(entries(), 2);

    /* A block the NvM could not restore is replaced by cleared data. */
    Dem_Shutdown();
    nvm_memory_result = NVM_REQ_INTEGRITY_FAILED;
    Dem_PreInit();
    Dem_Init(&Dem_Config);
    UT_CHECK_EQ(entries(), 0);
    UT_CHECK_EQ(status_of(EV_C1), 0x6D);
    nvm_memory_result = NVM_REQ_OK;
    Dem_Shutdown();
    nvm_status_result = NVM_REQ_RESTORED_DEFAULTS;
    Dem_PreInit();
    Dem_Init(&Dem_Config);
    UT_CHECK_EQ(status_of(EV_C1), 0x50);
    nvm_status_result = NVM_REQ_OK;
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);     /* SetEventStatus after shutdown */
}

/* The status image is lost while the event memory image survives. */
static void test_images_restored_independently(void)
{
    uint16 count = 0u;
    uint32 dtc = 0u;
    uint8  status = 0u;

    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);
    Dem_Shutdown();
    nvm_status_result = NVM_REQ_INTEGRITY_FAILED;
    Dem_PreInit();
    Dem_Init(&Dem_Config);
    nvm_status_result = NVM_REQ_OK;
    UT_CHECK_EQ(entries(), 2);
    UT_CHECK_EQ(status_of(EV_C1), 0x50);

    /* New entries are still the most recent ones. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_D, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x08u, DEM_DTC_FORMAT_UDS, PRIMARY, FALSE, 0u, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 3);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_D);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_C);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), E_OK);
    UT_CHECK_EQ(dtc, DTC_F);
    UT_CHECK_EQ(Dem_GetNextFilteredDTC(CLIENT, &dtc, &status), DEM_NO_SUCH_ELEMENT);
}

static void test_test_failed_not_stored(void)
{
    Dem_ConfigType cfg = Dem_Config;

    cfg.StatusBitStorageTestFailed = FALSE;
    cold_start_with(&cfg);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    Dem_Shutdown();
    Dem_PreInit();
    Dem_Init(&cfg);
    UT_CHECK_EQ(status_of(EV_C1), 0x6C);
}

static void test_preinit_queue(void)
{
    cold_start();
    Dem_Shutdown();
    Dem_PreInit();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_F, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_E, PASSED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C2, FAILED), E_NOT_OK);   /* buffer of four reports is full */
    Dem_Init(&Dem_Config);
    UT_CHECK_EQ(status_of(EV_F), 0x2F);
    UT_CHECK_EQ(status_of(EV_E), 0x2E);
    UT_CHECK_EQ(status_of(EV_C1), 0x2F);
    UT_CHECK_EQ(status_of(EV_C2), 0x50);
    power_cycle();
    UT_CHECK_EQ(status_of(EV_F), 0x6D);
}

static void test_callbacks(void)
{
    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(cb_event_a_calls, 1);
    UT_CHECK_EQ(cb_general_calls, 1);
    UT_CHECK_EQ(cb_dtc_calls, 1);
    UT_CHECK_EQ(cb_dtc_last, DTC_A);
    UT_CHECK_EQ(cb_dtc_old, 0x50);
    UT_CHECK_EQ(cb_dtc_new, 0x27);
    UT_CHECK_EQ(cb_data_changed_calls, 1);
    UT_CHECK_EQ(fim_trigger_calls, 1);
    /* Repeating the same result changes nothing. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_A, FAILED), E_OK);
    UT_CHECK_EQ(cb_event_a_calls, 1);
    UT_CHECK_EQ(cb_general_calls, 1);
    UT_CHECK_EQ(cb_dtc_calls, 1);
    UT_CHECK_EQ(cb_data_changed_calls, 1);
    UT_CHECK_EQ(fim_trigger_calls, 1);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
}

static void test_availability_mask(void)
{
    Dem_ConfigType cfg = Dem_Config;
    uint16 count = 0u;

    cfg.DtcStatusAvailabilityMask = 0x09u;      /* testFailed and confirmedDTC only */
    cold_start_with(&cfg);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, FAILED), E_OK);
    UT_CHECK_EQ(dtc_status(DTC_C), 0x09);
    UT_CHECK_EQ(cb_dtc_old, 0x00);
    UT_CHECK_EQ(cb_dtc_new, 0x09);
    UT_CHECK_EQ(Dem_SetDTCFilter(CLIENT, 0x04u, DEM_DTC_FORMAT_UDS, PRIMARY, FALSE, 0u, FALSE), E_OK);
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_OK);
    UT_CHECK_EQ(count, 0);                      /* pending is not supported by this mask */
}

static void test_det_errors(void)
{
    Dem_UdsStatusByteType status = 0u;
    uint8  byte = 0u;
    uint16 count = 0u;
    Dem_ConfigType bad = Dem_Config;

    cold_start();
    UT_CHECK_EQ(Dem_SetEventStatus(0u, FAILED), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(20u, FAILED), E_NOT_OK);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_C1, 9u), E_NOT_OK);
    UT_CHECK_EQ(Dem_GetEventUdsStatus(EV_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Dem_GetStatusOfDTC(CLIENT, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Dem_GetStatusOfDTC(CLIENT, &byte), E_NOT_OK);       /* nothing selected */
    UT_CHECK_EQ(Dem_GetStatusOfDTC(5u, &byte), E_NOT_OK);           /* unknown client */
    UT_CHECK_EQ(Dem_GetNumberOfFilteredDTC(CLIENT, &count), E_NOT_OK);  /* no filter set */
    Dem_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 9);

    /* Not initialised. */
    Dem_Shutdown();
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(Dem_GetEventUdsStatus(EV_A, &status), E_NOT_OK);
    UT_CHECK_EQ(Dem_RestartOperationCycle(0u), E_NOT_OK);
    UT_CHECK_EQ(Dem_SelectDTC(CLIENT, DTC_A, DEM_DTC_FORMAT_UDS, PRIMARY), E_NOT_OK);
    Dem_Shutdown();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 4);

    /* Invalid configurations are rejected. */
    Det_Init(NULL_PTR);
    Dem_Init(NULL_PTR);
    bad.NumEvents = DEM_MAX_NUMBER_OF_EVENTS + 1u;
    Dem_Init(&bad);
    bad = Dem_Config;
    bad.MaxNumberEventEntryPrimary = DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY + 1u;
    Dem_Init(&bad);
    bad = Dem_Config;
    bad.NumEnableConditions = 1u;               /* event H refers to enable condition 1 */
    Dem_Init(&bad);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 4);
    UT_CHECK_EQ(Dem_GetEventUdsStatus(EV_A, &status), E_NOT_OK);    /* still not initialised */
}

int main(void)
{
    UT_RUN(test_init_defaults);
    UT_RUN(test_counter_debounce);
    UT_RUN(test_monitor_internal_debounce);
    UT_RUN(test_status_bits_confirmation_healing_aging);
    UT_RUN(test_passed_cycle_resets_confirmation);
    UT_RUN(test_aging_with_tfslc_handling);
    UT_RUN(test_event_memory_data);
    UT_RUN(test_record_update_disable);
    UT_RUN(test_displacement);
    UT_RUN(test_displacement_none_and_confirmed_trigger);
    UT_RUN(test_displacement_full_prefers_passive);
    UT_RUN(test_filters);
    UT_RUN(test_selection_errors);
    UT_RUN(test_clear);
    UT_RUN(test_enable_and_storage_conditions);
    UT_RUN(test_dtc_setting);
    UT_RUN(test_combined_dtc);
    UT_RUN(test_operation_cycle_and_reset_event_status);
    UT_RUN(test_user_wir_and_availability);
    UT_RUN(test_nvm_interaction);
    UT_RUN(test_nvm_requests_wait_for_pending_jobs);
    UT_RUN(test_shutdown_during_pending_nvm_job);
    UT_RUN(test_images_restored_independently);
    UT_RUN(test_test_failed_not_stored);
    UT_RUN(test_preinit_queue);
    UT_RUN(test_callbacks);
    UT_RUN(test_availability_mask);
    UT_RUN(test_det_errors);
    return UT_RESULT();
}
