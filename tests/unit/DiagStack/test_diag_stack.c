/* Dcm, Dem and FiM working together: a monitor fails, the DTC is stored and
 * read through UDS, DTC setting is switched off and on, the DTC is cleared. */
#include <string.h>

#include "Dcm.h"
#include "Dcm_Cfg.h"
#include "Dem.h"
#include "Dem_Cfg.h"
#include "Dem_NvData.h"
#include "FiM.h"
#include "FiM_Cfg.h"
#include "NvM.h"
#include "PduR_Dcm.h"
#include "ComM_Dcm.h"
#include "BswM_Dcm.h"
#include "Det.h"
#include "utest.h"

#define EV_OVERVOLTAGE  DemConf_DemEventParameter_Overvoltage
#define EV_SENSOR       DemConf_DemEventParameter_SensorOpen
#define RX_PHYS         DcmConf_DcmDslProtocolRx_Phys
#define RX_FUNC         DcmConf_DcmDslProtocolRx_Func
#define TX_CONF         DcmConf_DcmDslProtocolTx
#define SES_EXT         DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Extended)

/* ------------------------------------------------------------------------- */
/* Stubs                                                                      */
/* ------------------------------------------------------------------------- */
static boolean       tx_pending;
static PduLengthType tx_len;
static uint8         tx_data[64];
static int           nvm_write_calls;
static int           nvm_changed_calls;
static int           dtc_status_notifications;

Std_ReturnType PduR_DcmTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    (void)TxPduId;
    tx_pending = TRUE;
    tx_len     = PduInfoPtr->SduLength;
    return E_OK;
}

void ComM_DCM_ActiveDiagnostic(NetworkHandleType Channel)   { (void)Channel; }
void ComM_DCM_InactiveDiagnostic(NetworkHandleType Channel) { (void)Channel; }

void BswM_Dcm_CommunicationMode_CurrentState(NetworkHandleType Network, Dcm_CommunicationModeType RequestedMode)
{
    (void)Network;
    (void)RequestedMode;
}

Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType* RequestResultPtr)
{
    (void)BlockId;
    *RequestResultPtr = NVM_REQ_OK;
    return E_OK;
}

Std_ReturnType NvM_SetRamBlockStatus(NvM_BlockIdType BlockId, boolean BlockChanged)
{
    (void)BlockId;
    (void)BlockChanged;
    nvm_changed_calls++;
    return E_OK;
}

Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void* NvM_SrcPtr)
{
    (void)BlockId;
    (void)NvM_SrcPtr;
    nvm_write_calls++;
    return E_OK;
}

/* ------------------------------------------------------------------------- */
/* Application                                                                */
/* ------------------------------------------------------------------------- */
static uint16 supply_voltage_mv;

static Std_ReturnType app_read_voltage(uint8* Buffer)
{
    Buffer[0] = (uint8)(supply_voltage_mv >> 8);
    Buffer[1] = (uint8)(supply_voltage_mv & 0xFFu);
    return E_OK;
}

static Std_ReturnType app_did_voltage(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    (void)op;
    (void)nrc;
    return app_read_voltage(data);
}

