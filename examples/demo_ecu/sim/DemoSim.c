/**
 * @file    DemoSim.c
 * @brief   Simulation harness of the demo ECU: virtual time, CAN node, UDS
 *          tester and application core.
 */
#include <string.h>

#include "DemoSim.h"
#include "DemoEcu_Integration.h"

#include "EcuM.h"
#include "Os.h"
#include "DemoSim_Port.h"
#include "Can_Hw_Sim.h"
#include "Fls_Hw_Sim.h"
#include "Mcu_Hw_Sim.h"
#include "ShmChannel.h"
#include "E2E.h"
#include "Can.h"

#include "CanIf_Cfg.h"
#include "CddShm_Cfg.h"
#include "E2EXf_Cfg.h"
#include "SomeIpXf_Cfg.h"

#define SIM_CAN_CHANNEL             0u
#define SIM_PAD                     0xCCu
#define SIM_TORQUE_PERIOD_MS        20u
#define SIM_BODY_PERIOD_MS          100u
#define SIM_KEY_MASK                0xA5C3F00Fu
#define SIM_FC_TIMEOUT_MS           200u
#define SIM_CF_TIMEOUT_MS           200u
#define SIM_REQUEST_GAP_MS          20u     /* time a tester leaves between response and next request */

/* ---- CAN observation ---- */
#define SIM_NUM_CAN_IDS             4u
typedef struct {
    Can_IdType id;
    uint32     count;
    uint8      length;
    uint8      data[8];
} Sim_CanStat;
static Sim_CanStat Sim_CanStats[SIM_NUM_CAN_IDS];

/* ---- diagnostic response frames ---- */
#define SIM_DIAG_QUEUE              64u
static uint8 Sim_DiagQueue[SIM_DIAG_QUEUE][8];
static uint8 Sim_DiagHead;
static uint8 Sim_DiagCount;

/* ---- shared memory peer ---- */
#define SIM_NUM_WIRE_IDS            3u
typedef struct {
    uint16 wireId;
    uint32 count;
    uint16 length;
    uint8  data[128];
} Sim_ShmStat;
static Sim_ShmStat     Sim_ShmStats[SIM_NUM_WIRE_IDS];
static ShmChannel_Type Sim_Peer;
static boolean         Sim_PeerAttached;

/* ---- stimulus ---- */
static uint32  Sim_Now;
static boolean Sim_TorqueActive;
static sint16  Sim_Torque;
static boolean Sim_TorqueEnable;
static uint32  Sim_TorqueCorrupt;
static boolean Sim_BodyActive;
static uint8   Sim_Ignition;
static sint8   Sim_Ambient;

/* ---- E2E on the partner side ---- */
static E2E_P05ProtectStateType Sim_P05_TorqueState;
static E2E_P04ProtectStateType Sim_P04_CommandState;
static uint16                  Sim_SetLimitSession;

/* ------------------------------------------------------------------------- */
/* CAN side                                                                   */
/* ------------------------------------------------------------------------- */

static void Sim_OnCanTx(uint8 HwChannel, const Can_HwFrameType* Frame)
{
    Can_IdType id = Frame->id & CAN_ID_EXTENDED_MASK;
    uint8      i;

    (void)HwChannel;
    for (i = 0u; i < SIM_NUM_CAN_IDS; i++) {
        if (Sim_CanStats[i].id == id) {
            Sim_CanStats[i].count++;
            Sim_CanStats[i].length = (Frame->length > 8u) ? 8u : Frame->length;
            (void)memcpy(Sim_CanStats[i].data, Frame->data, Sim_CanStats[i].length);
        }
    }
    if ((id == CANIF_CANID_DIAG_RESPONSE) && (Sim_DiagCount < SIM_DIAG_QUEUE)) {
        uint8 slot = (uint8)((Sim_DiagHead + Sim_DiagCount) % SIM_DIAG_QUEUE);

        (void)memset(Sim_DiagQueue[slot], 0, 8u);
        (void)memcpy(Sim_DiagQueue[slot], Frame->data, (Frame->length > 8u) ? 8u : Frame->length);
        Sim_DiagCount++;
    }
}

static boolean Sim_DiagPop(uint8* frame)
{
    boolean retVal;

    if (Sim_DiagCount == 0u) {
        retVal = FALSE;
    } else {
        (void)memcpy(frame, Sim_DiagQueue[Sim_DiagHead], 8u);
        Sim_DiagHead = (uint8)((Sim_DiagHead + 1u) % SIM_DIAG_QUEUE);
        Sim_DiagCount--;
        retVal = TRUE;
    }

    return retVal;
}

