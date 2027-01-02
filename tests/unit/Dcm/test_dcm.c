/* Unit test of the Dcm with stubbed PduR, ComM, BswM and Dem. */
#include <string.h>

#include "Dcm.h"
#include "Dcm_Cfg.h"
#include "Dem.h"
#include "PduR_Dcm.h"
#include "ComM_Dcm.h"
#include "BswM_Dcm.h"
#include "Det.h"
#include "utest.h"

#define RX_PHYS     DcmConf_DcmDslProtocolRx_Tester0_Phys
#define RX_FUNC     DcmConf_DcmDslProtocolRx_Tester0_Func
#define RX_PHYS_1   DcmConf_DcmDslProtocolRx_Tester1_Phys
#define TX_CONF     DcmConf_DcmDslProtocolTx_Tester0
#define TX_CONF_1   DcmConf_DcmDslProtocolTx_Tester1
#define PDUR_TX_0   10u
#define PDUR_TX_1   11u

#define SES_DEFAULT DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Default)
#define SES_PROG    DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Programming)
#define SES_EXT     DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Extended)
#define SEC_L1      DCM_SECURITY_BIT(DcmConf_DcmDspSecurityRow_Level1)

/* ------------------------------------------------------------------------- */
/* PduR / ComM / BswM stubs                                                   */
/* ------------------------------------------------------------------------- */
static boolean        tx_pending;
static PduIdType      tx_pdu;
static PduLengthType  tx_len;
static int            tx_calls;
static Std_ReturnType tx_return;
static uint8          tx_data[256];

Std_ReturnType PduR_DcmTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    tx_calls++;
    if (tx_return != E_OK) {
        retVal = tx_return;
    } else {
        tx_pending = TRUE;
        tx_pdu     = TxPduId;
        tx_len     = PduInfoPtr->SduLength;
        retVal = E_OK;
    }

    return retVal;
}

static int   comm_active_calls;
static int   comm_inactive_calls;
static uint8 comm_last_channel;

void ComM_DCM_ActiveDiagnostic(NetworkHandleType Channel)
{
    comm_active_calls++;
    comm_last_channel = Channel;
}

void ComM_DCM_InactiveDiagnostic(NetworkHandleType Channel)
{
    comm_inactive_calls++;
    comm_last_channel = Channel;
}

static int   bswm_calls;
static uint8 bswm_channels[8];
static uint8 bswm_modes[8];

void BswM_Dcm_CommunicationMode_CurrentState(NetworkHandleType Network, Dcm_CommunicationModeType RequestedMode)
{
    if (bswm_calls < 8) {
        bswm_channels[bswm_calls] = Network;
        bswm_modes[bswm_calls]    = RequestedMode;
    }
    bswm_calls++;
}

/* ------------------------------------------------------------------------- */
/* Dem stub                                                                   */
/* ------------------------------------------------------------------------- */
static uint32         dem_selected_dtc;
static Std_ReturnType dem_selection_result;
static Std_ReturnType dem_clear_results[4];
static int            dem_clear_calls;
static uint8          dem_availability_mask;
static int            dem_filter_calls;
static uint8          dem_filter_mask;
static uint16         dem_filter_count;
static uint16         dem_filter_pos;
static int            dem_filter_pending_at;    /* GetNextFilteredDTC returns DEM_PENDING once at this index */
static uint8          dem_dtc_status;
static Std_ReturnType dem_status_result;
static int            dem_record_lock;          /* disable minus enable calls */
static int            dem_record_enable_calls;
static uint8          dem_record_selected;
static Std_ReturnType dem_size_result;
static uint8          dem_records_available;
static uint8          dem_records_pos;
static int            dem_dtc_setting_enable_calls;
static int            dem_dtc_setting_disable_calls;
static Std_ReturnType dem_dtc_setting_result;

Std_ReturnType Dem_SelectDTC(uint8 ClientId, uint32 DTC, Dem_DTCFormatType DTCFormat, Dem_DTCOriginType DTCOrigin)
{
    UT_CHECK_EQ(ClientId, 0);
    UT_CHECK_EQ(DTCFormat, DEM_DTC_FORMAT_UDS);
    UT_CHECK_EQ(DTCOrigin, DEM_DTC_ORIGIN_PRIMARY_MEMORY);
    dem_selected_dtc = DTC;
    return E_OK;
}

Std_ReturnType Dem_GetDTCSelectionResultForClearDTC(uint8 ClientId)
{
    (void)ClientId;
    return dem_selection_result;
}

Std_ReturnType Dem_ClearDTC(uint8 ClientId)
{
    Std_ReturnType result = dem_clear_results[(dem_clear_calls < 4) ? dem_clear_calls : 3];

    (void)ClientId;
    dem_clear_calls++;
    return result;
}

Std_ReturnType Dem_GetDTCStatusAvailabilityMask(uint8 ClientId, Dem_UdsStatusByteType* DTCStatusMask,
                                                Dem_DTCOriginType DTCOrigin)
{
    (void)ClientId;
    (void)DTCOrigin;
    *DTCStatusMask = dem_availability_mask;
    return E_OK;
}

Dem_DTCTranslationFormatType Dem_GetTranslationType(uint8 ClientId)
{
    (void)ClientId;
    return DEM_DTC_TRANSLATION_ISO14229_1;
}

Std_ReturnType Dem_SetDTCFilter(uint8 ClientId, uint8 DTCStatusMask, Dem_DTCFormatType DTCFormat,
                                Dem_DTCOriginType DTCOrigin, boolean FilterWithSeverity,
                                Dem_DTCSeverityType DTCSeverityMask, boolean FilterForFaultDetectionCounter)
{
    (void)ClientId; (void)DTCFormat; (void)DTCOrigin; (void)FilterWithSeverity; (void)DTCSeverityMask;
    (void)FilterForFaultDetectionCounter;
    dem_filter_calls++;
    dem_filter_mask = DTCStatusMask;
    dem_filter_pos  = 0u;
    return E_OK;
}

Std_ReturnType Dem_GetNumberOfFilteredDTC(uint8 ClientId, uint16* NumberOfFilteredDTC)
{
    (void)ClientId;
    *NumberOfFilteredDTC = dem_filter_count;
    return E_OK;
}

Std_ReturnType Dem_GetNextFilteredDTC(uint8 ClientId, uint32* DTC, uint8* DTCStatus)
{
    Std_ReturnType retVal;
    (void)ClientId;
    if ((int)dem_filter_pos == dem_filter_pending_at) {
        dem_filter_pending_at = -1;
        retVal = DEM_PENDING;
    } else if (dem_filter_pos >= dem_filter_count) {
        retVal = DEM_NO_SUCH_ELEMENT;
    } else {
        *DTC       = 0x100000u + dem_filter_pos;
        *DTCStatus = (uint8)(0x08u + dem_filter_pos);
        dem_filter_pos++;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_DisableDTCRecordUpdate(uint8 ClientId)
{
    Std_ReturnType retVal;
    (void)ClientId;
    if (dem_selected_dtc == 0xBAD000u) {
        retVal = DEM_WRONG_DTC;
    } else {
        dem_record_lock++;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_EnableDTCRecordUpdate(uint8 ClientId)
{
    (void)ClientId;
    dem_record_lock--;
    dem_record_enable_calls++;
    return E_OK;
}

Std_ReturnType Dem_GetStatusOfDTC(uint8 ClientId, uint8* DTCStatus)
{
    (void)ClientId;
    *DTCStatus = dem_dtc_status;
    return dem_status_result;
}

Std_ReturnType Dem_SelectFreezeFrameData(uint8 ClientId, uint8 RecordNumber)
{
    (void)ClientId;
    dem_record_selected = RecordNumber;
    dem_records_pos     = 0u;
    return E_OK;
}

Std_ReturnType Dem_SelectExtendedDataRecord(uint8 ClientId, uint8 ExtendedDataNumber)
{
    (void)ClientId;
    dem_record_selected = ExtendedDataNumber;
    dem_records_pos     = 0u;
    return E_OK;
}

Std_ReturnType Dem_GetSizeOfFreezeFrameSelection(uint8 ClientId, uint32* SizeOfFreezeFrame)
{
    (void)ClientId;
    *SizeOfFreezeFrame = (uint32)dem_records_available * 4u;
    return dem_size_result;
}

Std_ReturnType Dem_GetSizeOfExtendedDataRecordSelection(uint8 ClientId, uint32* SizeOfExtendedDataRecord)
{
    (void)ClientId;
    *SizeOfExtendedDataRecord = (uint32)dem_records_available * 3u;
    return dem_size_result;
}

Std_ReturnType Dem_GetNextFreezeFrameData(uint8 ClientId, uint8* DestBuffer, uint16* BufSize)
{
    Std_ReturnType retVal;
    (void)ClientId;
    if (dem_records_pos >= dem_records_available) {
        retVal = DEM_NO_SUCH_ELEMENT;
    } else if (*BufSize < 4u) {
        retVal = DEM_BUFFER_TOO_SMALL;
    } else {
        DestBuffer[0] = (uint8)(dem_records_pos + 1u);  /* record number */
        DestBuffer[1] = 0x01u;                          /* one DID */
        DestBuffer[2] = 0xF1u;
        DestBuffer[3] = 0x90u;
        *BufSize      = 4u;
        dem_records_pos++;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetNextExtendedDataRecord(uint8 ClientId, uint8* DestBuffer, uint16* BufSize)
{
    Std_ReturnType retVal;
    (void)ClientId;
    if (dem_records_pos >= dem_records_available) {
        retVal = DEM_NO_SUCH_ELEMENT;
    } else if (*BufSize < 3u) {
        retVal = DEM_BUFFER_TOO_SMALL;
    } else {
        DestBuffer[0] = (uint8)(dem_records_pos + 1u);
        DestBuffer[1] = 0xEEu;
        DestBuffer[2] = 0xDDu;
        *BufSize      = 3u;
        dem_records_pos++;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_EnableDTCSetting(uint8 ClientId)
{
    (void)ClientId;
    dem_dtc_setting_enable_calls++;
    return dem_dtc_setting_result;
}

Std_ReturnType Dem_DisableDTCSetting(uint8 ClientId)
{
    (void)ClientId;
    dem_dtc_setting_disable_calls++;
    return dem_dtc_setting_result;
}

/* ------------------------------------------------------------------------- */
/* Application callouts                                                       */
/* ------------------------------------------------------------------------- */
static uint8          f190_value[4];
static Std_ReturnType f190_write_return;
static uint8          f190_write_nrc;
static int            f190_write_pending;
static Std_ReturnType f191_condition_return;
static uint8          f191_condition_nrc;
static uint16         f192_length;
static int            f195_pending;
static int            f195_calls;
static int            f195_cancelled;
static Dcm_OpStatusType f195_last_op;

static Std_ReturnType f190_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)nrc;
    memcpy(data, f190_value, 4u);
    return E_OK;
}

static Std_ReturnType f190_write(const uint8* data, uint16 length, Dcm_OpStatusType op,
                                 Dcm_NegativeResponseCodeType* nrc)
{
    Std_ReturnType retVal;
    (void)op;
    if (f190_write_pending > 0) {
        f190_write_pending--;
        retVal = DCM_E_PENDING;
    } else if (f190_write_return != E_OK) {
        *nrc = f190_write_nrc;
        retVal = f190_write_return;
    } else {
        memcpy(f190_value, data, (length <= 4u) ? length : 4u);
        retVal = E_OK;
    }

    return retVal;
}

static Std_ReturnType f191_condition(Dcm_OpStatusType op, Dcm_NegativeResponseCodeType* nrc)
{
    (void)op;
    *nrc = f191_condition_nrc;
    return f191_condition_return;
}

static Std_ReturnType f191_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)nrc;
    data[0] = 0xABu;
    data[1] = 0xCDu;
    return E_OK;
}

static Std_ReturnType f192_read_length(Dcm_OpStatusType op, uint16* length)
{
    (void)op;
    *length = f192_length;
    return E_OK;
}

static Std_ReturnType f192_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    uint16 i;

    (void)op; (void)nrc;
    for (i = 0u; i < f192_length; i++) {
        data[i] = (uint8)(0x20u + i);
    }
    return E_OK;
}

static Std_ReturnType f193_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)nrc;
    data[0] = 0x93u;
    return E_OK;
}

static Std_ReturnType f194_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)nrc;
    data[0] = 0x94u;
    return E_OK;
}

