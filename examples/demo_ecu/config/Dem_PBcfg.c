/**
 * @file    Dem_PBcfg.c
 * @brief   Diagnostic events of the demo ECU.
 *
 *   WheelSpeedImplausible  0x500164  counter debounced, freeze frame: vehicle speed
 *   TorqueRequestE2E       0xC10083  counter debounced
 *   TorqueRequestTimeout   0xC10087  reported by the monitor
 *   CanBusOff              0xC07388  reported by the CanSM, counter debounced
 */
#include "Dem_Cfg.h"
#include "NvM_Cfg.h"
#include "Dcm.h"
#include "Rte_SwcDiag.h"

/* Freeze frame: DID 0x0100 (vehicle speed, 2 bytes) taken when the test fails */
static const Dem_DataElementCfgType Dem_Element_VehicleSpeed[] = {
    { DEM_DATA_EXTERNAL, 2u, SwcDiag_DemReadVehicleSpeed }
};
static const Dem_DidCfgType Dem_FreezeFrameDids[] = { { 0x0100u, Dem_Element_VehicleSpeed, 1u } };
static const Dem_FreezeFrameClassCfgType  Dem_FreezeFrameClass = { Dem_FreezeFrameDids, 1u };
static const Dem_FreezeFrameRecordCfgType Dem_FreezeFrameRecords[] = {
    { 0x01u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_NO }
};

/* Extended data record 0x01: occurrence counter */
static const Dem_DataElementCfgType Dem_Element_Occurrence[] = { { DEM_DATA_OCCCTR, 1u, NULL_PTR } };
static const Dem_ExtendedDataRecordCfgType Dem_ExtendedDataRecords[] = {
    { 0x01u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_YES, Dem_Element_Occurrence, 1u }
};

static const Dem_DtcCfgType Dem_Dtcs[] = {
    { DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE, DEM_SEVERITY_CHECK_AT_NEXT_HALT, 0x01u, 2u, TRUE, 0u, 10u, TRUE,
      &Dem_FreezeFrameClass, Dem_FreezeFrameRecords, 1u, Dem_ExtendedDataRecords, 1u },
    { DEM_DTC_TORQUE_REQUEST_E2E, DEM_SEVERITY_CHECK_IMMEDIATELY, 0x02u, 1u, TRUE, 0u, 10u, TRUE,
      &Dem_FreezeFrameClass, Dem_FreezeFrameRecords, 1u, Dem_ExtendedDataRecords, 1u },
    { DEM_DTC_TORQUE_REQUEST_TIMEOUT, DEM_SEVERITY_CHECK_IMMEDIATELY, 0x02u, 1u, TRUE, 0u, 10u, FALSE,
      NULL_PTR, NULL_PTR, 0u, Dem_ExtendedDataRecords, 1u },
    { DEM_DTC_CAN_BUS_OFF, DEM_SEVERITY_MAINTENANCE_ONLY, 0x03u, 3u, TRUE, 0u, 10u, FALSE,
      NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u }
};

/* +1 per PREFAILED, -1 per PREPASSED, failed at +3, passed at -3 */
static const Dem_DebounceCounterCfgType Dem_Debounce3 = { 1, 1, 3, -3, FALSE, 0, FALSE, 0, DEM_DEBOUNCE_FREEZE };

/* The CanSM reports PREFAILED with every bus-off and PASSED after the recovery.
 * Jump-up to 0 plus one step reaches the failed threshold, so the first
 * bus-off already qualifies the event; raise FailedThreshold to tolerate n.  */
static const Dem_DebounceCounterCfgType Dem_DebounceBusOff = { 1, 1, 1, -1, TRUE, 0, FALSE, 0, DEM_DEBOUNCE_FREEZE };

static const Dem_EventCfgType Dem_Events[] = {
    /* WheelSpeedImplausible */
    { 0u, DemConf_DemOperationCycle_Power, 1u, DEM_DEBOUNCE_COUNTER_BASED, &Dem_Debounce3, NULL_PTR, 0u, 0u,
      DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 1u, 0u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* TorqueRequestE2E */
    { 1u, DemConf_DemOperationCycle_Power, 1u, DEM_DEBOUNCE_COUNTER_BASED, &Dem_Debounce3, NULL_PTR, 0u, 0u,
      DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 1u, 0u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* TorqueRequestTimeout */
    { 2u, DemConf_DemOperationCycle_Power, 1u, DEM_DEBOUNCE_MONITOR_INTERNAL, NULL_PTR, NULL_PTR, 0u, 0u,
      DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 1u, 0u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    /* CanBusOff */
    { 3u, DemConf_DemOperationCycle_Power, 1u, DEM_DEBOUNCE_COUNTER_BASED, &Dem_DebounceBusOff, NULL_PTR, 0u, 0u,
      DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 1u, 0u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR }
};

/* The Dcm is told about status changes (it is the only client of the event memory). */
static const Dem_DtcStatusChangedFncType Dem_DtcStatusChanged[] = { Dcm_DemTriggerOnDTCStatus };

const Dem_ConfigType Dem_Config = {
    Dem_Events, 4u,
    Dem_Dtcs, 4u,
    1u, 0x01u,                              /* one operation cycle, started in Dem_Init */
    0u, 0u,
    0u, 0u,
    0u,
    1u,
    DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY,
    DEM_TRIGGER_ON_TEST_FAILED,
    DEM_DISPLACEMENT_PRIO_OCC,
    DEM_PROCESS_OCCCTR_TF,
    TRUE,
    DEM_STATUS_BIT_NORMAL,
    TRUE,
    TRUE,
    0xFFu,
    DEM_DTC_TRANSLATION_ISO14229_1,
    NvMConf_NvMBlockDescriptor_DemStatus, NvMConf_NvMBlockDescriptor_DemPrimaryMemory,
    NULL_PTR, 0u,
    Dem_DtcStatusChanged, 1u,
    NULL_PTR, NULL_PTR
};