static Std_ReturnType app_dtc_status_changed(uint32 dtc, Dem_UdsStatusByteType oldStatus,
                                             Dem_UdsStatusByteType newStatus)
{
    dtc_status_notifications++;
    return Dcm_DemTriggerOnDTCStatus(dtc, oldStatus, newStatus);
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
static const Dem_DataElementCfgType dem_el_voltage[] = { { DEM_DATA_EXTERNAL, 2u, app_read_voltage } };
static const Dem_DidCfgType         dem_dids[]       = { { 0xF100u, dem_el_voltage, 1u } };
static const Dem_FreezeFrameClassCfgType  dem_ff_class     = { dem_dids, 1u };
static const Dem_FreezeFrameRecordCfgType dem_ff_records[] = {
    { 0x01u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_NO }
};
static const Dem_DataElementCfgType dem_el_occurrence[] = { { DEM_DATA_OCCCTR, 1u, NULL_PTR } };
static const Dem_ExtendedDataRecordCfgType dem_ed_records[] = {
    { 0x01u, DEM_TRIGGER_ON_TEST_FAILED, DEM_UPDATE_RECORD_NO, dem_el_occurrence, 1u }
};

static const Dem_DtcCfgType dem_dtcs[] = {
    { 0x112233u, DEM_SEVERITY_CHECK_IMMEDIATELY, 0x01u, 1u, TRUE, 0u, 3u, TRUE,
      &dem_ff_class, dem_ff_records, 1u, dem_ed_records, 1u },
    { 0x445566u, DEM_SEVERITY_MAINTENANCE_ONLY, 0x02u, 2u, TRUE, 0u, 3u, FALSE,
      NULL_PTR, NULL_PTR, 0u, NULL_PTR, 0u }
};

static const Dem_DebounceCounterCfgType dem_debounce = { 1, 1, 2, -2, FALSE, 0, FALSE, 0, DEM_DEBOUNCE_FREEZE };

static const Dem_EventCfgType dem_events[] = {
    { 0u, 0u, 1u, DEM_DEBOUNCE_COUNTER_BASED, &dem_debounce, NULL_PTR, 0u, 0u,
      DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 0u, 0u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    { 1u, 0u, 1u, DEM_DEBOUNCE_MONITOR_INTERNAL, NULL_PTR, NULL_PTR, 0u, 0u,
      DEM_INDICATOR_NONE, DEM_INDICATOR_OFF, 0u, 0u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR }
};

static const Dem_DtcStatusChangedFncType dem_dtc_callbacks[] = { app_dtc_status_changed };

const Dem_ConfigType Dem_Config = {
    dem_events, 2u,
    dem_dtcs, 2u,
    1u, 0x01u,
    0u, 0u,
    0u, 0u,
    0u,
    1u,
    2u,
    DEM_TRIGGER_ON_TEST_FAILED,
    DEM_DISPLACEMENT_PRIO_OCC,
    DEM_PROCESS_OCCCTR_TF,
    TRUE,
    DEM_STATUS_BIT_NORMAL,
    TRUE,
    TRUE,
    0xFFu,
    DEM_DTC_TRANSLATION_ISO14229_1,
    DemConf_NvStatusBlock, DemConf_NvPrimaryBlock,
    NULL_PTR, 0u,
    dem_dtc_callbacks, 1u,
    NULL_PTR, NULL_PTR
};

static const FiM_InhibitionCfgType fim_charging[] = { { EV_OVERVOLTAGE, FIM_LAST_FAILED } };
static const FiM_FidCfgType        fim_fids[]     = { { fim_charging, 1u } };
const FiM_ConfigType FiM_Config = { fim_fids, 1u, TRUE };

static const Dcm_ConnectionCfgType dcm_connections[] = { { RX_PHYS, RX_FUNC, 5u, TX_CONF, 0u, 0x0F1u } };
static const Dcm_SessionCfgType dcm_sessions[] = {
    { DCM_DEFAULT_SESSION,             5u, 50u, 50u, 500u },
    { DCM_EXTENDED_DIAGNOSTIC_SESSION, 5u, 50u, 50u, 500u }
};
static const Dcm_ServiceCfgType dcm_services[] = {
    { 0x10u, TRUE,  DCM_ADDR_BOTH, DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_DiagnosticSessionControl,   NULL_PTR, 0u },
    { 0x14u, FALSE, DCM_ADDR_BOTH, DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_ClearDiagnosticInformation, NULL_PTR, 0u },
    { 0x19u, TRUE,  DCM_ADDR_BOTH, DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_ReadDTCInformation,         NULL_PTR, 0u },
    { 0x22u, FALSE, DCM_ADDR_BOTH, DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_ReadDataByIdentifier,       NULL_PTR, 0u },
    { 0x3Eu, TRUE,  DCM_ADDR_BOTH, DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_TesterPresent,              NULL_PTR, 0u },
    { 0x85u, TRUE,  DCM_ADDR_BOTH, SES_EXT,              DCM_SECURITY_MASK_ALL, Dcm_Dsp_ControlDTCSetting,          NULL_PTR, 0u }
};
static const Dcm_DidCfgType dcm_dids[] = {
    { 0xF100u, 2u, NULL_PTR, NULL_PTR, app_did_voltage, NULL_PTR,
      DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, 0u, 0u }
};

const Dcm_ConfigType Dcm_Config = {
    dcm_connections, 1u,
    dcm_sessions, 2u,
    NULL_PTR, 0u,
    dcm_services, 6u,
    dcm_dids, 1u,
    NULL_PTR, 0u,
    NULL_PTR, 0u,
    NULL_PTR, 0u,
    20u,
    DCM_MAX_RESP_PEND_UNLIMITED,
    4u,
    FALSE,
    DemConf_DemClient_Dcm,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
};

/* ------------------------------------------------------------------------- */
/* Tester                                                                     */
/* ------------------------------------------------------------------------- */
static void tester_send(const uint8* data, PduLengthType length)
{
    PduLengthType available = 0u;
    PduInfoType   info;
    uint8         copy[32];

    memcpy(copy, data, length);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, length, &available), BUFREQ_OK);
    info.SduDataPtr  = copy;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = length;
    UT_CHECK_EQ(Dcm_CopyRxData(RX_PHYS, &info, &available), BUFREQ_OK);
    Dcm_TpRxIndication(RX_PHYS, E_OK);
    Dcm_MainFunction();
}