static Std_ReturnType f195_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    Std_ReturnType retVal;
    (void)nrc;
    f195_calls++;
    f195_last_op = op;
    if (op == DCM_CANCEL) {
        f195_cancelled++;
        retVal = E_OK;
    } else if (f195_pending != 0) {
        if (f195_pending > 0) {
            f195_pending--;
        }
        retVal = DCM_E_PENDING;
    } else {
        data[0] = 0x95u;
        retVal = E_OK;
    }

    return retVal;
}

static Std_ReturnType big_read(Dcm_OpStatusType op, uint8* data, Dcm_NegativeResponseCodeType* nrc)
{
    uint8 i;

    (void)op; (void)nrc;
    for (i = 0u; i < 100u; i++) {
        data[i] = i;
    }
    return E_OK;
}

/* Security */
static uint8          seed_adr;
static Std_ReturnType key_result;
static int            seed_calls;

static Std_ReturnType get_seed_l1(const uint8* adr, Dcm_OpStatusType op, uint8* seed,
                                  Dcm_NegativeResponseCodeType* nrc)
{
    (void)adr; (void)op; (void)nrc;
    seed_calls++;
    seed[0] = 0x11u;
    seed[1] = 0x22u;
    return E_OK;
}

static Std_ReturnType compare_key(const uint8* key, Dcm_OpStatusType op, Dcm_NegativeResponseCodeType* nrc)
{
    Std_ReturnType retVal;
    (void)op;
    (void)nrc;
    if (key_result != E_OK) {
        retVal = key_result;
    } else {
        retVal = ((key[0] == 0xEEu) && (key[1] == 0xDDu)) ? E_OK : DCM_E_COMPARE_KEY_FAILED;
    }

    return retVal;
}

static Std_ReturnType get_seed_l2(const uint8* adr, Dcm_OpStatusType op, uint8* seed,
                                  Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)nrc;
    seed_adr = adr[0];
    seed[0] = 1u; seed[1] = 2u; seed[2] = 3u; seed[3] = 4u;
    return E_OK;
}

/* Routines */
static int              routine_pending;
static Dcm_OpStatusType routine_last_op;

static Std_ReturnType routine_start(Dcm_OpStatusType op, uint8* data, uint16* length,
                                    Dcm_NegativeResponseCodeType* nrc)
{
    Std_ReturnType retVal;
    (void)nrc;
    routine_last_op = op;
    if (op == DCM_CANCEL) {
        retVal = E_OK;
    } else if (routine_pending > 0) {
        routine_pending--;
        retVal = DCM_E_PENDING;
    } else {
        /* Status record: option record incremented, followed by 0x5A. */
        if (*length > 0u) {
            data[0] = (uint8)(data[0] + 1u);
        }
        data[*length] = 0x5Au;
        *length = (uint16)(*length + 1u);
        retVal = E_OK;
    }

    return retVal;
}

static Std_ReturnType routine_stop(Dcm_OpStatusType op, uint8* data, uint16* length,
                                   Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)data; (void)nrc;
    *length = 0u;
    return E_OK;
}

static Std_ReturnType routine_results(Dcm_OpStatusType op, uint8* data, uint16* length,
                                      Dcm_NegativeResponseCodeType* nrc)
{
    (void)op; (void)data;
    *length = 0u;
    *nrc    = DCM_E_REQUESTSEQUENCEERROR;
    return E_NOT_OK;
}

/* Custom services 0xBA / 0xBB */
#define CUSTOM_OK           0
#define CUSTOM_PENDING      1
#define CUSTOM_FORCE_RCRRP  2
#define CUSTOM_FAIL_NO_NRC  3

static int   custom_mode;
static int   custom_pending;
static uint8 custom_final_nrc;      /* != 0: fail with this NRC once the pending phase is over */
static int   custom_calls;
static uint8 custom_ops[16];

static Std_ReturnType custom_handler(Dcm_ExtendedOpStatusType op, Dcm_MsgContextType* ctx,
                                     Dcm_NegativeResponseCodeType* nrc)
{
    Std_ReturnType retVal;

    if (custom_calls < 16) {
        custom_ops[custom_calls] = op;
    }
    custom_calls++;
    if (op >= DCM_POS_RESPONSE_SENT) {
        retVal = E_OK;
    } else if (op == DCM_CANCEL) {
        retVal = E_OK;
    } else if ((custom_mode == CUSTOM_PENDING) && (custom_pending > 0)) {
        custom_pending--;
        retVal = DCM_E_PENDING;
    } else if ((custom_mode == CUSTOM_FORCE_RCRRP) && (op == DCM_INITIAL)) {
        retVal = DCM_E_FORCE_RCRRP;
    } else if (custom_mode == CUSTOM_FAIL_NO_NRC) {
        retVal = E_NOT_OK;
    } else if (custom_final_nrc != 0u) {
        *nrc = custom_final_nrc;
        retVal = E_NOT_OK;
    } else {
        /* Echo: sub-function (if any) and addressing information. */
        ctx->resData[0] = (ctx->reqDataLen > 0u) ? ctx->reqData[0] : 0u;
        ctx->resData[1] = (uint8)ctx->msgAddInfo.reqType;
        ctx->resDataLen = 2u;
        retVal = E_OK;
    }

    return retVal;
}

/* Notifications and mode switches */
static Std_ReturnType indication_return;
static uint8          indication_nrc;
static int            indication_calls;
static int            confirmation_calls;
static uint8          confirmation_status;
static uint8          confirmation_sid;
static int            session_cb_calls;
static uint8          session_cb_old;
static uint8          session_cb_new;
static int            security_cb_calls;
static uint8          security_cb_new;
static Std_ReturnType reset_request_return;
static int            reset_execute_calls;
static uint8          reset_execute_type;
static int            comctrl_cb_calls;
static int            dtc_setting_cb_calls;
static boolean        dtc_setting_cb_state;

static Std_ReturnType cb_indication(uint8 sid, const uint8* data, uint32 size, uint8 reqType, uint16 conn,
                                    Dcm_NegativeResponseCodeType* nrc, Dcm_ProtocolType protocol, uint16 source)
{
    (void)sid; (void)data; (void)size; (void)reqType; (void)conn; (void)protocol; (void)source;
    indication_calls++;
    *nrc = indication_nrc;
    return indication_return;
}

static Std_ReturnType cb_confirmation(uint8 sid, uint8 reqType, uint16 conn, Dcm_ConfirmationStatusType status,
                                      Dcm_ProtocolType protocol, uint16 source)
{
    (void)reqType; (void)conn; (void)protocol; (void)source;
    confirmation_calls++;
    confirmation_sid    = sid;
    confirmation_status = status;
    return E_OK;
}

static void cb_session(Dcm_SesCtrlType oldSession, Dcm_SesCtrlType newSession)
{
    session_cb_calls++;
    session_cb_old = oldSession;
    session_cb_new = newSession;
}

static void cb_security(Dcm_SecLevelType oldLevel, Dcm_SecLevelType newLevel)
{
    (void)oldLevel;
    security_cb_calls++;
    security_cb_new = newLevel;
}

static Std_ReturnType cb_reset_request(uint8 type, Dcm_NegativeResponseCodeType* nrc)
{
    (void)type; (void)nrc;
    return reset_request_return;
}

static void cb_reset_execute(uint8 type)
{
    reset_execute_calls++;
    reset_execute_type = type;
}

static void cb_comctrl(NetworkHandleType network, Dcm_CommunicationModeType mode)
{
    (void)network; (void)mode;
    comctrl_cb_calls++;
}