static void Sim_SendTorqueRequest(void)
{
    static const E2E_P05ConfigType Sim_P05_TorqueRequest = { 0u, 64u, E2EXF_DATAID_TorqueRequest, 2u };
    uint8 frame[8];

    frame[0] = 0u;                                  /* CRC, filled by E2E_P05Protect */
    frame[1] = 0u;
    frame[2] = 0u;                                  /* counter                       */
    frame[3] = (uint8)((uint16)Sim_Torque & 0xFFu);
    frame[4] = (uint8)((uint16)Sim_Torque >> 8);
    frame[5] = 1u;                                  /* mode                          */
    frame[6] = (uint8)((Sim_TorqueEnable == TRUE) ? 0x01u : 0x00u);
    frame[7] = 0xFFu;
    (void)E2E_P05Protect(&Sim_P05_TorqueRequest, &Sim_P05_TorqueState, frame, 8u);
    if (Sim_TorqueCorrupt > 0u) {
        Sim_TorqueCorrupt--;
        frame[3] ^= 0x10u;                          /* bit error on the bus */
    }
    (void)CanSim_InjectRx(SIM_CAN_CHANNEL, CANIF_CANID_TORQUE_REQUEST, frame, 8u);
}

static void Sim_SendBodyStatus(void)
{
    uint8 frame[4];

    frame[0] = Sim_Ignition;
    frame[1] = (uint8)Sim_Ambient;
    frame[2] = 0u;
    frame[3] = 0u;
    (void)CanSim_InjectRx(SIM_CAN_CHANNEL, CANIF_CANID_BODY_STATUS, frame, 4u);
}

/* ------------------------------------------------------------------------- */
/* Shared memory side                                                         */
/* ------------------------------------------------------------------------- */

static void Sim_PollShm(void)
{
    boolean retDone = FALSE;
    uint8  buffer[128];
    uint16 wireId = 0u;
    uint16 length = 0u;

    if (Sim_PeerAttached == FALSE) {
        /* The ECU formats the region during its start-up. */
        if ((DemoEcu_IsRunning() == FALSE) ||
            (ShmChannel_Attach(&Sim_Peer, CddShm_SharedRegion, CDDSHM_REGION_SIZE, 1u) != SHMCHANNEL_OK)) {
            retDone = TRUE;
        } else {
            Sim_PeerAttached = TRUE;
        }
    }
    if (retDone == FALSE) {
        uint8 i;

        while (ShmChannel_Receive(&Sim_Peer, &wireId, buffer, sizeof(buffer), &length) == SHMCHANNEL_OK) {
            for (i = 0u; i < SIM_NUM_WIRE_IDS; i++) {
                if (Sim_ShmStats[i].wireId == wireId) {
                    Sim_ShmStats[i].count++;
                    Sim_ShmStats[i].length = length;
                    (void)memcpy(Sim_ShmStats[i].data, buffer, length);
                }
            }
        }
    }
}