static PduLengthType tester_receive(void)
{
    PduLengthType retVal;
    PduLengthType available = 0u;
    PduInfoType   info;

    if (!tx_pending) {
        retVal = 0u;
    } else {
        memset(tx_data, 0, sizeof(tx_data));
        info.SduDataPtr  = tx_data;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = tx_len;
        UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF, &info, NULL_PTR, &available), BUFREQ_OK);
        tx_pending = FALSE;
        Dcm_TpTxConfirmation(TX_CONF, E_OK);
        Dcm_MainFunction();
        retVal = tx_len;
    }

    return retVal;
}

#define REQ(...) \
    do { const uint8 req_[] = { __VA_ARGS__ }; tester_send(req_, (PduLengthType)sizeof(req_)); } while (0)
#define EXPECT_RSP(...) \
    do { const uint8 exp_[] = { __VA_ARGS__ }; PduLengthType got_ = tester_receive(); \
         UT_CHECK_EQ(got_, sizeof(exp_)); UT_CHECK_MEM(tx_data, exp_, sizeof(exp_)); } while (0)

static void power_up(boolean coldStart)
{
    if (coldStart) {
        memset(&Dem_NvStatusData, 0, sizeof(Dem_NvStatusData));
        memset(&Dem_NvPrimaryMemory, 0, sizeof(Dem_NvPrimaryMemory));
    }
    tx_pending = FALSE;
    nvm_write_calls = 0;
    nvm_changed_calls = 0;
    dtc_status_notifications = 0;
    supply_voltage_mv = 12000u;

    /* Start-up order: Dem_PreInit, (NvM_ReadAll), FiM_Init, Dem_Init, Dcm_Init. */
    Det_Init(NULL_PTR);
    Dem_PreInit();
    FiM_Init(&FiM_Config);
    Dem_Init(&Dem_Config);
    Dcm_Init(&Dcm_Config);
    Dcm_ComM_FullComModeEntered(0u);
}