static void cb_dtc_setting(boolean enabled)
{
    dtc_setting_cb_calls++;
    dtc_setting_cb_state = enabled;
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
static const Dcm_ConnectionCfgType cfg_connections[] = {
    { RX_PHYS, RX_FUNC, PDUR_TX_0, TX_CONF, 0u, 0x0E00u },
    { RX_PHYS_1, PDU_ID_INVALID, PDUR_TX_1, TX_CONF_1, 1u, 0x0E01u }
};

/*                           level                            P2  P2*  ms   10ms */
static const Dcm_SessionCfgType cfg_sessions[] = {
    { DCM_DEFAULT_SESSION,             5u, 10u, 50u, 500u },
    { DCM_PROGRAMMING_SESSION,         5u, 10u, 25u, 500u },
    { DCM_EXTENDED_DIAGNOSTIC_SESSION, 5u, 10u, 50u, 500u }
};

/*   level seed key adr attempts delay boot  sessions            get seed     compare key */
static const Dcm_SecurityCfgType cfg_security[] = {
    { 1u, 2u, 2u, 0u, 2u, 10u, 0u, SES_EXT | SES_PROG, get_seed_l1, compare_key },
    { 2u, 4u, 2u, 1u, 0u, 0u,  4u, SES_EXT,            get_seed_l2, compare_key }
};

static const Dcm_SubServiceCfgType cfg_bb_subservices[] = {
    { 0x01u, DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL },
    { 0x02u, SES_EXT,              DCM_SECURITY_MASK_ALL },
    { 0x03u, DCM_SESSION_MASK_ALL, SEC_L1 }
};

#define ALL_SES DCM_SESSION_MASK_ALL
#define ALL_SEC DCM_SECURITY_MASK_ALL

static const Dcm_ServiceCfgType cfg_services[] = {
    { 0x10u, TRUE,  DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, Dcm_Dsp_DiagnosticSessionControl,   NULL_PTR, 0u },
    { 0x11u, TRUE,  DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, Dcm_Dsp_EcuReset,                   NULL_PTR, 0u },
    { 0x14u, FALSE, DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, Dcm_Dsp_ClearDiagnosticInformation, NULL_PTR, 0u },
    { 0x19u, TRUE,  DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, Dcm_Dsp_ReadDTCInformation,         NULL_PTR, 0u },
    { 0x22u, FALSE, DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, Dcm_Dsp_ReadDataByIdentifier,       NULL_PTR, 0u },
    { 0x27u, TRUE,  DCM_ADDR_PHYSICAL, SES_EXT | SES_PROG, ALL_SEC, Dcm_Dsp_SecurityAccess,             NULL_PTR, 0u },
    { 0x28u, TRUE,  DCM_ADDR_BOTH,     SES_EXT,            ALL_SEC, Dcm_Dsp_CommunicationControl,       NULL_PTR, 0u },
    { 0x2Eu, FALSE, DCM_ADDR_PHYSICAL, ALL_SES,            ALL_SEC, Dcm_Dsp_WriteDataByIdentifier,      NULL_PTR, 0u },
    { 0x31u, TRUE,  DCM_ADDR_PHYSICAL, ALL_SES,            ALL_SEC, Dcm_Dsp_RoutineControl,             NULL_PTR, 0u },
    { 0x3Eu, TRUE,  DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, Dcm_Dsp_TesterPresent,              NULL_PTR, 0u },
    { 0x85u, TRUE,  DCM_ADDR_BOTH,     SES_EXT,            ALL_SEC, Dcm_Dsp_ControlDTCSetting,          NULL_PTR, 0u },
    { 0xBAu, FALSE, DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, custom_handler,                     NULL_PTR, 0u },
    { 0xBBu, TRUE,  DCM_ADDR_BOTH,     ALL_SES,            ALL_SEC, custom_handler,                     cfg_bb_subservices, 3u },
    { 0xBCu, FALSE, DCM_ADDR_BOTH,     ALL_SES,            SEC_L1,  custom_handler,                     NULL_PTR, 0u }
};

/*    DID      len   condition       length            read       write       read ses read sec write ses write sec */
static const Dcm_DidCfgType cfg_dids[] = {
    { 0xF190u, 4u,   NULL_PTR,       NULL_PTR,         f190_read, f190_write, ALL_SES, ALL_SEC, SES_EXT, SEC_L1 },
    { 0xF191u, 2u,   f191_condition, NULL_PTR,         f191_read, NULL_PTR,   ALL_SES, ALL_SEC, 0u,      0u },
    { 0xF192u, 8u,   NULL_PTR,       f192_read_length, f192_read, NULL_PTR,   ALL_SES, ALL_SEC, 0u,      0u },
    { 0xF193u, 1u,   NULL_PTR,       NULL_PTR,         f193_read, NULL_PTR,   SES_EXT, ALL_SEC, 0u,      0u },
    { 0xF194u, 1u,   NULL_PTR,       NULL_PTR,         f194_read, NULL_PTR,   ALL_SES, SEC_L1,  0u,      0u },
    { 0xF195u, 1u,   NULL_PTR,       NULL_PTR,         f195_read, NULL_PTR,   ALL_SES, ALL_SEC, 0u,      0u },
    { 0xF1A0u, 200u, NULL_PTR,       NULL_PTR,         big_read,  NULL_PTR,   ALL_SES, ALL_SEC, 0u,      0u },
    { 0xF1A1u, 100u, NULL_PTR,       NULL_PTR,         big_read,  NULL_PTR,   ALL_SES, ALL_SEC, 0u,      0u }
};

static const Dcm_RoutineCfgType cfg_routines[] = {
    { 0x0203u, routine_start, routine_stop, routine_results, SES_EXT, ALL_SEC },
    { 0x0204u, routine_start, NULL_PTR,     NULL_PTR,        ALL_SES, SEC_L1 }
};

static const uint8             cfg_reset_types[]   = { 0x01u, 0x03u, 0x04u };
static const NetworkHandleType cfg_all_channels[]  = { 0u, 1u };

const Dcm_ConfigType Dcm_Config = {
    cfg_connections, 2u,
    cfg_sessions, 3u,
    cfg_security, 2u,
    cfg_services, 14u,
    cfg_dids, 8u,
    cfg_routines, 2u,
    cfg_reset_types, 3u,
    cfg_all_channels, 2u,
    20u,                    /* S3 */
    3u,                     /* response pending limit */
    4u,                     /* DIDs per request */
    FALSE,
    0u,                     /* Dem client */
    cb_indication, cb_confirmation, cb_session, cb_security,
    cb_reset_request, cb_reset_execute, cb_comctrl, cb_dtc_setting
};

/* ------------------------------------------------------------------------- */
/* Test harness                                                               */
/* ------------------------------------------------------------------------- */
static void reset_stubs(void)
{
    tx_pending = FALSE;
    tx_calls   = 0;
    tx_return  = E_OK;
    comm_active_calls = 0;
    comm_inactive_calls = 0;
    bswm_calls = 0;

    dem_selected_dtc = 0u;
    dem_selection_result = E_OK;
    memset(dem_clear_results, 0, sizeof(dem_clear_results));
    dem_clear_calls = 0;
    dem_availability_mask = 0xFFu;
    dem_filter_calls = 0;
    dem_filter_count = 0u;
    dem_filter_pending_at = -1;
    dem_dtc_status = 0x2Fu;
    dem_status_result = E_OK;
    dem_record_lock = 0;
    dem_record_enable_calls = 0;
    dem_size_result = E_OK;
    dem_records_available = 0u;
    dem_dtc_setting_enable_calls = 0;
    dem_dtc_setting_disable_calls = 0;
    dem_dtc_setting_result = E_OK;

    f190_value[0] = 0xDEu; f190_value[1] = 0xADu; f190_value[2] = 0xBEu; f190_value[3] = 0xEFu;
    f190_write_return = E_OK;
    f190_write_pending = 0;
    f191_condition_return = E_OK;
    f191_condition_nrc = 0u;
    f192_length = 3u;
    f195_pending = 0;
    f195_calls = 0;
    f195_cancelled = 0;
    key_result = E_OK;
    seed_calls = 0;
    routine_pending = 0;
    custom_mode = CUSTOM_OK;
    custom_pending = 0;
    custom_final_nrc = 0u;
    custom_calls = 0;
    indication_return = E_OK;
    indication_nrc = 0u;
    indication_calls = 0;
    confirmation_calls = 0;
    session_cb_calls = 0;
    security_cb_calls = 0;
    reset_request_return = E_OK;
    reset_execute_calls = 0;
    comctrl_cb_calls = 0;
    dtc_setting_cb_calls = 0;
}

static void start(void)
{
    reset_stubs();
    Det_Init(NULL_PTR);
    Dcm_Init(&Dcm_Config);
    Dcm_ComM_FullComModeEntered(0u);
    Dcm_ComM_FullComModeEntered(1u);
}

static void run(int ticks)
{
    while (ticks-- > 0) {
        Dcm_MainFunction();
    }
}

/* Delivers a request like a transport protocol: first chunk of up to 6 bytes, then 7 byte chunks. */
static BufReq_ReturnType receive(PduIdType rxId, const uint8* data, PduLengthType length)
{
    BufReq_ReturnType retVal;
    PduLengthType     available = 0u;
    PduLengthType     pos       = 0u;
    PduLengthType     chunk     = 6u;
    PduInfoType       info;
    BufReq_ReturnType result;
    uint8             copy[64];

    result = Dcm_StartOfReception(rxId, NULL_PTR, length, &available);
    if (result != BUFREQ_OK) {
        retVal = result;
    } else {
        memcpy(copy, data, length);
        while (pos < length) {
            if (chunk > (PduLengthType)(length - pos)) {
                chunk = (PduLengthType)(length - pos);
            }
            info.SduDataPtr  = &copy[pos];
            info.MetaDataPtr = NULL_PTR;
            info.SduLength   = chunk;
            UT_CHECK_EQ(Dcm_CopyRxData(rxId, &info, &available), BUFREQ_OK);
            pos   = (PduLengthType)(pos + chunk);
            chunk = 7u;
        }
        Dcm_TpRxIndication(rxId, E_OK);
        retVal = BUFREQ_OK;
    }

    return retVal;
}

/* Fetches a pending transmission in 7 byte chunks and confirms it. */
static PduLengthType fetch(void)
{
    PduLengthType retVal;
    boolean retDone = FALSE;
    PduIdType     confId    = (tx_pdu == PDUR_TX_0) ? TX_CONF : TX_CONF_1;
    PduLengthType pos       = 0u;
    PduLengthType available = 0u;
    PduInfoType   info;

    if (!tx_pending) {
        retVal = 0u;
    } else {
        memset(tx_data, 0, sizeof(tx_data));
        while ((retDone == FALSE) && (pos < tx_len)) {
            PduLengthType chunk = (PduLengthType)(tx_len - pos);

            if (chunk > 7u) {
                chunk = 7u;
            }

            info.SduDataPtr  = &tx_data[pos];
            info.MetaDataPtr = NULL_PTR;
            info.SduLength   = chunk;
            if (Dcm_CopyTxData(confId, &info, NULL_PTR, &available) != BUFREQ_OK) {
                retVal = 0u;
                retDone = TRUE;
            } else {
                pos = (PduLengthType)(pos + chunk);
            }
        }
        if (retDone == FALSE) {
            tx_pending = FALSE;
            Dcm_TpTxConfirmation(confId, E_OK);
            retVal = tx_len;
        }
    }

    return retVal;
}

/* Request on the given Rx PDU followed by one main function call. */
#define REQ_ON(rxId, ...) \
    do { const uint8 req_[] = { __VA_ARGS__ }; \
         UT_CHECK_EQ(receive((rxId), req_, (PduLengthType)sizeof(req_)), BUFREQ_OK); \
         Dcm_MainFunction(); } while (0)
#define REQ(...)        REQ_ON(RX_PHYS, __VA_ARGS__)
#define REQ_FUNC(...)   REQ_ON(RX_FUNC, __VA_ARGS__)

/* Expects exactly this transmission (no main function call). */
#define EXPECT_TX(...) \
    do { const uint8 exp_[] = { __VA_ARGS__ }; PduLengthType got_ = fetch(); \
         UT_CHECK_EQ(got_, sizeof(exp_)); UT_CHECK_MEM(tx_data, exp_, sizeof(exp_)); } while (0)
/* Expects this final response and lets the Dcm finish the request. */
#define EXPECT_RSP(...) \
    do { EXPECT_TX(__VA_ARGS__); Dcm_MainFunction(); } while (0)
#define EXPECT_NO_RSP() \
    do { UT_CHECK_EQ(tx_pending, FALSE); Dcm_MainFunction(); UT_CHECK_EQ(tx_pending, FALSE); } while (0)

static uint8 session(void)
{
    Dcm_SesCtrlType level = 0u;

    UT_CHECK_EQ(Dcm_GetSesCtrlType(&level), E_OK);
    return level;
}

static uint8 security(void)
{
    Dcm_SecLevelType level = 0xEEu;

    UT_CHECK_EQ(Dcm_GetSecurityLevel(&level), E_OK);
    return level;
}

static void enter_extended(void)
{
    REQ(0x10, 0x03);
    EXPECT_RSP(0x50, 0x03, 0x00, 0x32, 0x01, 0xF4);
    UT_CHECK_EQ(session(), DCM_EXTENDED_DIAGNOSTIC_SESSION);
}

static void unlock_level1(void)
{
    REQ(0x27, 0x01);
    EXPECT_RSP(0x67, 0x01, 0x11, 0x22);
    REQ(0x27, 0x02, 0xEE, 0xDD);
    EXPECT_RSP(0x67, 0x02);
    UT_CHECK_EQ(security(), 1);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_tester_present(void)
{
    start();
    REQ(0x3E, 0x00);
    UT_CHECK_EQ(comm_active_calls, 1);
    UT_CHECK_EQ(comm_inactive_calls, 0);
    EXPECT_RSP(0x7E, 0x00);
    UT_CHECK_EQ(comm_inactive_calls, 1);            /* default session: released after the response */
    UT_CHECK_EQ(confirmation_calls, 1);
    UT_CHECK_EQ(confirmation_status, DCM_RES_POS_OK);

    REQ(0x3E, 0x80);                                /* suppressPosRspMsgIndicationBit */
    EXPECT_NO_RSP();
    REQ_FUNC(0x3E, 0x80);
    EXPECT_NO_RSP();
    REQ_FUNC(0x3E, 0x00);
    EXPECT_RSP(0x7E, 0x00);
    REQ(0x3E, 0x01);
    EXPECT_RSP(0x7F, 0x3E, 0x12);
    UT_CHECK_EQ(confirmation_status, DCM_RES_NEG_OK);
    REQ(0x3E, 0x00, 0x00);
    EXPECT_RSP(0x7F, 0x3E, 0x13);
    REQ(0x3E);
    EXPECT_RSP(0x7F, 0x3E, 0x13);
    UT_CHECK_EQ(comm_active_calls, comm_inactive_calls);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_session_control_and_s3(void)
{
    start();
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);
    REQ(0x10, 0x03);
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);    /* switches after the response */
    EXPECT_TX(0x50, 0x03, 0x00, 0x32, 0x01, 0xF4);
    Dcm_MainFunction();
    UT_CHECK_EQ(session(), DCM_EXTENDED_DIAGNOSTIC_SESSION);
    UT_CHECK_EQ(session_cb_calls, 1);
    UT_CHECK_EQ(session_cb_old, DCM_DEFAULT_SESSION);
    UT_CHECK_EQ(session_cb_new, DCM_EXTENDED_DIAGNOSTIC_SESSION);
    UT_CHECK_EQ(comm_active_calls, 1);
    UT_CHECK_EQ(comm_inactive_calls, 0);            /* a non-default session keeps the channel awake */

    REQ(0x10, 0x05);
    EXPECT_RSP(0x7F, 0x10, 0x12);
    REQ(0x10, 0x03, 0x00);
    EXPECT_RSP(0x7F, 0x10, 0x13);
    REQ(0x10);
    EXPECT_RSP(0x7F, 0x10, 0x13);

    /* TesterPresent restarts S3. */
    run(15);
    UT_CHECK_EQ(session(), DCM_EXTENDED_DIAGNOSTIC_SESSION);
    REQ_FUNC(0x3E, 0x80);
    run(15);
    UT_CHECK_EQ(session(), DCM_EXTENDED_DIAGNOSTIC_SESSION);
    run(10);
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);    /* S3 expired */
    UT_CHECK_EQ(session_cb_new, DCM_DEFAULT_SESSION);
    UT_CHECK_EQ(comm_inactive_calls, 1);

    /* Programming session reports its own timing; suppressed response still switches. */
    REQ(0x10, 0x02);
    EXPECT_RSP(0x50, 0x02, 0x00, 0x19, 0x01, 0xF4);
    UT_CHECK_EQ(session(), DCM_PROGRAMMING_SESSION);
    REQ(0x10, 0x81);
    EXPECT_NO_RSP();
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);

    /* API driven return to the default session. */
    enter_extended();
    UT_CHECK_EQ(Dcm_ResetToDefaultSession(), E_OK);
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);
}

