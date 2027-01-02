/**
 * @file    Nm.c
 * @brief   Generic Network Management Interface (SWS_NetworkManagementInterface).
 *
 * Pure dispatcher: services are forwarded to the bus NM of the addressed
 * channel, mode indications of the bus NMs are forwarded to the ComM and all
 * other indications to the optional callouts of the configuration.
 */
#include "Nm.h"
#include "Nm_Cfg.h"
#include "ComM_Nm.h"
#include "BswM_Nm.h"

#if (NM_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define NM_DET_REPORT(api, err)   ((void)Det_ReportError(NM_MODULE_ID, 0u, (api), (err)))
#else
#define NM_DET_REPORT(api, err)
#endif

static const Nm_ConfigType* Nm_ConfigPtr;
static boolean              Nm_Initialized = FALSE;

/* Returns the configuration of the channel with the given handle or NULL_PTR
 * (after reporting the development error).                                   */
static const Nm_ChannelConfigType* Nm_GetChannel(NetworkHandleType NetworkHandle, uint8 ApiId)
{
    const Nm_ChannelConfigType* retVal;
    boolean retDone = FALSE;

    (void)ApiId;
    if (Nm_Initialized == FALSE) {
        NM_DET_REPORT(ApiId, NM_E_UNINIT);
        retVal = NULL_PTR;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < Nm_ConfigPtr->NumChannels); i++) {
            if (Nm_ConfigPtr->Channels[i].NetworkHandle == NetworkHandle) {
                retVal = &Nm_ConfigPtr->Channels[i];
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            NM_DET_REPORT(ApiId, NM_E_INVALID_CHANNEL);
            retVal = NULL_PTR;
        }
    }

    return retVal;
}

static const Nm_CalloutConfigType* Nm_GetCallouts(void)
{
    return Nm_ConfigPtr->Callouts;
}

/* ------------------------------------------------------------------------- */
/* Services                                                                   */
/* ------------------------------------------------------------------------- */
void Nm_Init(const Nm_ConfigType* ConfigPtr)
{
    boolean retDone = FALSE;

    Nm_Initialized = FALSE;
    if ((ConfigPtr == NULL_PTR) || ((ConfigPtr->NumChannels > 0u) && (ConfigPtr->Channels == NULL_PTR))) {
        NM_DET_REPORT(NM_SID_INIT, NM_E_PARAM_POINTER);
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumChannels); i++) {
            if (ConfigPtr->Channels[i].BusNm == NULL_PTR) {
                NM_DET_REPORT(NM_SID_INIT, NM_E_PARAM_POINTER);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            Nm_ConfigPtr   = ConfigPtr;
            Nm_Initialized = TRUE;
        }
    }
}

Std_ReturnType Nm_PassiveStartUp(NetworkHandleType NetworkHandle)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_PASSIVE_START_UP);

    if ((channel == NULL_PTR) || (channel->BusNm->PassiveStartUp == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->PassiveStartUp(NetworkHandle);
    }

    return retVal;
}

Std_ReturnType Nm_NetworkRequest(NetworkHandleType NetworkHandle)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_NETWORK_REQUEST);

    if ((channel == NULL_PTR) || (channel->BusNm->NetworkRequest == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->NetworkRequest(NetworkHandle);
    }

    return retVal;
}

Std_ReturnType Nm_NetworkRelease(NetworkHandleType NetworkHandle)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_NETWORK_RELEASE);

    if ((channel == NULL_PTR) || (channel->BusNm->NetworkRelease == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->NetworkRelease(NetworkHandle);
    }

    return retVal;
}

Std_ReturnType Nm_DisableCommunication(NetworkHandleType NetworkHandle)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_DISABLE_COMMUNICATION);

    if ((channel == NULL_PTR) || (channel->BusNm->DisableCommunication == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->DisableCommunication(NetworkHandle);
    }

    return retVal;
}

Std_ReturnType Nm_EnableCommunication(NetworkHandleType NetworkHandle)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_ENABLE_COMMUNICATION);

    if ((channel == NULL_PTR) || (channel->BusNm->EnableCommunication == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->EnableCommunication(NetworkHandle);
    }

    return retVal;
}