static boolean charging_permitted(void)
{
    boolean permission = FALSE;

    UT_CHECK_EQ(FiM_GetFunctionPermission(FiMConf_FiMFID_Charging, &permission), E_OK);
    return permission;
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_fault_lifecycle(void)
{
    power_up(TRUE);

    /* Healthy ECU: no DTC, function permitted. */
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF);
    REQ(0x19, 0x0A);
    EXPECT_RSP(0x59, 0x0A, 0xFF, 0x11, 0x22, 0x33, 0x50, 0x44, 0x55, 0x66, 0x50);
    UT_CHECK_EQ(charging_permitted(), TRUE);
    REQ(0x22, 0xF1, 0x00);
    EXPECT_RSP(0x62, 0xF1, 0x00, 0x2E, 0xE0);

    /* The overvoltage monitor debounces and fails. */
    supply_voltage_mv = 15000u;
    UT_CHECK_EQ(Dem_SetEventStatus(EV_OVERVOLTAGE, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(charging_permitted(), TRUE);
    REQ(0x19, 0x01, 0x09);
    EXPECT_RSP(0x59, 0x01, 0xFF, 0x01, 0x00, 0x00);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_OVERVOLTAGE, DEM_EVENT_STATUS_PREFAILED), E_OK);
    UT_CHECK_EQ(charging_permitted(), FALSE);       /* FiM inhibits the function immediately */
    UT_CHECK_EQ(dtc_status_notifications, 1);
    Dem_MainFunction();
    UT_CHECK_EQ(nvm_write_calls, 2);                /* immediate storage of status and event memory */

    /* The tester reads the DTC, its freeze frame and its extended data. */
    supply_voltage_mv = 12500u;                     /* the freeze frame keeps the value of the failure */
    REQ(0x19, 0x01, 0x09);
    EXPECT_RSP(0x59, 0x01, 0xFF, 0x01, 0x00, 0x01);
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x11, 0x22, 0x33, 0x2F);
    REQ(0x19, 0x04, 0x11, 0x22, 0x33, 0x01);
    EXPECT_RSP(0x59, 0x04, 0x11, 0x22, 0x33, 0x2F, 0x01, 0x01, 0xF1, 0x00, 0x3A, 0x98);
    REQ(0x19, 0x04, 0x11, 0x22, 0x33, 0xFF);
    EXPECT_RSP(0x59, 0x04, 0x11, 0x22, 0x33, 0x2F, 0x01, 0x01, 0xF1, 0x00, 0x3A, 0x98);
    REQ(0x19, 0x06, 0x11, 0x22, 0x33, 0x01);
    EXPECT_RSP(0x59, 0x06, 0x11, 0x22, 0x33, 0x2F, 0x01, 0x01);
    REQ(0x19, 0x06, 0x11, 0x22, 0x33, 0xFF);
    EXPECT_RSP(0x59, 0x06, 0x11, 0x22, 0x33, 0x2F, 0x01, 0x01);
    /* DTC without stored data, unknown record, unknown DTC. */
    REQ(0x19, 0x04, 0x44, 0x55, 0x66, 0xFF);
    EXPECT_RSP(0x59, 0x04, 0x44, 0x55, 0x66, 0x50);
    REQ(0x19, 0x04, 0x11, 0x22, 0x33, 0x02);
    EXPECT_RSP(0x7F, 0x19, 0x31);
    REQ(0x19, 0x04, 0x99, 0x99, 0x99, 0x01);
    EXPECT_RSP(0x7F, 0x19, 0x31);

    /* ControlDTCSetting off: new faults are not recorded. */
    REQ(0x85, 0x02);
    EXPECT_RSP(0x7F, 0x85, 0x7F);                   /* only in the extended session */
    REQ(0x10, 0x03);
    EXPECT_RSP(0x50, 0x03, 0x00, 0x32, 0x01, 0xF4);
    REQ(0x85, 0x02);
    EXPECT_RSP(0xC5, 0x02);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_SENSOR, DEM_EVENT_STATUS_FAILED), E_NOT_OK);
    REQ(0x19, 0x01, 0x09);
    EXPECT_RSP(0x59, 0x01, 0xFF, 0x01, 0x00, 0x01);
    /* ... on again: the second DTC appears, newest first for a confirmed-only mask. */
    REQ(0x85, 0x01);
    EXPECT_RSP(0xC5, 0x01);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_SENSOR, DEM_EVENT_STATUS_FAILED), E_OK);
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x44, 0x55, 0x66, 0x2F, 0x11, 0x22, 0x33, 0x2F);

    /* The overvoltage disappears: the function is permitted again, the DTC stays stored. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_OVERVOLTAGE, DEM_EVENT_STATUS_PASSED), E_OK);
    UT_CHECK_EQ(charging_permitted(), TRUE);
    REQ(0x19, 0x02, 0x01);                          /* testFailed only */
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x44, 0x55, 0x66, 0x2F);
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x44, 0x55, 0x66, 0x2F, 0x11, 0x22, 0x33, 0x2E);

    /* Clear one DTC, then all. */
    REQ(0x14, 0x11, 0x22, 0x33);
    EXPECT_RSP(0x54);
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x44, 0x55, 0x66, 0x2F);
    REQ(0x19, 0x04, 0x11, 0x22, 0x33, 0x01);
    EXPECT_RSP(0x59, 0x04, 0x11, 0x22, 0x33, 0x50);
    REQ(0x14, 0x12, 0x34, 0x56);
    EXPECT_RSP(0x7F, 0x14, 0x31);
    REQ(0x14, 0xFF, 0xFF, 0xFF);
    EXPECT_RSP(0x54);
    REQ(0x19, 0x02, 0xFF);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x11, 0x22, 0x33, 0x50, 0x44, 0x55, 0x66, 0x50);
    REQ(0x19, 0x01, 0x08);
    EXPECT_RSP(0x59, 0x01, 0xFF, 0x01, 0x00, 0x00);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_session_timeout_restores_dtc_setting(void)
{
    int tick;

    power_up(TRUE);
    REQ(0x10, 0x03);
    EXPECT_RSP(0x50, 0x03, 0x00, 0x32, 0x01, 0xF4);
    REQ(0x85, 0x02);
    EXPECT_RSP(0xC5, 0x02);
    UT_CHECK_EQ(Dem_SetEventStatus(EV_SENSOR, DEM_EVENT_STATUS_FAILED), E_NOT_OK);
    /* The tester disappears: S3 expires and the Dcm re-enables DTC setting. */
    for (tick = 0; tick < 21; tick++) {
        Dcm_MainFunction();
    }
    UT_CHECK_EQ(Dem_SetEventStatus(EV_SENSOR, DEM_EVENT_STATUS_FAILED), E_OK);
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x44, 0x55, 0x66, 0x2F);
}