static void test_service_verification(void)
{
    start();
    REQ(0x99, 0x01);
    EXPECT_RSP(0x7F, 0x99, 0x11);
    REQ_FUNC(0x99, 0x01);                           /* NRC 0x11 is not sent on functional requests */
    EXPECT_NO_RSP();
    UT_CHECK_EQ(confirmation_calls, 2);
    REQ(0x7F, 0x10, 0x11);                          /* a response SID is ignored completely */
    EXPECT_NO_RSP();
    REQ(0xC5, 0x00);
    EXPECT_NO_RSP();
    UT_CHECK_EQ(confirmation_calls, 2);

    REQ(0x85, 0x02);                                /* only configured for the extended session */
    EXPECT_RSP(0x7F, 0x85, 0x7F);
    REQ_FUNC(0x85, 0x02);
    EXPECT_NO_RSP();
    REQ_FUNC(0x27, 0x01);                           /* physical addressing only */
    EXPECT_NO_RSP();
    REQ(0xBC, 0x00);                                /* service requires security level 1 */
    EXPECT_RSP(0x7F, 0xBC, 0x33);

    /* Sub-service table of service 0xBB */
    REQ(0xBB, 0x01);
    EXPECT_RSP(0xFB, 0x01, 0x00);
    REQ_FUNC(0xBB, 0x01);
    EXPECT_RSP(0xFB, 0x01, 0x01);
    REQ(0xBB, 0x81);
    EXPECT_NO_RSP();
    REQ(0xBB, 0x05);
    EXPECT_RSP(0x7F, 0xBB, 0x12);
    REQ_FUNC(0xBB, 0x05);
    EXPECT_NO_RSP();
    REQ(0xBB, 0x02);
    EXPECT_RSP(0x7F, 0xBB, 0x7E);
    REQ_FUNC(0xBB, 0x02);
    EXPECT_NO_RSP();
    REQ(0xBB, 0x03);
    EXPECT_RSP(0x7F, 0xBB, 0x33);
    REQ_FUNC(0xBB, 0x03);                           /* NRC 0x33 is sent on functional requests too */
    EXPECT_RSP(0x7F, 0xBB, 0x33);
    REQ(0xBB);
    EXPECT_RSP(0x7F, 0xBB, 0x13);

    /* A handler that fails without an NRC is answered with conditionsNotCorrect. */
    custom_mode = CUSTOM_FAIL_NO_NRC;
    REQ(0xBA, 0x00);
    EXPECT_RSP(0x7F, 0xBA, 0x22);
    UT_CHECK_EQ(confirmation_status, DCM_RES_NEG_OK);
}