static Sim_ShmStat* Sim_FindShm(uint16 wireId)
{
    Sim_ShmStat* retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < SIM_NUM_WIRE_IDS); i++) {
        if (Sim_ShmStats[i].wireId == wireId) {
            retVal = &Sim_ShmStats[i];
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Power and time                                                             */
/* ------------------------------------------------------------------------- */

/* A real power cycle clears the RAM.  In the simulation the static data of the
 * BSW survives, so the one module that refuses a second initialisation (the
 * CAN driver, as its specification demands) is taken back to its power-on
 * state through its own API.  Reports this causes on the very first start are
 * discarded by Det_Init during the start-up that follows.                    */
static void Sim_PowerOff(void)
{
    (void)Can_SetControllerMode(SIM_CAN_CHANNEL, CAN_CS_STOPPED);
    Can_MainFunction_Mode();
    Can_DeInit();
}

void DemoSim_PowerOn(boolean eraseFlash)
{
    static const Can_IdType canIds[SIM_NUM_CAN_IDS] = {
        CANIF_CANID_VEHICLE_DYNAMICS, CANIF_CANID_WHEEL_SPEEDS, CANIF_CANID_DIAG_RESPONSE, CANIF_CANID_NM_OWN
    };
    static const uint16 wireIds[SIM_NUM_WIRE_IDS] = {
        CDDSHM_WIRE_ID_VEHICLE_STATUS, CDDSHM_WIRE_ID_SET_LIMIT_RESPONSE, CDDSHM_WIRE_ID_BODY_STATUS
    };
    uint8 i;

    /* hardware */
    Sim_PowerOff();
    CanSim_Reset();
    CanSim_SetTxCallback(Sim_OnCanTx);
    DemoSim_Port_PowerOn();
    McuSim_Reset();
    if (eraseFlash == TRUE) {
        Fls_Hw_Sim_Reset();
    } else {
        Fls_Hw_Sim_PowerOn();
    }

    /* harness */
    (void)memset(Sim_CanStats, 0, sizeof(Sim_CanStats));
    (void)memset(Sim_ShmStats, 0, sizeof(Sim_ShmStats));
    for (i = 0u; i < SIM_NUM_CAN_IDS; i++) {
        Sim_CanStats[i].id = canIds[i];
    }
    for (i = 0u; i < SIM_NUM_WIRE_IDS; i++) {
        Sim_ShmStats[i].wireId = wireIds[i];
    }
    Sim_DiagHead      = 0u;
    Sim_DiagCount     = 0u;
    Sim_PeerAttached  = FALSE;
    Sim_Now           = 0u;
    Sim_TorqueActive  = FALSE;
    Sim_TorqueCorrupt = 0u;
    Sim_BodyActive    = FALSE;
    Sim_SetLimitSession = 0u;
    (void)E2E_P05ProtectInit(&Sim_P05_TorqueState);
    (void)E2E_P04ProtectInit(&Sim_P04_CommandState);

    EcuM_Init();        /* returns on the ports used with the harness; the loop below drives the OS */
}

void DemoSim_Run(uint32 milliseconds)
{
    uint32 i;

    for (i = 0u; i < milliseconds; i++) {
        if ((Sim_TorqueActive == TRUE) && ((Sim_Now % SIM_TORQUE_PERIOD_MS) == 0u)) {
            Sim_SendTorqueRequest();
        }
        if ((Sim_BodyActive == TRUE) && ((Sim_Now % SIM_BODY_PERIOD_MS) == 0u)) {
            Sim_SendBodyStatus();
        }
        if (Os_IsShutdown() == FALSE) {
            DemoSim_Port_WaitTick();
            Os_RunUntilIdle();
        }
        Sim_PollShm();
        CanSim_ClearCaptured();
        Sim_Now++;
    }
}

boolean DemoSim_RunUntilStarted(uint32 timeoutMs)
{
    uint32 elapsed = 0u;

    while ((DemoEcu_IsRunning() == FALSE) && (elapsed < timeoutMs)) {
        DemoSim_Run(1u);
        elapsed++;
    }
    return DemoEcu_IsRunning();
}

uint32 DemoSim_Now(void)
{
    return Sim_Now;
}

/* ------------------------------------------------------------------------- */
/* CAN node API                                                               */
/* ------------------------------------------------------------------------- */

void DemoSim_SetTorqueRequest(boolean active, sint16 torque, boolean enable)
{
    Sim_TorqueActive = active;
    Sim_Torque       = torque;
    Sim_TorqueEnable = enable;
}

void DemoSim_CorruptTorqueRequests(uint32 count)
{
    Sim_TorqueCorrupt = count;
}

void DemoSim_SetBodyStatus(boolean active, uint8 ignitionState, sint8 ambientTemp)
{
    Sim_BodyActive = active;
    Sim_Ignition   = ignitionState;
    Sim_Ambient    = ambientTemp;
}

uint32 DemoSim_CanTxCount(Can_IdType id)
{
    uint32 retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < SIM_NUM_CAN_IDS); i++) {
        if (Sim_CanStats[i].id == id) {
            retVal = Sim_CanStats[i].count;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = 0u;
    }

    return retVal;
}

boolean DemoSim_CanLastTx(Can_IdType id, uint8* data, uint8* length)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < SIM_NUM_CAN_IDS); i++) {
        if ((Sim_CanStats[i].id == id) && (Sim_CanStats[i].count > 0u)) {
            (void)memcpy(data, Sim_CanStats[i].data, Sim_CanStats[i].length);
            *length = Sim_CanStats[i].length;
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* UDS tester: ISO 15765-2 client                                             */
/* ------------------------------------------------------------------------- */

static void Sim_TpSend(Can_IdType id, const uint8* payload, uint8 length)
{
    uint8 frame[8];

    (void)memset(frame, SIM_PAD, sizeof(frame));
    (void)memcpy(frame, payload, length);
    (void)CanSim_InjectRx(SIM_CAN_CHANNEL, id, frame, 8u);
}

/* Waits for the next frame from the ECU on the diagnostic response identifier. */
static boolean Sim_TpWait(uint8* frame, uint32 timeoutMs)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint32 elapsed;

    for (elapsed = 0u; (retDone == FALSE) && (elapsed <= timeoutMs); elapsed++) {
        if (Sim_DiagPop(frame) == TRUE) {
            retVal = TRUE;
            retDone = TRUE;
        } else {
            DemoSim_Run(1u);
        }
    }
    if (retDone == FALSE) {
        retVal = Sim_DiagPop(frame);
    }

    return retVal;
}

static boolean Sim_TpSendRequest(Can_IdType id, const uint8* request, uint16 length)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8  frame[8];

    if (length <= 7u) {
        frame[0] = (uint8)length;                               /* single frame */
        (void)memcpy(&frame[1], request, length);
        Sim_TpSend(id, frame, (uint8)(length + 1u));
        retVal = TRUE;
    } else {
        uint16 sent;

        frame[0] = (uint8)(0x10u | ((length >> 8) & 0x0Fu));         /* first frame */
        frame[1] = (uint8)length;
        (void)memcpy(&frame[2], request, 6u);
        Sim_TpSend(id, frame, 8u);
        sent = 6u;

        if ((Sim_TpWait(frame, SIM_FC_TIMEOUT_MS) == FALSE) || (frame[0] != 0x30u)) {
            retVal = FALSE;                                           /* no flow control "continue to send" */
        } else {
            uint8 sn = 1u;
            uint8 blockSize;
            uint8 inBlock = 0u;

            blockSize = frame[1];
            while ((retDone == FALSE) && (sent < length)) {
                uint16 rest  = (uint16)(length - sent);
                uint8  chunk = (uint8)((rest > 7u) ? 7u : rest);

                frame[0] = (uint8)(0x20u | (sn & 0x0Fu));                /* consecutive frame */
                (void)memcpy(&frame[1], &request[sent], chunk);
                Sim_TpSend(id, frame, (uint8)(chunk + 1u));
                DemoSim_Run(1u);
                sent = (uint16)(sent + chunk);
                sn++;
                inBlock++;
                if ((blockSize != 0u) && (inBlock == blockSize) && (sent < length)) {
                    inBlock = 0u;
                    if ((Sim_TpWait(frame, SIM_FC_TIMEOUT_MS) == FALSE) || (frame[0] != 0x30u)) {
                        retVal = FALSE;
                        retDone = TRUE;
                    }
                }
            }
            if (retDone == FALSE) {
                retVal = TRUE;
            }
        }
    }

    return retVal;
}