static void test_stored_fault_survives_power_cycle(void)
{
    power_up(TRUE);
    supply_voltage_mv = 16000u;
    UT_CHECK_EQ(Dem_SetEventStatus(EV_OVERVOLTAGE, DEM_EVENT_STATUS_FAILED), E_OK);
    Dem_Shutdown();
    UT_CHECK(nvm_changed_calls > 0);

    /* The NvM keeps the RAM images; the next power cycle starts with the fault still present. */
    power_up(FALSE);
    UT_CHECK_EQ(charging_permitted(), FALSE);       /* testFailed is restored and inhibits at once */
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x11, 0x22, 0x33, 0x6D);
    REQ(0x19, 0x04, 0x11, 0x22, 0x33, 0x01);
    EXPECT_RSP(0x59, 0x04, 0x11, 0x22, 0x33, 0x6D, 0x01, 0x01, 0xF1, 0x00, 0x3E, 0x80);

    /* Healed in the new cycle. */
    UT_CHECK_EQ(Dem_SetEventStatus(EV_OVERVOLTAGE, DEM_EVENT_STATUS_PASSED), E_OK);
    UT_CHECK_EQ(charging_permitted(), TRUE);
    REQ(0x19, 0x02, 0x08);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x11, 0x22, 0x33, 0x2C);
}

int main(void)
{
    UT_RUN(test_fault_lifecycle);
    UT_RUN(test_session_timeout_restores_dtc_setting);
    UT_RUN(test_stored_fault_survives_power_cycle);
    return UT_RESULT();
}