static void test_read_data_by_identifier(void)
{
    start();
    REQ(0x22, 0xF1, 0x90);
    EXPECT_RSP(0x62, 0xF1, 0x90, 0xDE, 0xAD, 0xBE, 0xEF);

    /* Several DIDs; unknown ones are skipped when at least one is supported. */
    REQ(0x22, 0xF1, 0x91, 0x12, 0x34, 0xF1, 0x90, 0xF1, 0x92);
    EXPECT_RSP(0x62, 0xF1, 0x91, 0xAB, 0xCD, 0xF1, 0x90, 0xDE, 0xAD, 0xBE, 0xEF, 0xF1, 0x92, 0x20, 0x21, 0x22);
    REQ(0x22, 0x12, 0x34);
    EXPECT_RSP(0x7F, 0x22, 0x31);
    REQ_FUNC(0x22, 0x12, 0x34);
    EXPECT_NO_RSP();

    REQ(0x22, 0xF1);
    EXPECT_RSP(0x7F, 0x22, 0x13);
    REQ(0x22, 0xF1, 0x90, 0xF1);
    EXPECT_RSP(0x7F, 0x22, 0x13);
    REQ(0x22, 0xF1, 0x90, 0xF1, 0x90, 0xF1, 0x90, 0xF1, 0x90, 0xF1, 0x90);     /* five DIDs, limit is four */
    EXPECT_RSP(0x7F, 0x22, 0x13);

    /* Condition check, variable length, session and security rights. */
    f191_condition_return = E_NOT_OK;
    f191_condition_nrc    = DCM_E_VEHICLESPEEDTOOHIGH;
    REQ(0x22, 0xF1, 0x91);
    EXPECT_RSP(0x7F, 0x22, 0x88);
    f191_condition_nrc = 0u;
    REQ(0x22, 0xF1, 0x91);
    EXPECT_RSP(0x7F, 0x22, 0x22);
    f192_length = 8u;
    REQ(0x22, 0xF1, 0x92);
    EXPECT_RSP(0x62, 0xF1, 0x92, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27);
    f192_length = 9u;                               /* more than configured: interface error */
    REQ(0x22, 0xF1, 0x92);
    EXPECT_RSP(0x7F, 0x22, 0x10);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    REQ(0x22, 0xF1, 0x93);                          /* readable in the extended session only */
    EXPECT_RSP(0x7F, 0x22, 0x31);
    REQ(0x22, 0xF1, 0x94);
    EXPECT_RSP(0x7F, 0x22, 0x33);
    REQ(0x22, 0xF1, 0xA0);                          /* 200 bytes do not fit into the Tx buffer */
    EXPECT_RSP(0x7F, 0x22, 0x14);

    enter_extended();
    REQ(0x22, 0xF1, 0x93);
    EXPECT_RSP(0x62, 0xF1, 0x93, 0x93);
    unlock_level1();
    REQ(0x22, 0xF1, 0x94);
    EXPECT_RSP(0x62, 0xF1, 0x94, 0x94);
}