/* Receives one complete response message; returns its length, 0 on timeout, -1 on protocol error. */
static sint32 Sim_TpReceive(uint8* response, uint16 responseSize, uint32 timeoutMs)
{
    sint32 retVal;
    boolean retDone = FALSE;
    static const uint8 flowControl[3] = { 0x30u, 0x00u, 0x00u };
    uint8  frame[8];
    uint16 total;
    uint16 received;
    uint8  sn = 1u;

    if (Sim_TpWait(frame, timeoutMs) == FALSE) {
        retVal = 0;
    } else if ((frame[0] & 0xF0u) == 0x00u) {
        /* single frame */
        total = (uint16)(frame[0] & 0x0Fu);
        if ((total == 0u) || (total > 7u) || (total > responseSize)) {
            retVal = -1;
        } else {
            (void)memcpy(response, &frame[1], total);
            retVal = (sint32)total;
        }
    } else if ((frame[0] & 0xF0u) != 0x10u) {
        retVal = -1;
    } else {
        total = (uint16)((((uint16)frame[0] & 0x0Fu) << 8) | frame[1]);
        if ((total < 8u) || (total > responseSize)) {
            retVal = -1;
        } else {
            (void)memcpy(response, &frame[2], 6u);
            received = 6u;
            Sim_TpSend(CANIF_CANID_DIAG_REQUEST_PHYS, flowControl, 3u);
            while ((retDone == FALSE) && (received < total)) {
                uint16 rest  = (uint16)(total - received);
                uint8  chunk = (uint8)((rest > 7u) ? 7u : rest);

                if ((Sim_TpWait(frame, SIM_CF_TIMEOUT_MS) == FALSE) || (frame[0] != (uint8)(0x20u | (sn & 0x0Fu)))) {
                    retVal = -1;
                    retDone = TRUE;
                } else {
                    (void)memcpy(&response[received], &frame[1], chunk);
                    received = (uint16)(received + chunk);
                    sn++;
                }
            }
            if (retDone == FALSE) {
                retVal = (sint32)total;
            }
        }
    }

    return retVal;
}