Std_ReturnType Nm_SetUserData(NetworkHandleType NetworkHandle, const uint8* nmUserDataPtr)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_SET_USER_DATA);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (nmUserDataPtr == NULL_PTR) {
        NM_DET_REPORT(NM_SID_SET_USER_DATA, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->SetUserData == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->SetUserData(NetworkHandle, nmUserDataPtr);
    }

    return retVal;
}

Std_ReturnType Nm_GetUserData(NetworkHandleType NetworkHandle, uint8* nmUserDataPtr)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_GET_USER_DATA);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (nmUserDataPtr == NULL_PTR) {
        NM_DET_REPORT(NM_SID_GET_USER_DATA, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->GetUserData == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->GetUserData(NetworkHandle, nmUserDataPtr);
    }

    return retVal;
}

Std_ReturnType Nm_GetPduData(NetworkHandleType NetworkHandle, uint8* nmPduData)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_GET_PDU_DATA);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (nmPduData == NULL_PTR) {
        NM_DET_REPORT(NM_SID_GET_PDU_DATA, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->GetPduData == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->GetPduData(NetworkHandle, nmPduData);
    }

    return retVal;
}

Std_ReturnType Nm_RepeatMessageRequest(NetworkHandleType NetworkHandle)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_REPEAT_MESSAGE_REQUEST);

    if ((channel == NULL_PTR) || (channel->BusNm->RepeatMessageRequest == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->RepeatMessageRequest(NetworkHandle);
    }

    return retVal;
}

Std_ReturnType Nm_GetNodeIdentifier(NetworkHandleType NetworkHandle, uint8* nmNodeIdPtr)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_GET_NODE_IDENTIFIER);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (nmNodeIdPtr == NULL_PTR) {
        NM_DET_REPORT(NM_SID_GET_NODE_IDENTIFIER, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->GetNodeIdentifier == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->GetNodeIdentifier(NetworkHandle, nmNodeIdPtr);
    }

    return retVal;
}

Std_ReturnType Nm_GetLocalNodeIdentifier(NetworkHandleType NetworkHandle, uint8* nmNodeIdPtr)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(NetworkHandle, NM_SID_GET_LOCAL_NODE_IDENTIFIER);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (nmNodeIdPtr == NULL_PTR) {
        NM_DET_REPORT(NM_SID_GET_LOCAL_NODE_IDENTIFIER, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->GetLocalNodeIdentifier == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->GetLocalNodeIdentifier(NetworkHandle, nmNodeIdPtr);
    }

    return retVal;
}

Std_ReturnType Nm_CheckRemoteSleepIndication(NetworkHandleType nmNetworkHandle, boolean* nmRemoteSleepIndPtr)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(nmNetworkHandle, NM_SID_CHECK_REMOTE_SLEEP_INDICATION);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (nmRemoteSleepIndPtr == NULL_PTR) {
        NM_DET_REPORT(NM_SID_CHECK_REMOTE_SLEEP_INDICATION, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->CheckRemoteSleepIndication == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->CheckRemoteSleepIndication(nmNetworkHandle, nmRemoteSleepIndPtr);
    }

    return retVal;
}

Std_ReturnType Nm_GetState(NetworkHandleType nmNetworkHandle, Nm_StateType* nmStatePtr, Nm_ModeType* nmModePtr)
{
    Std_ReturnType retVal;
    const Nm_ChannelConfigType* channel = Nm_GetChannel(nmNetworkHandle, NM_SID_GET_STATE);

    if (channel == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if ((nmStatePtr == NULL_PTR) || (nmModePtr == NULL_PTR)) {
        NM_DET_REPORT(NM_SID_GET_STATE, NM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (channel->BusNm->GetState == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        retVal = channel->BusNm->GetState(nmNetworkHandle, nmStatePtr, nmModePtr);
    }

    return retVal;
}

void Nm_GetVersionInfo(Std_VersionInfoType* nmVerInfoPtr)
{
    if (nmVerInfoPtr == NULL_PTR) {
        NM_DET_REPORT(NM_SID_GET_VERSION_INFO, NM_E_PARAM_POINTER);
    } else {
        nmVerInfoPtr->vendorID         = NM_VENDOR_ID;
        nmVerInfoPtr->moduleID         = NM_MODULE_ID;
        nmVerInfoPtr->sw_major_version = NM_SW_MAJOR_VERSION;
        nmVerInfoPtr->sw_minor_version = NM_SW_MINOR_VERSION;
        nmVerInfoPtr->sw_patch_version = NM_SW_PATCH_VERSION;
    }
}

void Nm_MainFunction(void)
{
    /* Only the NM coordinator needs cyclic processing; it is not part of this module. */
}

/* ------------------------------------------------------------------------- */
/* Callbacks of the bus NMs                                                   */
/* ------------------------------------------------------------------------- */
void Nm_NetworkStartIndication(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_NETWORK_START_INDICATION) != NULL_PTR) {
        ComM_Nm_NetworkStartIndication(nmNetworkHandle);
    }
}

void Nm_NetworkMode(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_NETWORK_MODE) != NULL_PTR) {
        ComM_Nm_NetworkMode(nmNetworkHandle);                      /* SWS_Nm_00158 */
    }
}