static void test_response_pending(void)
{
    start();
    /* Answer within P2: no NRC 0x78. */
    f195_pending = 3;
    REQ(0x22, 0xF1, 0x95);
    run(2);
    UT_CHECK_EQ(tx_pending, FALSE);
    run(1);
    EXPECT_RSP(0x62, 0xF1, 0x95, 0x95);
    UT_CHECK_EQ(f195_calls, 4);
    UT_CHECK_EQ(f195_last_op, DCM_PENDING);

    /* P2 expires in the fifth main function call. */
    f195_pending = 12;
    REQ(0x22, 0xF1, 0x95);
    run(3);
    UT_CHECK_EQ(tx_pending, FALSE);
    run(1);
    EXPECT_TX(0x7F, 0x22, 0x78);
    run(8);                                         /* pending calls 6..13: the last one delivers */
    EXPECT_RSP(0x62, 0xF1, 0x95, 0x95);
    UT_CHECK_EQ(confirmation_status, DCM_RES_POS_OK);

    /* The application never finishes: three NRC 0x78, then cancel and general reject. */
    f195_pending = -1;
    f195_calls   = 0;
    REQ(0x22, 0xF1, 0x95);
    run(4);
    EXPECT_TX(0x7F, 0x22, 0x78);
    run(9);
    UT_CHECK_EQ(tx_pending, FALSE);
    run(1);                                         /* P2* = 10 ticks */
    EXPECT_TX(0x7F, 0x22, 0x78);
    run(10);
    EXPECT_TX(0x7F, 0x22, 0x78);
    run(9);
    UT_CHECK_EQ(f195_cancelled, 0);
    run(1);
    UT_CHECK_EQ(f195_cancelled, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    run(1);
    EXPECT_RSP(0x7F, 0x22, 0x10);
    UT_CHECK_EQ(confirmation_status, DCM_RES_NEG_OK);

    /* After NRC 0x78 a positive response is sent even with the suppress bit. */
    custom_mode    = CUSTOM_PENDING;
    custom_pending = 6;
    REQ(0xBB, 0x81);
    run(4);
    EXPECT_TX(0x7F, 0xBB, 0x78);
    run(2);
    EXPECT_RSP(0xFB, 0x01, 0x00);

    /* ... and so is a negative response that is otherwise not sent on functional requests. */
    custom_mode      = CUSTOM_OK;
    custom_final_nrc = DCM_E_REQUESTOUTOFRANGE;
    REQ_FUNC(0xBA, 0x00);
    EXPECT_NO_RSP();
    custom_mode    = CUSTOM_PENDING;
    custom_pending = 6;
    REQ_FUNC(0xBA, 0x00);
    run(4);
    EXPECT_TX(0x7F, 0xBA, 0x78);
    run(2);
    EXPECT_RSP(0x7F, 0xBA, 0x31);
}

static void test_force_response_pending(void)
{
    start();
    custom_mode = CUSTOM_FORCE_RCRRP;
    REQ(0xBA, 0x42);
    EXPECT_TX(0x7F, 0xBA, 0x78);                    /* sent immediately, not at P2 */
    UT_CHECK_EQ(custom_calls, 1);
    UT_CHECK_EQ(custom_ops[0], DCM_INITIAL);
    Dcm_MainFunction();
    UT_CHECK_EQ(custom_calls, 2);
    UT_CHECK_EQ(custom_ops[1], DCM_FORCE_RCRRP_OK);
    EXPECT_RSP(0xFA, 0x42, 0x00);
    UT_CHECK_EQ(custom_calls, 3);
    UT_CHECK_EQ(custom_ops[2], DCM_POS_RESPONSE_SENT);

    /* The handler is not called again before NRC 0x78 is confirmed. */
    custom_calls = 0;
    REQ(0xBA, 0x43);
    run(3);
    UT_CHECK_EQ(custom_calls, 1);
    EXPECT_TX(0x7F, 0xBA, 0x78);
    Dcm_MainFunction();
    EXPECT_RSP(0xFA, 0x43, 0x00);
}

static void test_write_data_by_identifier(void)
{
    start();
    REQ(0x2E, 0xF1, 0x90, 1, 2, 3, 4);              /* writable in the extended session only */
    EXPECT_RSP(0x7F, 0x2E, 0x31);
    enter_extended();
    REQ(0x2E, 0xF1, 0x90, 1, 2, 3, 4);
    EXPECT_RSP(0x7F, 0x2E, 0x33);
    unlock_level1();
    REQ(0x2E, 0xF1, 0x90, 1, 2, 3, 4);
    EXPECT_RSP(0x6E, 0xF1, 0x90);
    REQ(0x22, 0xF1, 0x90);
    EXPECT_RSP(0x62, 0xF1, 0x90, 1, 2, 3, 4);

    REQ(0x2E, 0xF1, 0x90, 1, 2, 3);
    EXPECT_RSP(0x7F, 0x2E, 0x13);
    REQ(0x2E, 0xF1, 0x90);
    EXPECT_RSP(0x7F, 0x2E, 0x13);
    REQ(0x2E, 0xF1, 0x91, 1, 2);                    /* read only */
    EXPECT_RSP(0x7F, 0x2E, 0x31);
    REQ(0x2E, 0x12, 0x34, 1);
    EXPECT_RSP(0x7F, 0x2E, 0x31);

    f190_write_pending = 2;
    REQ(0x2E, 0xF1, 0x90, 5, 6, 7, 8);
    UT_CHECK_EQ(tx_pending, FALSE);
    run(2);
    EXPECT_RSP(0x6E, 0xF1, 0x90);
    f190_write_return = E_NOT_OK;
    f190_write_nrc    = DCM_E_GENERALPROGRAMMINGFAILURE;
    REQ(0x2E, 0xF1, 0x90, 9, 9, 9, 9);
    EXPECT_RSP(0x7F, 0x2E, 0x72);
    UT_CHECK_EQ(f190_value[0], 5);
}

static void test_security_access(void)
{
    start();
    REQ(0x27, 0x01);                                /* not in the default session */
    EXPECT_RSP(0x7F, 0x27, 0x7F);
    enter_extended();

    REQ(0x27, 0x02, 0xEE, 0xDD);                    /* key without seed */
    EXPECT_RSP(0x7F, 0x27, 0x24);
    REQ(0x27, 0x07);                                /* level 4 is not configured */
    EXPECT_RSP(0x7F, 0x27, 0x12);
    REQ(0x27, 0x00);
    EXPECT_RSP(0x7F, 0x27, 0x12);
    REQ(0x27, 0x01, 0x00);
    EXPECT_RSP(0x7F, 0x27, 0x13);

    /* Wrong key twice: invalid key, then attempts exceeded and delay. */
    REQ(0x27, 0x01);
    EXPECT_RSP(0x67, 0x01, 0x11, 0x22);
    REQ(0x27, 0x02, 0x00, 0x00);
    EXPECT_RSP(0x7F, 0x27, 0x35);
    REQ(0x27, 0x02, 0xEE, 0xDD);                    /* the seed is used up */
    EXPECT_RSP(0x7F, 0x27, 0x24);
    REQ(0x27, 0x01);
    EXPECT_RSP(0x67, 0x01, 0x11, 0x22);
    REQ(0x27, 0x02, 0x00, 0x00);
    EXPECT_RSP(0x7F, 0x27, 0x36);
    REQ(0x27, 0x01);
    EXPECT_RSP(0x7F, 0x27, 0x37);
    REQ_FUNC(0x3E, 0x80);
    run(8);                                         /* delay of 10 ticks */
    REQ(0x27, 0x01);
    EXPECT_RSP(0x67, 0x01, 0x11, 0x22);
    REQ(0x27, 0x02, 0xEE);                          /* wrong key length */
    EXPECT_RSP(0x7F, 0x27, 0x13);

    UT_CHECK_EQ(security(), DCM_SEC_LEV_LOCKED);
    unlock_level1();
    UT_CHECK_EQ(security_cb_calls, 1);
    UT_CHECK_EQ(security_cb_new, 1);
    REQ(0xBC, 0x07);                                /* service bound to level 1 is available now */
    EXPECT_RSP(0xFC, 0x07, 0x00);

    /* Already unlocked: zero seed, application not asked. */
    seed_calls = 0;
    REQ(0x27, 0x01);
    EXPECT_RSP(0x67, 0x01, 0x00, 0x00);
    UT_CHECK_EQ(seed_calls, 0);
    REQ(0x27, 0x02, 0xEE, 0xDD);
    EXPECT_RSP(0x7F, 0x27, 0x24);

    /* Level 2: boot delay has expired meanwhile, data record is passed on. */
    REQ(0x27, 0x03, 0x7A);
    EXPECT_RSP(0x67, 0x03, 1, 2, 3, 4);
    UT_CHECK_EQ(seed_adr, 0x7A);
    REQ(0x27, 0x03);
    EXPECT_RSP(0x7F, 0x27, 0x13);
    REQ(0x27, 0x03, 0x7A);
    EXPECT_RSP(0x67, 0x03, 1, 2, 3, 4);
    key_result = E_NOT_OK;                          /* application error without NRC */
    REQ(0x27, 0x04, 0xEE, 0xDD);
    EXPECT_RSP(0x7F, 0x27, 0x22);
    key_result = E_OK;
    REQ(0x27, 0x03, 0x7A);
    EXPECT_RSP(0x67, 0x03, 1, 2, 3, 4);
    REQ(0x27, 0x04, 0xEE, 0xDD);
    EXPECT_RSP(0x67, 0x04);
    UT_CHECK_EQ(security(), 2);

    /* Every session change locks the ECU again. */
    REQ(0x10, 0x03);
    EXPECT_RSP(0x50, 0x03, 0x00, 0x32, 0x01, 0xF4);
    UT_CHECK_EQ(security(), DCM_SEC_LEV_LOCKED);
    UT_CHECK_EQ(security_cb_new, DCM_SEC_LEV_LOCKED);
}

static void test_security_boot_delay(void)
{
    start();
    enter_extended();                               /* two of the four delay ticks have passed */
    REQ(0x27, 0x03, 0x00);
    EXPECT_RSP(0x7F, 0x27, 0x37);
    REQ(0x27, 0x03, 0x00);
    EXPECT_RSP(0x67, 0x03, 1, 2, 3, 4);
}

static void test_ecu_reset(void)
{
    start();
    REQ(0x11, 0x01);
    UT_CHECK_EQ(reset_execute_calls, 0);
    EXPECT_TX(0x51, 0x01);
    UT_CHECK_EQ(reset_execute_calls, 0);            /* not before the response is confirmed */
    Dcm_MainFunction();
    UT_CHECK_EQ(reset_execute_calls, 1);
    UT_CHECK_EQ(reset_execute_type, 0x01);

    REQ(0x11, 0x04);
    EXPECT_RSP(0x51, 0x04, 0xFF);
    REQ(0x11, 0x02);
    EXPECT_RSP(0x7F, 0x11, 0x12);
    REQ(0x11, 0x01, 0x00);
    EXPECT_RSP(0x7F, 0x11, 0x13);
    reset_request_return = E_NOT_OK;
    REQ(0x11, 0x03);
    EXPECT_RSP(0x7F, 0x11, 0x22);
    UT_CHECK_EQ(reset_execute_calls, 2);

    /* Suppressed response: the reset is still executed. */
    reset_request_return = E_OK;
    REQ_FUNC(0x11, 0x83);
    EXPECT_NO_RSP();
    UT_CHECK_EQ(reset_execute_calls, 3);
    UT_CHECK_EQ(reset_execute_type, 0x03);

    /* No reset if the response could not be sent. */
    REQ(0x11, 0x01);
    UT_CHECK_EQ(tx_pending, TRUE);
    tx_pending = FALSE;
    Dcm_TpTxConfirmation(TX_CONF, E_NOT_OK);
    Dcm_MainFunction();
    UT_CHECK_EQ(reset_execute_calls, 3);
    UT_CHECK_EQ(confirmation_status, DCM_RES_POS_NOT_OK);
}

static void test_routine_control(void)
{
    start();
    REQ(0x31, 0x01, 0x02, 0x03, 0x10);              /* routine 0x0203 needs the extended session */
    EXPECT_RSP(0x7F, 0x31, 0x31);
    enter_extended();
    REQ(0x31, 0x01, 0x02, 0x03, 0x10, 0x20);
    EXPECT_RSP(0x71, 0x01, 0x02, 0x03, 0x11, 0x20, 0x5A);
    REQ(0x31, 0x01, 0x02, 0x03);
    EXPECT_RSP(0x71, 0x01, 0x02, 0x03, 0x5A);
    REQ(0x31, 0x02, 0x02, 0x03);
    EXPECT_RSP(0x71, 0x02, 0x02, 0x03);
    REQ(0x31, 0x03, 0x02, 0x03);                    /* application rejects with its own NRC */
    EXPECT_RSP(0x7F, 0x31, 0x24);
    REQ(0x31, 0x81, 0x02, 0x03);
    EXPECT_NO_RSP();

    REQ(0x31, 0x04, 0x02, 0x03);
    EXPECT_RSP(0x7F, 0x31, 0x12);
    REQ(0x31, 0x01, 0x02);
    EXPECT_RSP(0x7F, 0x31, 0x13);
    REQ(0x31, 0x01, 0x12, 0x34);
    EXPECT_RSP(0x7F, 0x31, 0x31);
    REQ(0x31, 0x01, 0x02, 0x04);                    /* routine 0x0204 needs security level 1 */
    EXPECT_RSP(0x7F, 0x31, 0x33);
    unlock_level1();
    REQ(0x31, 0x02, 0x02, 0x04);                    /* stop is not supported by this routine */
    EXPECT_RSP(0x7F, 0x31, 0x12);

    routine_pending = 2;
    REQ(0x31, 0x01, 0x02, 0x04, 0x01);
    UT_CHECK_EQ(tx_pending, FALSE);
    run(2);
    EXPECT_RSP(0x71, 0x01, 0x02, 0x04, 0x02, 0x5A);
    UT_CHECK_EQ(routine_last_op, DCM_PENDING);
}

static void test_communication_control(void)
{
    start();
    REQ(0x28, 0x03, 0x01);
    EXPECT_RSP(0x7F, 0x28, 0x7F);
    enter_extended();

    /* Disable Rx and Tx of normal messages on all networks. */
    REQ(0x28, 0x03, 0x01);
    UT_CHECK_EQ(bswm_calls, 0);
    EXPECT_TX(0x68, 0x03);
    UT_CHECK_EQ(bswm_calls, 0);                     /* applied after the response */
    Dcm_MainFunction();
    UT_CHECK_EQ(bswm_calls, 2);
    UT_CHECK_EQ(bswm_channels[0], 0);
    UT_CHECK_EQ(bswm_channels[1], 1);
    UT_CHECK_EQ(bswm_modes[0], DCM_DISABLE_RX_TX_NORMAL);
    UT_CHECK_EQ(comctrl_cb_calls, 2);

    /* Enable Rx / disable Tx for normal and NM messages on the receiving network only. */
    bswm_calls = 0;
    REQ(0x28, 0x01, 0xF3);
    EXPECT_RSP(0x68, 0x01);
    UT_CHECK_EQ(bswm_calls, 1);
    UT_CHECK_EQ(bswm_channels[0], 0);
    UT_CHECK_EQ(bswm_modes[0], DCM_ENABLE_RX_DISABLE_TX_NORM_NM);
    bswm_calls = 0;
    REQ(0x28, 0x02, 0x02);
    EXPECT_RSP(0x68, 0x02);
    UT_CHECK_EQ(bswm_modes[0], DCM_DISABLE_RX_ENABLE_TX_NM);

    REQ(0x28, 0x00, 0x00);
    EXPECT_RSP(0x7F, 0x28, 0x31);
    REQ(0x28, 0x00, 0x11);                          /* specific subnet numbers are not configured */
    EXPECT_RSP(0x7F, 0x28, 0x31);
    REQ(0x28, 0x04, 0x01);
    EXPECT_RSP(0x7F, 0x28, 0x12);
    REQ(0x28, 0x03);
    EXPECT_RSP(0x7F, 0x28, 0x13);

    /* Leaving the session restores full communication. */
    bswm_calls = 0;
    run(21);
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);
    UT_CHECK_EQ(bswm_calls, 2);
    UT_CHECK_EQ(bswm_modes[0], DCM_ENABLE_RX_TX_NORM_NM);
    UT_CHECK_EQ(bswm_modes[1], DCM_ENABLE_RX_TX_NORM_NM);
}

static void test_control_dtc_setting(void)
{
    start();
    enter_extended();
    REQ(0x85, 0x02);
    EXPECT_RSP(0xC5, 0x02);
    UT_CHECK_EQ(dem_dtc_setting_disable_calls, 1);
    UT_CHECK_EQ(dtc_setting_cb_calls, 1);
    UT_CHECK_EQ(dtc_setting_cb_state, FALSE);
    REQ(0x85, 0x01);
    EXPECT_RSP(0xC5, 0x01);
    UT_CHECK_EQ(dem_dtc_setting_enable_calls, 1);
    UT_CHECK_EQ(dtc_setting_cb_state, TRUE);
    REQ(0x85, 0x03);
    EXPECT_RSP(0x7F, 0x85, 0x12);
    REQ(0x85, 0x02, 0xFF, 0xFF, 0xFF);
    EXPECT_RSP(0x7F, 0x85, 0x13);
    dem_dtc_setting_result = E_NOT_OK;
    REQ(0x85, 0x02);
    EXPECT_RSP(0x7F, 0x85, 0x22);
    dem_dtc_setting_result = E_OK;

    /* DTC setting is switched on again when the session times out. */
    REQ(0x85, 0x82);
    EXPECT_NO_RSP();
    UT_CHECK_EQ(dem_dtc_setting_disable_calls, 3);
    UT_CHECK_EQ(dem_dtc_setting_enable_calls, 1);
    run(21);
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);
    UT_CHECK_EQ(dem_dtc_setting_enable_calls, 2);
    UT_CHECK_EQ(dtc_setting_cb_state, TRUE);
    /* Nothing to restore on the next session change. */
    enter_extended();
    run(21);
    UT_CHECK_EQ(dem_dtc_setting_enable_calls, 2);
}