sint32 DemoSim_Uds(boolean functional, const uint8* request, uint16 requestLength, uint8* response,
                   uint16 responseSize, uint32 timeoutMs)
{
    sint32 retVal;
    boolean retDone = FALSE;
    Can_IdType id = (functional == TRUE) ? (Can_IdType)CANIF_CANID_DIAG_REQUEST_FUNC
                                            : (Can_IdType)CANIF_CANID_DIAG_REQUEST_PHYS;

    Sim_DiagHead  = 0u;
    Sim_DiagCount = 0u;
    if (Sim_TpSendRequest(id, request, requestLength) == FALSE) {
        retVal = -1;
    } else {
        while (retDone == FALSE) {
            sint32 length;

            length = Sim_TpReceive(response, responseSize, timeoutMs);
            /* 0x7F <SID> 0x78: response pending, the final response follows */
            if ((length == 3) && (response[0] == 0x7Fu) && (response[2] == 0x78u)) {
                continue;
            }
            /* The ECU still has to process the confirmation of its last frame. */
            DemoSim_Run(SIM_REQUEST_GAP_MS);
            retVal = length;
            retDone = TRUE;
        }
    }

    return retVal;
}

void DemoSim_ComputeKey(const uint8* seed, uint8* key)
{
    uint32 value = (((uint32)seed[0] << 24) | ((uint32)seed[1] << 16) | ((uint32)seed[2] << 8) | seed[3]) ^
                   SIM_KEY_MASK;

    key[0] = (uint8)(value >> 24);
    key[1] = (uint8)(value >> 16);
    key[2] = (uint8)(value >> 8);
    key[3] = (uint8)value;
}

/* ------------------------------------------------------------------------- */
/* Application core API                                                       */
/* ------------------------------------------------------------------------- */

uint32 DemoSim_ShmRxCount(uint16 wireId)
{
    const Sim_ShmStat* stat = Sim_FindShm(wireId);

    return (stat != NULL_PTR) ? stat->count : 0u;
}

boolean DemoSim_ShmLastRx(uint16 wireId, uint8* data, uint16* length)
{
    boolean retVal;
    const Sim_ShmStat* stat = Sim_FindShm(wireId);

    if ((stat == NULL_PTR) || (stat->count == 0u)) {
        retVal = FALSE;
    } else {
        (void)memcpy(data, stat->data, stat->length);
        *length = stat->length;
        retVal = TRUE;
    }

    return retVal;
}

static uint16 Sim_Get16(const uint8* p) { return (uint16)(((uint16)p[0] << 8) | p[1]); }
static uint32 Sim_Get32(const uint8* p)
{
    return ((uint32)p[0] << 24) | ((uint32)p[1] << 16) | ((uint32)p[2] << 8) | p[3];
}

boolean DemoSim_GetVehicleStatus(VehicleStatus_T* status)
{
    static const E2E_P04ConfigType Sim_P04_VehicleStatus = { E2EXF_DATAID_VehicleStatus, 64u, 160u, 1024u, 0xFFFFu };
    boolean retVal;
    const Sim_ShmStat*    stat = Sim_FindShm(CDDSHM_WIRE_ID_VEHICLE_STATUS);
    E2E_P04CheckStateType check;
    const uint8*          payload;

    /* [0..7] SOME/IP header, [8..19] E2E profile 4 header, [20..] payload */
    if ((stat == NULL_PTR) || (stat->count == 0u) || (stat->length < (20u + 12u + 4u))) {
        retVal = FALSE;
    } else {
        uint32 arrayBytes;
        uint8 i;

        /* A fresh check state accepts any counter: only CRC, length and data ID are verified here. */
        (void)E2E_P04CheckInit(&check);
        if ((E2E_P04Check(&Sim_P04_VehicleStatus, &check, stat->data, stat->length) != E2E_E_OK) ||
            (check.Status == E2E_P04STATUS_ERROR)) {
            retVal = FALSE;
        } else if ((stat->data[4] != 0x01u) || (stat->data[5] != SOMEIPXF_INTERFACE_VERSION) ||
            (stat->data[6] != SOMEIPXF_MESSAGE_TYPE_NOTIFICATION) || (stat->data[7] != 0x00u)) {
            retVal = FALSE;
        } else {
            payload = &stat->data[20];
            status->Timestamp          = Sim_Get32(&payload[0]);
            status->VehicleSpeed       = Sim_Get16(&payload[4]);
            status->AppliedTorque      = (sint16)Sim_Get16(&payload[6]);
            status->TorqueLimit        = Sim_Get16(&payload[8]);
            status->TorqueRequestState = payload[10];
            status->TorqueEnabled      = (boolean)(payload[11] != 0u);
            arrayBytes                 = Sim_Get32(&payload[12]);          /* length field of the variable size array */
            if ((arrayBytes > 8u) || ((arrayBytes % 2u) != 0u) || (stat->length < (36u + arrayBytes))) {
                retVal = FALSE;
            } else {
                status->Samples.Size = (uint8)(arrayBytes / 2u);
                for (i = 0u; i < status->Samples.Size; i++) {
                    status->Samples.Values[i] = Sim_Get16(&payload[16u + (2u * i)]);
                }
                retVal = TRUE;
            }
        }
    }

    return retVal;
}