void Nm_BusSleepMode(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_BUS_SLEEP_MODE) != NULL_PTR) {
        ComM_Nm_BusSleepMode(nmNetworkHandle);                     /* SWS_Nm_00163 */
    }
}

void Nm_PrepareBusSleepMode(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_PREPARE_BUS_SLEEP_MODE) != NULL_PTR) {
        ComM_Nm_PrepareBusSleepMode(nmNetworkHandle);
    }
}

void Nm_RemoteSleepIndication(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_REMOTE_SLEEP_INDICATION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->RemoteSleepIndication != NULL_PTR)) {
            callouts->RemoteSleepIndication(nmNetworkHandle);
        }
    }
}

void Nm_RemoteSleepCancellation(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_REMOTE_SLEEP_CANCELLATION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->RemoteSleepCancellation != NULL_PTR)) {
            callouts->RemoteSleepCancellation(nmNetworkHandle);
        }
    }
}

void Nm_SynchronizationPoint(NetworkHandleType nmNetworkHandle)
{
    /* Used by the NM coordinator only. */
    (void)Nm_GetChannel(nmNetworkHandle, NM_SID_SYNCHRONIZATION_POINT);
}

void Nm_PduRxIndication(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_PDU_RX_INDICATION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->PduRxIndication != NULL_PTR)) {
            callouts->PduRxIndication(nmNetworkHandle);
        }
    }
}

void Nm_StateChangeNotification(NetworkHandleType nmNetworkHandle, Nm_StateType nmPreviousState,
                                Nm_StateType nmCurrentState)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_STATE_CHANGE_NOTIFICATION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->StateChangeNotification != NULL_PTR)) {
            callouts->StateChangeNotification(nmNetworkHandle, nmPreviousState, nmCurrentState);
        }
    }
}

void Nm_RepeatMessageIndication(NetworkHandleType nmNetworkHandle, boolean pnLearningBitSet)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_REPEAT_MESSAGE_INDICATION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->RepeatMessageIndication != NULL_PTR)) {
            callouts->RepeatMessageIndication(nmNetworkHandle, pnLearningBitSet);
        }
    }
}

void Nm_TxTimeoutException(NetworkHandleType nmNetworkHandle)
{
    if (Nm_GetChannel(nmNetworkHandle, NM_SID_TX_TIMEOUT_EXCEPTION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->TxTimeoutException != NULL_PTR)) {
            callouts->TxTimeoutException(nmNetworkHandle);
        }
    }
}

void Nm_CarWakeUpIndication(NetworkHandleType nmChannelHandle)
{
    if (Nm_GetChannel(nmChannelHandle, NM_SID_CAR_WAKE_UP_INDICATION) != NULL_PTR) {
        const Nm_CalloutConfigType* callouts = Nm_GetCallouts();

        if ((callouts != NULL_PTR) && (callouts->CarWakeUpIndication != NULL_PTR)) {
            callouts->CarWakeUpIndication(nmChannelHandle);        /* SWS_Nm_00252 */
        } else {
            BswM_Nm_CarWakeUpIndication(nmChannelHandle);          /* SWS_Nm_00285 */
        }
    }
}