static void test_clear_diagnostic_information(void)
{
    start();
    REQ(0x14, 0xFF, 0xFF, 0xFF);
    EXPECT_RSP(0x54);
    UT_CHECK_EQ(dem_selected_dtc, 0xFFFFFFu);
    UT_CHECK_EQ(dem_clear_calls, 1);
    REQ(0x14, 0x12, 0x34, 0x56);
    EXPECT_RSP(0x54);
    UT_CHECK_EQ(dem_selected_dtc, 0x123456u);

    REQ(0x14, 0xFF, 0xFF);
    EXPECT_RSP(0x7F, 0x14, 0x13);
    REQ(0x14, 0xFF, 0xFF, 0xFF, 0x01);
    EXPECT_RSP(0x7F, 0x14, 0x13);
    dem_selection_result = DEM_WRONG_DTC;
    REQ(0x14, 0x00, 0x00, 0x01);
    EXPECT_RSP(0x7F, 0x14, 0x31);
    dem_selection_result = E_OK;

    /* The Dem needs several calls. */
    dem_clear_calls = 0;
    dem_clear_results[0] = DEM_PENDING;
    dem_clear_results[1] = DEM_PENDING;
    dem_clear_results[2] = E_OK;
    REQ(0x14, 0xFF, 0xFF, 0xFF);
    UT_CHECK_EQ(tx_pending, FALSE);
    run(2);
    EXPECT_RSP(0x54);
    UT_CHECK_EQ(dem_clear_calls, 3);

    dem_clear_calls = 0;
    dem_clear_results[0] = DEM_CLEAR_MEMORY_ERROR;
    REQ(0x14, 0xFF, 0xFF, 0xFF);
    EXPECT_RSP(0x7F, 0x14, 0x72);
    dem_clear_calls = 0;
    dem_clear_results[0] = DEM_CLEAR_BUSY;
    REQ(0x14, 0xFF, 0xFF, 0xFF);
    EXPECT_RSP(0x7F, 0x14, 0x22);
    dem_clear_calls = 0;
    dem_clear_results[0] = DEM_CLEAR_FAILED;
    REQ(0x14, 0xFF, 0xFF, 0xFF);
    EXPECT_RSP(0x7F, 0x14, 0x22);
}

static void test_read_dtc_information(void)
{
    start();
    dem_filter_count = 2u;
    REQ(0x19, 0x01, 0x08);
    EXPECT_RSP(0x59, 0x01, 0xFF, 0x01, 0x00, 0x02);
    UT_CHECK_EQ(dem_filter_mask, 0x08);
    REQ(0x19, 0x02, 0x0C);
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x10, 0x00, 0x00, 0x08, 0x10, 0x00, 0x01, 0x09);
    REQ(0x19, 0x0A);
    EXPECT_RSP(0x59, 0x0A, 0xFF, 0x10, 0x00, 0x00, 0x08, 0x10, 0x00, 0x01, 0x09);
    UT_CHECK_EQ(dem_filter_mask, 0x00);

    /* Only supported status bits are used; a mask without any matches nothing. */
    dem_availability_mask = 0x09u;
    dem_filter_calls = 0;
    REQ(0x19, 0x02, 0x0C);
    EXPECT_RSP(0x59, 0x02, 0x09, 0x10, 0x00, 0x00, 0x08, 0x10, 0x00, 0x01, 0x09);
    UT_CHECK_EQ(dem_filter_mask, 0x08);
    REQ(0x19, 0x02, 0x04);
    EXPECT_RSP(0x59, 0x02, 0x09);
    REQ(0x19, 0x01, 0x04);
    EXPECT_RSP(0x59, 0x01, 0x09, 0x01, 0x00, 0x00);
    UT_CHECK_EQ(dem_filter_calls, 1);
    dem_availability_mask = 0xFFu;

    /* The Dem interrupts the iteration: continued in the next call. */
    dem_filter_pending_at = 1;
    REQ(0x19, 0x02, 0xFF);
    UT_CHECK_EQ(tx_pending, FALSE);
    Dcm_MainFunction();
    EXPECT_RSP(0x59, 0x02, 0xFF, 0x10, 0x00, 0x00, 0x08, 0x10, 0x00, 0x01, 0x09);

    /* More DTCs than fit into the response. */
    dem_filter_count = 40u;
    REQ(0x19, 0x02, 0xFF);
    EXPECT_RSP(0x7F, 0x19, 0x14);
    dem_filter_count = 2u;

    REQ(0x19, 0x02);
    EXPECT_RSP(0x7F, 0x19, 0x13);
    REQ(0x19, 0x0A, 0x00);
    EXPECT_RSP(0x7F, 0x19, 0x13);
    REQ(0x19, 0x03);
    EXPECT_RSP(0x7F, 0x19, 0x12);

    /* Snapshot records of a DTC. */
    dem_records_available = 2u;
    REQ(0x19, 0x04, 0x12, 0x34, 0x56, 0xFF);
    EXPECT_RSP(0x59, 0x04, 0x12, 0x34, 0x56, 0x2F, 0x01, 0x01, 0xF1, 0x90, 0x02, 0x01, 0xF1, 0x90);
    UT_CHECK_EQ(dem_selected_dtc, 0x123456u);
    UT_CHECK_EQ(dem_record_selected, 0xFF);
    UT_CHECK_EQ(dem_record_lock, 0);
    UT_CHECK_EQ(dem_record_enable_calls, 1);
    dem_records_available = 0u;                     /* nothing stored: DTC and status only */
    REQ(0x19, 0x04, 0x12, 0x34, 0x56, 0x01);
    EXPECT_RSP(0x59, 0x04, 0x12, 0x34, 0x56, 0x2F);
    dem_size_result = DEM_NO_SUCH_ELEMENT;          /* record number not configured */
    REQ(0x19, 0x04, 0x12, 0x34, 0x56, 0x09);
    EXPECT_RSP(0x7F, 0x19, 0x31);
    dem_size_result = E_OK;
    UT_CHECK_EQ(dem_record_lock, 0);
    REQ(0x19, 0x04, 0xBA, 0xD0, 0x00, 0x01);        /* unknown DTC */
    EXPECT_RSP(0x7F, 0x19, 0x31);
    dem_status_result = DEM_WRONG_DTC;
    REQ(0x19, 0x04, 0x12, 0x34, 0x56, 0x01);
    EXPECT_RSP(0x7F, 0x19, 0x31);
    dem_status_result = E_OK;
    UT_CHECK_EQ(dem_record_lock, 0);
    REQ(0x19, 0x04, 0x12, 0x34, 0x56);
    EXPECT_RSP(0x7F, 0x19, 0x13);
    dem_records_available = 40u;                    /* 160 bytes of records do not fit */
    REQ(0x19, 0x04, 0x12, 0x34, 0x56, 0xFF);
    EXPECT_RSP(0x7F, 0x19, 0x14);
    UT_CHECK_EQ(dem_record_lock, 0);

    /* Extended data records of a DTC. */
    dem_records_available = 1u;
    REQ(0x19, 0x06, 0x12, 0x34, 0x56, 0x01);
    EXPECT_RSP(0x59, 0x06, 0x12, 0x34, 0x56, 0x2F, 0x01, 0xEE, 0xDD);
    REQ(0x19, 0x06, 0x12, 0x34, 0x56, 0x00);
    EXPECT_RSP(0x7F, 0x19, 0x31);
    REQ(0x19, 0x06, 0x12, 0x34, 0x56, 0xF0);
    EXPECT_RSP(0x7F, 0x19, 0x31);
    UT_CHECK_EQ(dem_record_lock, 0);
}