boolean DemoSim_SendDriverCommand(uint8 command, uint16 parameter, boolean corrupt)
{
    static const E2E_P04ConfigType Sim_P04_DriverCommand = { E2EXF_DATAID_DriverCommand, 64u, 160u, 1024u, 2u };
    boolean retVal;
    uint8 message[23];

    if (Sim_PeerAttached == FALSE) {
        retVal = FALSE;
    } else {
        /* SOME/IP header: request ID 0, protocol 1, interface version, NOTIFICATION, return code 0 */
        (void)memset(message, 0, sizeof(message));
        message[4] = 0x01u;
        message[5] = SOMEIPXF_INTERFACE_VERSION;
        message[6] = SOMEIPXF_MESSAGE_TYPE_NOTIFICATION;
        /* [8..19] E2E header, then the payload: Command (uint8), Parameter (uint16, big endian) */
        message[20] = command;
        message[21] = (uint8)(parameter >> 8);
        message[22] = (uint8)parameter;
        (void)E2E_P04Protect(&Sim_P04_DriverCommand, &Sim_P04_CommandState, message, sizeof(message));
        if (corrupt == TRUE) {
            message[22] ^= 0x01u;
        }
        retVal = (boolean)(ShmChannel_Send(&Sim_Peer, CDDSHM_WIRE_ID_DRIVER_COMMAND, message, sizeof(message)) == SHMCHANNEL_OK);
    }

    return retVal;
}

boolean DemoSim_CallSetTorqueLimit(uint16 limit, uint16* applied, uint8* returnCode)
{
    boolean retVal;
    const Sim_ShmStat* stat = Sim_FindShm(CDDSHM_WIRE_ID_SET_LIMIT_RESPONSE);

    if ((Sim_PeerAttached == FALSE) || (stat == NULL_PTR)) {
        retVal = FALSE;
    } else {
        uint8 request[10];
        uint32 before;

        Sim_SetLimitSession++;
        request[0] = 0x00u;                             /* client ID */
        request[1] = 0x42u;
        request[2] = (uint8)(Sim_SetLimitSession >> 8); /* session ID */
        request[3] = (uint8)Sim_SetLimitSession;
        request[4] = 0x01u;
        request[5] = SOMEIPXF_INTERFACE_VERSION;
        request[6] = SOMEIPXF_MESSAGE_TYPE_REQUEST;
        request[7] = 0x00u;
        request[8] = (uint8)(limit >> 8);
        request[9] = (uint8)limit;

        before = stat->count;
        if (ShmChannel_Send(&Sim_Peer, CDDSHM_WIRE_ID_SET_LIMIT_REQUEST, request, sizeof(request)) != SHMCHANNEL_OK) {
            retVal = FALSE;
        } else {
            uint32 waited;

            for (waited = 0u; (waited < 50u) && (stat->count == before); waited++) {
                DemoSim_Run(1u);
            }
            /* The response must carry the request ID of this call. */
            if ((stat->count == before) || (stat->length < 8u) || (memcmp(stat->data, request, 4u) != 0) ||
                (stat->data[6] != SOMEIPXF_MESSAGE_TYPE_RESPONSE)) {
                retVal = FALSE;
            } else {
                *returnCode = stat->data[7];
                *applied    = (stat->length >= 10u) ? Sim_Get16(&stat->data[8]) : 0u;
                retVal = TRUE;
            }
        }
    }

    return retVal;
}