static void test_transport_handling(void)
{
    PduLengthType available = 0u;
    PduInfoType   info;
    RetryInfoType retry;
    uint8         chunk[8];
    uint8         keepAlive[2] = { 0x3E, 0x80 };
    uint8         i;

    start();
    /* Request longer than the buffer. */
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 65u, &available), BUFREQ_E_OVFL);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 0u, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 64u, &available), BUFREQ_OK);
    UT_CHECK_EQ(available, 64);
    /* Reception error: back to idle. */
    Dcm_TpRxIndication(RX_PHYS, E_NOT_OK);
    UT_CHECK_EQ(comm_inactive_calls, 1);

    /* Multi-frame response, fetched in chunks. */
    REQ(0x22, 0xF1, 0xA1);
    UT_CHECK_EQ(tx_len, 103);
    UT_CHECK_EQ(fetch(), 103);
    UT_CHECK_EQ(tx_data[0], 0x62);
    UT_CHECK_EQ(tx_data[2], 0xA1);
    for (i = 0u; i < 100u; i++) {
        if (tx_data[3u + i] != i) {
            UT_CHECK_EQ(tx_data[3u + i], i);
        }
    }
    Dcm_MainFunction();

    /* While a request is processed further requests are rejected ... */
    f195_pending = 2;
    REQ(0x22, 0xF1, 0x95);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 2u, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS_1, NULL_PTR, 2u, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_FUNC, NULL_PTR, 3u, &available), BUFREQ_E_NOT_OK);
    /* ... except a concurrent functional TesterPresent, which is accepted and dropped. */
    UT_CHECK_EQ(Dcm_StartOfReception(RX_FUNC, NULL_PTR, 2u, &available), BUFREQ_OK);
    info.SduDataPtr  = keepAlive;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = 2u;
    UT_CHECK_EQ(Dcm_CopyRxData(RX_FUNC, &info, &available), BUFREQ_OK);
    UT_CHECK_EQ(available, 0);
    Dcm_TpRxIndication(RX_FUNC, E_OK);
    run(2);
    EXPECT_RSP(0x62, 0xF1, 0x95, 0x95);
    UT_CHECK_EQ(custom_calls, 0);

    /* Copy without data only reports the remaining length; retry rewinds. */
    REQ(0x22, 0xF1, 0x90);
    info.SduDataPtr = chunk;
    info.SduLength  = 0u;
    UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF, &info, NULL_PTR, &available), BUFREQ_OK);
    UT_CHECK_EQ(available, 7);
    info.SduLength = 4u;
    UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF, &info, NULL_PTR, &available), BUFREQ_OK);
    UT_CHECK_EQ(available, 3);
    UT_CHECK_EQ(chunk[0], 0x62);
    retry.TpDataState = TP_DATARETRY;
    retry.TxTpDataCnt = 4u;
    info.SduLength    = 7u;
    UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF, &info, &retry, &available), BUFREQ_OK);
    UT_CHECK_EQ(available, 0);
    UT_CHECK_EQ(chunk[0], 0x62);
    UT_CHECK_EQ(chunk[6], 0xEF);
    info.SduLength = 1u;
    UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF, &info, NULL_PTR, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF_1, &info, NULL_PTR, &available), BUFREQ_E_NOT_OK);
    tx_pending = FALSE;
    Dcm_TpTxConfirmation(TX_CONF, E_OK);
    Dcm_MainFunction();

    /* The transport refuses the response. */
    tx_return = E_NOT_OK;
    REQ(0x3E, 0x00);
    UT_CHECK_EQ(confirmation_status, DCM_RES_POS_NOT_OK);
    tx_return = E_OK;
    REQ(0x3E, 0x00);
    EXPECT_RSP(0x7E, 0x00);

    /* Too much data for the announced length. */
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 2u, &available), BUFREQ_OK);
    info.SduDataPtr = chunk;
    info.SduLength  = 3u;
    UT_CHECK_EQ(Dcm_CopyRxData(RX_PHYS, &info, &available), BUFREQ_E_NOT_OK);
    Dcm_TpRxIndication(RX_PHYS, E_NOT_OK);
    UT_CHECK_EQ(Dcm_CopyRxData(RX_PHYS, &info, &available), BUFREQ_E_NOT_OK);  /* no reception active */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_second_connection(void)
{
    Dcm_ProtocolType protocol = 0u;
    uint16 connection = 0xFFFFu;
    uint16 source = 0u;

    start();
    UT_CHECK_EQ(Dcm_GetActiveProtocol(&protocol, &connection, &source), E_OK);
    UT_CHECK_EQ(protocol, DCM_NO_ACTIVE_PROTOCOL);

    REQ_ON(RX_PHYS_1, 0x10, 0x03);
    UT_CHECK_EQ(tx_pdu, PDUR_TX_1);
    UT_CHECK_EQ(comm_last_channel, 1);
    EXPECT_RSP(0x50, 0x03, 0x00, 0x32, 0x01, 0xF4);
    UT_CHECK_EQ(Dcm_GetActiveProtocol(&protocol, &connection, &source), E_OK);
    UT_CHECK_EQ(protocol, DCM_UDS_ON_CAN);
    UT_CHECK_EQ(connection, 1);
    UT_CHECK_EQ(source, 0x0E01);

    /* A request of the other tester does not release the session owner's channel. */
    comm_active_calls = 0;
    comm_inactive_calls = 0;
    REQ(0x3E, 0x00);
    UT_CHECK_EQ(tx_pdu, PDUR_TX_0);
    EXPECT_RSP(0x7E, 0x00);
    UT_CHECK_EQ(comm_active_calls, 1);
    UT_CHECK_EQ(comm_inactive_calls, 1);
    UT_CHECK_EQ(comm_last_channel, 0);
    run(21);
    UT_CHECK_EQ(session(), DCM_DEFAULT_SESSION);
    UT_CHECK_EQ(comm_inactive_calls, 2);
    UT_CHECK_EQ(comm_last_channel, 1);
}

static void test_communication_modes(void)
{
    PduLengthType available = 0u;

    start();
    /* No communication: requests are not accepted. */
    Dcm_ComM_NoComModeEntered(0u);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 2u, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS_1, NULL_PTR, 2u, &available), BUFREQ_OK);
    Dcm_TpRxIndication(RX_PHYS_1, E_NOT_OK);

    /* Silent: the response waits for full communication ... */
    Dcm_ComM_SilentComModeEntered(0u);
    REQ(0x3E, 0x00);
    run(2);
    UT_CHECK_EQ(tx_pending, FALSE);
    Dcm_ComM_FullComModeEntered(0u);
    Dcm_MainFunction();
    EXPECT_RSP(0x7E, 0x00);

    /* ... but not longer than P2. */
    Dcm_ComM_SilentComModeEntered(0u);
    confirmation_calls = 0;
    REQ(0x3E, 0x00);
    run(3);
    UT_CHECK_EQ(confirmation_calls, 0);
    run(1);
    UT_CHECK_EQ(confirmation_calls, 1);
    UT_CHECK_EQ(confirmation_status, DCM_RES_POS_NOT_OK);
    UT_CHECK_EQ(tx_calls, 1);
    Dcm_ComM_FullComModeEntered(0u);
    REQ(0x3E, 0x00);
    EXPECT_RSP(0x7E, 0x00);

    /* Unknown channel: ignored. */
    Dcm_ComM_NoComModeEntered(9u);
    REQ(0x3E, 0x00);
    EXPECT_RSP(0x7E, 0x00);

    /* The application may forbid keeping the channel awake. */
    comm_active_calls = 0;
    UT_CHECK_EQ(Dcm_SetActiveDiagnostic(FALSE), E_OK);
    REQ(0x3E, 0x00);
    EXPECT_RSP(0x7E, 0x00);
    UT_CHECK_EQ(comm_active_calls, 0);
}

static void test_request_notification(void)
{
    start();
    indication_return = DCM_E_REQUEST_NOT_ACCEPTED;
    REQ(0x3E, 0x00);
    EXPECT_NO_RSP();
    UT_CHECK_EQ(indication_calls, 1);
    UT_CHECK_EQ(confirmation_calls, 0);

    indication_return = E_NOT_OK;
    indication_nrc    = DCM_E_BUSYREPEATREQUEST;
    REQ(0x3E, 0x00);
    EXPECT_RSP(0x7F, 0x3E, 0x21);
    UT_CHECK_EQ(confirmation_calls, 1);
    UT_CHECK_EQ(confirmation_sid, 0x3E);
    UT_CHECK_EQ(confirmation_status, DCM_RES_NEG_OK);

    indication_return = E_OK;
    custom_calls = 0;
    REQ(0xBA, 0x01);
    EXPECT_TX(0xFA, 0x01, 0x00);
    Dcm_TpTxConfirmation(TX_CONF, E_OK);            /* duplicate confirmation is ignored */
    Dcm_MainFunction();
    UT_CHECK_EQ(custom_calls, 2);
    UT_CHECK_EQ(custom_ops[1], DCM_POS_RESPONSE_SENT);
    UT_CHECK_EQ(confirmation_calls, 2);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
}

static void test_api_errors(void)
{
    PduLengthType available = 0u;
    PduInfoType   info = { NULL_PTR, NULL_PTR, 0u };
    Dcm_SesCtrlType level = 0u;
    Dcm_ConfigType bad = Dcm_Config;
    Std_VersionInfoType version;

    start();
    UT_CHECK_EQ(Dcm_StartOfReception(77u, NULL_PTR, 2u, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 2u, NULL_PTR), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_CopyRxData(RX_PHYS, NULL_PTR, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_CopyTxData(TX_CONF, &info, NULL_PTR, NULL_PTR), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_GetSesCtrlType(NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Dcm_GetSecurityLevel(NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Dcm_GetActiveProtocol(NULL_PTR, NULL_PTR, NULL_PTR), E_NOT_OK);
    Dcm_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 8);
    Dcm_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, DCM_MODULE_ID);
    UT_CHECK_EQ(Dcm_DemTriggerOnDTCStatus(0x123456u, 0x00u, 0x09u), E_OK);
    Dcm_TxConfirmation(0u, E_OK);

    /* Not initialised / invalid configuration. */
    Det_Init(NULL_PTR);
    Dcm_Init(NULL_PTR);
    UT_CHECK_EQ(Dcm_GetSesCtrlType(&level), E_NOT_OK);
    UT_CHECK_EQ(Dcm_StartOfReception(RX_PHYS, NULL_PTR, 2u, &available), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(Dcm_ResetToDefaultSession(), E_NOT_OK);
    Dcm_TpRxIndication(RX_PHYS, E_OK);
    Dcm_TpTxConfirmation(TX_CONF, E_OK);
    Dcm_ComM_FullComModeEntered(0u);
    Dcm_MainFunction();
    bad.NumConnections = 3u;
    Dcm_Init(&bad);
    bad = Dcm_Config;
    bad.Sessions = &cfg_sessions[1];                /* row 0 is not the default session */
    Dcm_Init(&bad);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 9);
}

int main(void)
{
    UT_RUN(test_tester_present);
    UT_RUN(test_session_control_and_s3);
    UT_RUN(test_service_verification);
    UT_RUN(test_read_data_by_identifier);
    UT_RUN(test_response_pending);
    UT_RUN(test_force_response_pending);
    UT_RUN(test_write_data_by_identifier);
    UT_RUN(test_security_access);
    UT_RUN(test_security_boot_delay);
    UT_RUN(test_ecu_reset);
    UT_RUN(test_routine_control);
    UT_RUN(test_communication_control);
    UT_RUN(test_control_dtc_setting);
    UT_RUN(test_clear_diagnostic_information);
    UT_RUN(test_read_dtc_information);
    UT_RUN(test_transport_handling);
    UT_RUN(test_second_connection);
    UT_RUN(test_communication_modes);
    UT_RUN(test_request_notification);
    UT_RUN(test_api_errors);
    return UT_RESULT();
}
