/**
 * @file    CanTp.c
 * @brief   CAN Transport Layer (SWS_CANTransportLayer, ISO 15765-2).
 *
 * Every N-SDU has its own small state machine.  Frames are transmitted only
 * from CanTp_MainFunction(); CanTp_RxIndication() and CanTp_TxConfirmation()
 * may run in interrupt context and only advance the state machines and talk
 * to the upper layer.  A state is always changed inside the exclusive area
 * and *before* a lower or upper layer is called, so a confirmation or a new
 * frame that arrives while that call is still running finds a consistent
 * connection.
 */
#include <string.h>

#include "CanTp.h"
#include "CanTp_Cfg.h"
#include "CanIf.h"
#include "PduR_CanTp.h"
#include "Det.h"
#include "SchM_CanTp.h"

#if (CANTP_DEV_ERROR_DETECT == STD_ON)
#define CANTP_DET_REPORT(api, err)    ((void)Det_ReportError(CANTP_MODULE_ID, 0u, (api), (err)))
#else
#define CANTP_DET_REPORT(api, err)
#endif
#define CANTP_RUNTIME_ERROR(api, err) ((void)Det_ReportRuntimeError(CANTP_MODULE_ID, 0u, (api), (err)))

#define CANTP_ENTER()                 SchM_Enter_CanTp_CANTP_EXCLUSIVE_AREA_0()
#define CANTP_EXIT()                  SchM_Exit_CanTp_CANTP_EXCLUSIVE_AREA_0()

/* N_PCI types (high nibble of the PCI byte) */
#define CANTP_PCI_SF                  0x0u
#define CANTP_PCI_FF                  0x1u
#define CANTP_PCI_CF                  0x2u
#define CANTP_PCI_FC                  0x3u

/* Flow status */
#define CANTP_FS_CTS                  0x0u
#define CANTP_FS_WAIT                 0x1u
#define CANTP_FS_OVFLW                0x2u

#define CANTP_CLASSIC_DL              8u
#define CANTP_MAX_DL                  64u
#define CANTP_FF_DL_12BIT_MAX         4095u
#define CANTP_FC_LENGTH               3u

/* A timeout of 0 ticks cannot be supervised: use the shortest possible one. */
#define CANTP_TICKS(t)                (((t) == 0u) ? (uint16)1u : (uint16)(t))

typedef enum {
    CANTP_RX_IDLE = 0,
    CANTP_RX_PROCESSING,        /* a frame of the connection is being handled      */
    CANTP_RX_WAIT_BUFFER,       /* upper layer has no room for the next block      */
    CANTP_RX_SEND_FC,           /* flow control frame to be sent by the main function */
    CANTP_RX_WAIT_FC_CONF,      /* flow control frame sent, N_Ar running           */
    CANTP_RX_WAIT_CF            /* consecutive frame expected, N_Cr running        */
} CanTp_RxStateType;

typedef enum {
    CANTP_TX_IDLE = 0,
    CANTP_TX_WAIT_SEND,         /* next frame to be sent by the main function      */
    CANTP_TX_SENDING,           /* frame is being built                            */
    CANTP_TX_WAIT_CONF,         /* frame sent, N_As running                        */
    CANTP_TX_WAIT_FC            /* flow control expected, N_Bs running             */
} CanTp_TxStateType;

typedef struct {
    CanTp_RxStateType State;
    uint8             FcStatus;         /* flow status to send / waiting for confirmation */
    uint8             ExpectedSn;
    uint8             BlockCounter;     /* consecutive frames left in the block (BS > 0)  */
    uint8             WftCounter;
    uint8             RxDl;             /* frame length of the connection (from the FF)   */
    uint16            Timer;
    PduLengthType     Remaining;        /* bytes still to be received                     */
    PduLengthType     BufferSize;       /* room reported by the upper layer               */
    /* Parameters announced in the flow control frames (CanTp_ChangeParameter). */
    uint8             BlockSize;
    uint8             STmin;
} CanTp_RxConnectionType;

typedef struct {
    CanTp_TxStateType State;
    uint8             Frame;            /* N_PCI type of the frame to send / in flight    */
    uint8             Sn;
    uint8             BlockSize;        /* BS of the last flow control frame              */
    uint8             BlockCounter;     /* consecutive frames left before the next FC     */
    boolean           EarlyFc;          /* FC overtook the confirmation of our frame      */
    uint8             EarlyFs;
    uint8             EarlyBs;
    uint8             EarlyStmin;
    uint16            StminTicks;       /* separation time requested by the receiver      */
    uint16            StminTimer;
    uint16            Timer;
    PduLengthType     Total;
    PduLengthType     Remaining;        /* bytes not yet handed to the CAN Interface      */
} CanTp_TxConnectionType;

static const CanTp_ConfigType* CanTp_ConfigPtr;     /* NULL_PTR = CANTP_OFF */
static CanTp_RxConnectionType  CanTp_Rx[CANTP_MAX_RX_NSDUS];
static CanTp_TxConnectionType  CanTp_Tx[CANTP_MAX_TX_NSDUS];

/* ------------------------------------------------------------------------- */
/* Local helpers                                                              */
/* ------------------------------------------------------------------------- */

static uint8 CanTp_AddressLength(CanTp_AddressingFormatType Format)
{
    return (Format == CANTP_STANDARD) ? (uint8)0u : (uint8)1u;
}

/* Smallest valid CAN FD frame length that holds @p length bytes. */
static uint8 CanTp_FdRoundUp(uint8 length)
{
    uint8 retVal;
    boolean retDone = FALSE;
    static const uint8 steps[] = { 12u, 16u, 20u, 24u, 32u, 48u, 64u };

    if (length <= CANTP_CLASSIC_DL) {
        retVal = length;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < (uint8)sizeof(steps)); i++) {
            if (length <= steps[i]) {
                retVal = steps[i];
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = CANTP_MAX_DL;
        }
    }

    return retVal;
}

/* Largest valid frame length below @p length (for a CAN FD length > 8). */
static uint8 CanTp_FdStepBelow(uint8 length)
{
    static const uint8 steps[] = { 8u, 12u, 16u, 20u, 24u, 32u, 48u };
    uint8 below = CANTP_CLASSIC_DL;
    uint8 i;

    for (i = 0u; i < (uint8)sizeof(steps); i++) {
        if (steps[i] < length) {
            below = steps[i];
        }
    }
    return below;
}

static boolean CanTp_IsValidDl(uint8 length)
{
    return (boolean)((length >= CANTP_CLASSIC_DL) && (CanTp_FdRoundUp(length) == length));
}

static boolean CanTp_IsValidStmin(uint16 value)
{
    return (boolean)((value <= 0x7Fu) || ((value >= 0xF1u) && (value <= 0xF9u)));
}

/* Converts an STmin byte into main-function calls to wait after a confirmation. */
static uint16 CanTp_StminToTicks(uint8 stmin)
{
    uint16 retVal;
    uint32 micros;
    uint32 period = CanTp_ConfigPtr->MainFunctionPeriodUs;

    if (stmin <= 0x7Fu) {
        micros = (uint32)stmin * 1000u;
    } else if ((stmin >= 0xF1u) && (stmin <= 0xF9u)) {
        micros = ((uint32)stmin - 0xF0u) * 100u;
    } else {
        micros = 127000u;               /* reserved values: longest separation time */
    }
    if (micros == 0u) {
        retVal = 0u;
    } else {
        uint32 ticks;

        if (period == 0u) {
            period = 1000u;
        }
        /* One extra call: the confirmation may arrive just before a main function. */
        ticks = ((micros + period - 1u) / period) + 1u;
        retVal = (ticks > 0xFFFFu) ? (uint16)0xFFFFu : (uint16)ticks;
    }

    return retVal;
}

/* Payload of a single frame with the given frame length. */
static uint8 CanTp_SfCapacity(uint8 dl, uint8 ae)
{
    return (dl <= CANTP_CLASSIC_DL) ? (uint8)(7u - ae) : (uint8)(dl - 2u - ae);
}

static boolean CanTp_IsHalfDuplex(uint8 Channel)
{
    return (boolean)((CanTp_ConfigPtr->ChannelModes != NULL_PTR) && (Channel < CanTp_ConfigPtr->ChannelCount) &&
                     (CanTp_ConfigPtr->ChannelModes[Channel] == CANTP_MODE_HALF_DUPLEX));
}

static boolean CanTp_ChannelHasActiveTx(uint8 Channel)
{
    boolean retVal;
    boolean retDone = FALSE;
    PduIdType i;

    for (i = 0u; (retDone == FALSE) && (i < CanTp_ConfigPtr->TxNSduCount); i++) {
        if ((CanTp_ConfigPtr->TxNSdus[i].Channel == Channel) && (CanTp_Tx[i].State != CANTP_TX_IDLE)) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

static boolean CanTp_ChannelHasActiveRx(uint8 Channel)
{
    boolean retVal;
    boolean retDone = FALSE;
    PduIdType i;

    for (i = 0u; (retDone == FALSE) && (i < CanTp_ConfigPtr->RxNSduCount); i++) {
        if ((CanTp_ConfigPtr->RxNSdus[i].Channel == Channel) && (CanTp_Rx[i].State != CANTP_RX_IDLE)) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* Bytes the upper layer must be able to take before the next FC(CTS) is sent. */
static PduLengthType CanTp_RxNextBlockSize(const CanTp_RxNSduConfigType* cfg, const CanTp_RxConnectionType* conn)
{
    PduLengthType retVal;
    const uint8 ae      = CanTp_AddressLength(cfg->AddressingFormat);
    const uint8 payload = (uint8)(conn->RxDl - 1u - ae);

    if (conn->BlockSize == 0u) {
        retVal = conn->Remaining;
    } else {
        uint32 block;

        block = (uint32)conn->BlockSize * payload;
        retVal = (block < conn->Remaining) ? (PduLengthType)block : conn->Remaining;
    }

    return retVal;
}

/* Decides how the reception goes on after the FF or the last CF of a block.
 * Caller holds the exclusive area.                                           */
static void CanTp_RxPrepareNextBlock(const CanTp_RxNSduConfigType* cfg, CanTp_RxConnectionType* conn)
{
    if (conn->BufferSize >= CanTp_RxNextBlockSize(cfg, conn)) {
        conn->FcStatus = CANTP_FS_CTS;
        conn->State    = CANTP_RX_SEND_FC;
    } else {
        conn->Timer = CANTP_TICKS(cfg->NbrTicks);
        conn->State = CANTP_RX_WAIT_BUFFER;
    }
}

/* Ends a reception with a negative indication if it is still in @p expected. */
static void CanTp_RxAbortIf(PduIdType rxId, CanTp_RxStateType expected, boolean notify)
{
    CanTp_RxConnectionType* conn    = &CanTp_Rx[rxId];
    boolean                 aborted = FALSE;

    CANTP_ENTER();
    if (conn->State == expected) {
        conn->State = CANTP_RX_IDLE;
        aborted     = TRUE;
    }
    CANTP_EXIT();
    if ((aborted != FALSE) && (notify != FALSE)) {
        PduR_CanTpRxIndication(CanTp_ConfigPtr->RxNSdus[rxId].PduRId, E_NOT_OK);
    }
}

/* Ends a transmission with a negative confirmation if it is still in @p expected. */
static boolean CanTp_TxAbortIf(PduIdType txId, CanTp_TxStateType expected)
{
    CanTp_TxConnectionType* conn    = &CanTp_Tx[txId];
    boolean                 aborted = FALSE;

    CANTP_ENTER();
    if (conn->State == expected) {
        conn->State = CANTP_TX_IDLE;
        aborted     = TRUE;
    }
    CANTP_EXIT();
    if (aborted != FALSE) {
        PduR_CanTpTxConfirmation(CanTp_ConfigPtr->TxNSdus[txId].PduRId, E_NOT_OK);
    }
    return aborted;
}

/* ------------------------------------------------------------------------- */
/* Reception                                                                  */
/* ------------------------------------------------------------------------- */

/* Takes the connection for a new SF / FF.  A reception in progress is
 * terminated (ISO 15765-2, unexpected N_PDU).  FALSE: frame must be ignored. */
static boolean CanTp_RxClaimForNewMessage(PduIdType rxId)
{
    const CanTp_RxNSduConfigType* cfg  = &CanTp_ConfigPtr->RxNSdus[rxId];
    CanTp_RxConnectionType*       conn = &CanTp_Rx[rxId];
    boolean wasActive = FALSE;
    boolean claimed   = FALSE;

    CANTP_ENTER();
    if (conn->State != CANTP_RX_PROCESSING) {
        if ((CanTp_IsHalfDuplex(cfg->Channel) == FALSE) || (CanTp_ChannelHasActiveTx(cfg->Channel) == FALSE)) {
            /* A pending FC(OVFLW) belongs to a message the upper layer never saw. */
            wasActive   = (boolean)((conn->State != CANTP_RX_IDLE) &&
                                    !(((conn->State == CANTP_RX_SEND_FC) || (conn->State == CANTP_RX_WAIT_FC_CONF)) &&
                                      (conn->FcStatus == CANTP_FS_OVFLW)));
            conn->State = CANTP_RX_PROCESSING;
            claimed     = TRUE;
        }
    }
    CANTP_EXIT();
    if (wasActive != FALSE) {
        PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
    }
    return claimed;
}

static void CanTp_RxSetState(PduIdType rxId, CanTp_RxStateType state)
{
    CANTP_ENTER();
    CanTp_Rx[rxId].State = state;
    CANTP_EXIT();
}

static void CanTp_RxSingleFrame(PduIdType rxId, uint8* data, PduLengthType canDl)
{
    boolean retDone = FALSE;
    const CanTp_RxNSduConfigType* cfg = &CanTp_ConfigPtr->RxNSdus[rxId];
    const uint8       ae = CanTp_AddressLength(cfg->AddressingFormat);
    PduLengthType     sfDl;
    PduLengthType     offset;
    PduLengthType     bufferSize = 0u;
    PduInfoType       info;

    if (canDl <= CANTP_CLASSIC_DL) {
        sfDl   = (PduLengthType)(data[ae] & 0x0Fu);
        offset = (PduLengthType)ae + 1u;
        if ((sfDl == 0u) || (sfDl > ((PduLengthType)7u - (PduLengthType)ae))) {
            retDone = TRUE;
        }
    } else {
        /* CAN FD single frame with escape sequence: the length must not fit a shorter frame. */
        const uint8 below = CanTp_FdStepBelow((uint8)canDl);
        const PduLengthType lowest = (below == CANTP_CLASSIC_DL) ? ((PduLengthType)8u - (PduLengthType)ae)
                                                                 : ((below - (PduLengthType)1u) - (PduLengthType)ae);

        if (((data[ae] & 0x0Fu) != 0u) || (canDl < ((PduLengthType)ae + 2u))) {
            retDone = TRUE;
        } else {
            sfDl   = (PduLengthType)data[ae + 1u];
            offset = (PduLengthType)ae + 2u;
            if ((sfDl < lowest) || (sfDl > (PduLengthType)(canDl - 2u - ae))) {
                retDone = TRUE;
            }
        }
    }
    if (retDone == FALSE) {
        BufReq_ReturnType result;

        if ((offset + sfDl) > canDl) {
            /* nothing to do */
        } else if ((cfg->PaddingActivation != FALSE) && (canDl < CANTP_CLASSIC_DL)) {
            CANTP_RUNTIME_ERROR(CANTP_SID_RX_INDICATION, CANTP_E_PADDING);
        } else if (CanTp_RxClaimForNewMessage(rxId) == FALSE) {
            /* nothing to do */
        } else {
            info.SduDataPtr  = &data[offset];
            info.MetaDataPtr = NULL_PTR;
            info.SduLength   = sfDl;
            result = PduR_CanTpStartOfReception(cfg->PduRId, &info, sfDl, &bufferSize);
            if (result == BUFREQ_OK) {
                if (bufferSize < sfDl) {
                    PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
                } else {
                    result = PduR_CanTpCopyRxData(cfg->PduRId, &info, &bufferSize);
                    PduR_CanTpRxIndication(cfg->PduRId, (result == BUFREQ_OK) ? (Std_ReturnType)E_OK
                                                                             : (Std_ReturnType)E_NOT_OK);
                }
            }
            /* Any other result: the upper layer rejected the message, nothing to indicate. */
            CanTp_RxSetState(rxId, CANTP_RX_IDLE);
        }
    }
}

static void CanTp_RxFirstFrame(PduIdType rxId, uint8* data, PduLengthType canDl)
{
    boolean retDone = FALSE;
    const CanTp_RxNSduConfigType* cfg  = &CanTp_ConfigPtr->RxNSdus[rxId];
    CanTp_RxConnectionType*       conn = &CanTp_Rx[rxId];
    const uint8       ae = CanTp_AddressLength(cfg->AddressingFormat);
    uint32            ffDl;
    uint32            ffDlMin;
    PduLengthType     offset;
    PduLengthType     payload;
    PduLengthType     bufferSize = 0u;
    PduInfoType       info;
    BufReq_ReturnType result;

    if (cfg->TaType == CANTP_FUNCTIONAL) {
        CANTP_RUNTIME_ERROR(CANTP_SID_RX_INDICATION, CANTP_E_INVALID_TATYPE);
    } else if ((cfg->TxFcNPduId == PDU_ID_INVALID) || (canDl < CANTP_CLASSIC_DL) || (canDl > CANTP_MAX_DL)) {
        /* nothing to do */
    } else {
        ffDl = (((uint32)data[ae] & 0x0Fu) << 8) | (uint32)data[ae + 1u];
        if (ffDl != 0u) {
            offset = (PduLengthType)ae + 2u;
        } else {
            ffDl = ((uint32)data[ae + 2u] << 24) | ((uint32)data[ae + 3u] << 16) |
                   ((uint32)data[ae + 4u] << 8) | (uint32)data[ae + 5u];
            offset = (PduLengthType)ae + 6u;
            if (ffDl <= CANTP_FF_DL_12BIT_MAX) {
                /* escape sequence must not be used for short messages */
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            /* A message that fits into a single frame must not be segmented. */
            ffDlMin = (canDl == CANTP_CLASSIC_DL) ? ((uint32)8u - (uint32)ae) : (((uint32)canDl - 1u) - (uint32)ae);
            if (ffDl < ffDlMin) {
                /* nothing to do */
            } else if (CanTp_RxClaimForNewMessage(rxId) == FALSE) {
                /* nothing to do */
            } else if (ffDl > 0xFFFFu) {
                /* Longer than PduLengthType can express: refuse with FC(OVFLW). */
                CANTP_ENTER();
                conn->FcStatus = CANTP_FS_OVFLW;
                conn->State    = CANTP_RX_SEND_FC;
                CANTP_EXIT();
            } else {
                payload          = (PduLengthType)(canDl - offset);
                info.SduDataPtr  = &data[offset];
                info.MetaDataPtr = NULL_PTR;
                info.SduLength   = payload;
                result = PduR_CanTpStartOfReception(cfg->PduRId, &info, (PduLengthType)ffDl, &bufferSize);

                if (result == BUFREQ_OK) {
                    if (bufferSize < payload) {
                        PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
                        CanTp_RxSetState(rxId, CANTP_RX_IDLE);
                    } else {
                        result = PduR_CanTpCopyRxData(cfg->PduRId, &info, &bufferSize);
                        if (result != BUFREQ_OK) {
                            PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
                            CanTp_RxSetState(rxId, CANTP_RX_IDLE);
                        } else {
                            CANTP_ENTER();
                            conn->RxDl       = (uint8)canDl;
                            conn->Remaining  = (PduLengthType)(ffDl - payload);
                            conn->ExpectedSn = 1u;
                            conn->WftCounter = 0u;
                            conn->BufferSize = bufferSize;
                            CanTp_RxPrepareNextBlock(cfg, conn);
                            CANTP_EXIT();
                        }
                    }
                } else if (result == BUFREQ_E_OVFL) {
                    CANTP_ENTER();
                    conn->FcStatus = CANTP_FS_OVFLW;
                    conn->State    = CANTP_RX_SEND_FC;
                    CANTP_EXIT();
                } else {
                    CanTp_RxSetState(rxId, CANTP_RX_IDLE);
                }
            }
        }
    }
}

static void CanTp_RxConsecutiveFrame(PduIdType rxId, uint8* data, PduLengthType canDl)
{
    const CanTp_RxNSduConfigType* cfg  = &CanTp_ConfigPtr->RxNSdus[rxId];
    CanTp_RxConnectionType*       conn = &CanTp_Rx[rxId];
    const uint8       ae = CanTp_AddressLength(cfg->AddressingFormat);
    PduLengthType     count      = 0u;
    PduLengthType     bufferSize = 0u;
    PduInfoType       info;
    BufReq_ReturnType result;
    boolean           accepted   = FALSE;
    boolean           padError   = FALSE;
    boolean           snError    = FALSE;
    boolean           done       = FALSE;

    CANTP_ENTER();
    /* A consecutive frame can overtake the confirmation of our FC(CTS): the
     * frame obviously went out, so treat it as confirmed.                    */
    if ((conn->State == CANTP_RX_WAIT_CF) ||
        ((conn->State == CANTP_RX_WAIT_FC_CONF) && (conn->FcStatus == CANTP_FS_CTS))) {
        const PduLengthType cfMax = (PduLengthType)(conn->RxDl - 1u - ae);
        const boolean       last  = (boolean)(conn->Remaining <= cfMax);

        count = (last != FALSE) ? conn->Remaining : cfMax;
        if (((last == FALSE) && (canDl != conn->RxDl)) ||
            ((last != FALSE) && (canDl < (PduLengthType)(count + 1u + ae)))) {
            /* Wrong frame length: ignore the frame, N_Cr keeps running. */
        } else {
            if (conn->State == CANTP_RX_WAIT_FC_CONF) {
                conn->BlockCounter = conn->BlockSize;
            }
            accepted = TRUE;
            if ((last != FALSE) && (cfg->PaddingActivation != FALSE) && (canDl < CANTP_CLASSIC_DL)) {
                padError    = TRUE;
                conn->State = CANTP_RX_IDLE;
            } else if ((data[ae] & 0x0Fu) != conn->ExpectedSn) {
                snError     = TRUE;
                conn->State = CANTP_RX_IDLE;
            } else {
                conn->State = CANTP_RX_PROCESSING;
            }
        }
    }
    CANTP_EXIT();

    if (accepted == FALSE) {
        /* nothing to do */
    } else if ((padError != FALSE) || (snError != FALSE)) {
        if (padError != FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_RX_INDICATION, CANTP_E_PADDING);
        } else {
            CANTP_RUNTIME_ERROR(CANTP_SID_RX_INDICATION, CANTP_E_RX_COM);
        }
        PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
    } else {
        info.SduDataPtr  = &data[ae + 1u];
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = count;
        result = PduR_CanTpCopyRxData(cfg->PduRId, &info, &bufferSize);
        if (result != BUFREQ_OK) {
            CanTp_RxSetState(rxId, CANTP_RX_IDLE);
            PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
        } else {
            CANTP_ENTER();
            conn->Remaining  = (PduLengthType)(conn->Remaining - count);
            conn->ExpectedSn = (uint8)((conn->ExpectedSn + 1u) & 0x0Fu);
            conn->BufferSize = bufferSize;
            if (conn->Remaining == 0u) {
                conn->State = CANTP_RX_IDLE;
                done        = TRUE;
            } else {
                boolean blockDone = FALSE;

                if (conn->BlockSize > 0u) {
                    if (conn->BlockCounter > 0u) {
                        conn->BlockCounter--;
                    }
                    blockDone = (boolean)(conn->BlockCounter == 0u);
                }
                if (blockDone != FALSE) {
                    conn->WftCounter = 0u;
                    CanTp_RxPrepareNextBlock(cfg, conn);
                } else {
                    conn->Timer = CANTP_TICKS(cfg->NcrTicks);
                    conn->State = CANTP_RX_WAIT_CF;
                }
            }
            CANTP_EXIT();

            if (done != FALSE) {
                PduR_CanTpRxIndication(cfg->PduRId, E_OK);
            }
        }
    }
}

/* Sends the flow control frame of a connection in CANTP_RX_SEND_FC. */
static void CanTp_RxSendFlowControl(PduIdType rxId)
{
    const CanTp_RxNSduConfigType* cfg  = &CanTp_ConfigPtr->RxNSdus[rxId];
    CanTp_RxConnectionType*       conn = &CanTp_Rx[rxId];
    uint8       frame[CANTP_CLASSIC_DL];
    PduInfoType info;
    uint8       length = 0u;
    uint8       status = CANTP_FS_CTS;
    boolean     claimed = FALSE;

    CANTP_ENTER();
    if (conn->State == CANTP_RX_SEND_FC) {
        status      = conn->FcStatus;
        conn->Timer = CANTP_TICKS(cfg->NarTicks);
        conn->State = CANTP_RX_WAIT_FC_CONF;
        claimed     = TRUE;
    }
    CANTP_EXIT();
    if (claimed == FALSE) {
        /* nothing to do */
    } else {
        if (cfg->AddressingFormat != CANTP_STANDARD) {
            frame[length] = cfg->TxAddress;
            length++;
        }
        frame[length]      = (uint8)((CANTP_PCI_FC << 4) | status);
        frame[length + 1u] = conn->BlockSize;
        frame[length + 2u] = conn->STmin;
        length = (uint8)(length + CANTP_FC_LENGTH);
        if (cfg->PaddingActivation != FALSE) {
            (void)memset(&frame[length], CanTp_ConfigPtr->PaddingByte, (size_t)CANTP_CLASSIC_DL - length);
            length = CANTP_CLASSIC_DL;
        }
        info.SduDataPtr  = frame;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = length;
        if (CanIf_Transmit(cfg->TxFcNPduId, &info) != E_OK) {
            CanTp_RxAbortIf(rxId, CANTP_RX_WAIT_FC_CONF, (boolean)(status != CANTP_FS_OVFLW));
        }
    }
}

static void CanTp_RxFcConfirmation(PduIdType rxId, Std_ReturnType result)
{
    const CanTp_RxNSduConfigType* cfg  = &CanTp_ConfigPtr->RxNSdus[rxId];
    CanTp_RxConnectionType*       conn = &CanTp_Rx[rxId];
    boolean failed = FALSE;

    CANTP_ENTER();
    if (conn->State == CANTP_RX_WAIT_FC_CONF) {
        if (result != E_OK) {
            failed      = (boolean)(conn->FcStatus != CANTP_FS_OVFLW);
            conn->State = CANTP_RX_IDLE;
        } else if (conn->FcStatus == CANTP_FS_CTS) {
            conn->BlockCounter = conn->BlockSize;
            conn->Timer        = CANTP_TICKS(cfg->NcrTicks);
            conn->State        = CANTP_RX_WAIT_CF;
        } else if (conn->FcStatus == CANTP_FS_WAIT) {
            conn->Timer = CANTP_TICKS(cfg->NbrTicks);
            conn->State = CANTP_RX_WAIT_BUFFER;
        } else {
            conn->State = CANTP_RX_IDLE;    /* FC(OVFLW) delivered: message refused */
        }
    }
    CANTP_EXIT();
    if (failed != FALSE) {
        PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
    }
}

static void CanTp_RxMainFunction(PduIdType rxId)
{
    const CanTp_RxNSduConfigType* cfg  = &CanTp_ConfigPtr->RxNSdus[rxId];
    CanTp_RxConnectionType*       conn = &CanTp_Rx[rxId];
    const CanTp_RxStateType       state = conn->State;

    if (state == CANTP_RX_WAIT_BUFFER) {
        PduLengthType     bufferSize = 0u;
        PduInfoType       info;
        BufReq_ReturnType result;
        boolean           failed = FALSE;

        /* Ask the upper layer how much room it has by now. */
        info.SduDataPtr  = NULL_PTR;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = 0u;
        result = PduR_CanTpCopyRxData(cfg->PduRId, &info, &bufferSize);

        CANTP_ENTER();
        if (conn->State == CANTP_RX_WAIT_BUFFER) {
            if (result != BUFREQ_OK) {
                conn->State = CANTP_RX_IDLE;
                failed      = TRUE;
            } else {
                conn->BufferSize = bufferSize;
                if (bufferSize >= CanTp_RxNextBlockSize(cfg, conn)) {
                    conn->FcStatus = CANTP_FS_CTS;
                    conn->State    = CANTP_RX_SEND_FC;
                } else {
                    if (conn->Timer > 0u) {
                        conn->Timer--;
                    }
                    if (conn->Timer == 0u) {
                        if (conn->WftCounter < cfg->WftMax) {
                            conn->WftCounter++;
                            conn->FcStatus = CANTP_FS_WAIT;
                            conn->State    = CANTP_RX_SEND_FC;
                        } else {
                            conn->State = CANTP_RX_IDLE;
                            failed      = TRUE;
                        }
                    }
                }
            }
        }
        CANTP_EXIT();
        if (failed != FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_MAIN_FUNCTION, CANTP_E_RX_COM);
            PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
        }
    }

    if (conn->State == CANTP_RX_SEND_FC) {
        CanTp_RxSendFlowControl(rxId);
    } else if ((state == CANTP_RX_WAIT_FC_CONF) || (state == CANTP_RX_WAIT_CF)) {
        boolean timeout = FALSE;
        boolean notify  = FALSE;

        CANTP_ENTER();
        if (conn->State == state) {
            if (conn->Timer > 0u) {
                conn->Timer--;
            }
            if (conn->Timer == 0u) {
                timeout     = TRUE;
                notify      = (boolean)!((state == CANTP_RX_WAIT_FC_CONF) && (conn->FcStatus == CANTP_FS_OVFLW));
                conn->State = CANTP_RX_IDLE;
            }
        }
        CANTP_EXIT();
        if (timeout != FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_MAIN_FUNCTION, CANTP_E_RX_COM);
            if (notify != FALSE) {
                PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
            }
        }
    } else {
        /* idle or handled above */
    }
}

/* ------------------------------------------------------------------------- */
/* Transmission                                                               */
/* ------------------------------------------------------------------------- */

/* Applies a flow control frame.  Caller holds the exclusive area; returns
 * TRUE if the transmission has to be aborted.                                */
static boolean CanTp_TxApplyFlowControl(const CanTp_TxNSduConfigType* cfg, CanTp_TxConnectionType* conn,
                                        uint8 fs, uint8 bs, uint8 stmin)
{
    boolean retVal;

    if (fs == CANTP_FS_CTS) {
        conn->BlockSize    = bs;
        conn->BlockCounter = bs;
        conn->StminTicks   = CanTp_StminToTicks(stmin);
        conn->StminTimer   = 0u;                    /* first frame of a block goes out at once */
        conn->Frame        = CANTP_PCI_CF;
        conn->Timer        = CANTP_TICKS(cfg->NcsTicks);
        conn->State        = CANTP_TX_WAIT_SEND;
        retVal = FALSE;
    } else if (fs == CANTP_FS_WAIT) {
        conn->Timer = CANTP_TICKS(cfg->NbsTicks);
        conn->State = CANTP_TX_WAIT_FC;
        retVal = FALSE;
    } else {
        conn->State = CANTP_TX_IDLE;                    /* overflow or invalid flow status */
        retVal = TRUE;
    }

    return retVal;
}

static void CanTp_TxFlowControl(PduIdType txId, const uint8* data, PduLengthType canDl)
{
    const CanTp_TxNSduConfigType* cfg  = &CanTp_ConfigPtr->TxNSdus[txId];
    CanTp_TxConnectionType*       conn = &CanTp_Tx[txId];
    const uint8 ae = CanTp_AddressLength(cfg->AddressingFormat);
    boolean aborted  = FALSE;
    boolean padError = FALSE;

    if (canDl < ((PduLengthType)ae + CANTP_FC_LENGTH)) {
        /* nothing to do */
    } else {
        uint8 fs;

        fs = (uint8)(data[ae] & 0x0Fu);

        CANTP_ENTER();
        if (conn->State == CANTP_TX_WAIT_FC) {
            if ((cfg->PaddingActivation != FALSE) && (canDl < CANTP_CLASSIC_DL)) {
                conn->State = CANTP_TX_IDLE;
                padError    = TRUE;
                aborted     = TRUE;
            } else {
                aborted = CanTp_TxApplyFlowControl(cfg, conn, fs, data[ae + 1u], data[ae + 2u]);
            }
        } else if ((conn->State == CANTP_TX_WAIT_CONF) &&
                   ((conn->Frame == CANTP_PCI_FF) ||
                    ((conn->Frame == CANTP_PCI_CF) && (conn->BlockSize > 0u) && (conn->BlockCounter == 1u) &&
                     (conn->Remaining > 0u)))) {
            /* The receiver answered before our frame was confirmed: keep the flow
             * control and use it as soon as the confirmation arrives.            */
            conn->EarlyFc    = TRUE;
            conn->EarlyFs    = fs;
            conn->EarlyBs    = data[ae + 1u];
            conn->EarlyStmin = data[ae + 2u];
        } else {
            /* unexpected flow control: ignore */
        }
        CANTP_EXIT();

        if (aborted != FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_RX_INDICATION, (padError != FALSE) ? CANTP_E_PADDING : CANTP_E_COM);
            PduR_CanTpTxConfirmation(cfg->PduRId, E_NOT_OK);
        }
    }
}

static void CanTp_TxFrameConfirmation(PduIdType txId, Std_ReturnType result)
{
    const CanTp_TxNSduConfigType* cfg  = &CanTp_ConfigPtr->TxNSdus[txId];
    CanTp_TxConnectionType*       conn = &CanTp_Tx[txId];
    boolean finished = FALSE;
    boolean failed   = FALSE;

    CANTP_ENTER();
    if (conn->State == CANTP_TX_WAIT_CONF) {
        boolean waitForFc = FALSE;

        if (result != E_OK) {
            conn->State = CANTP_TX_IDLE;
            failed      = TRUE;
        } else if (conn->Frame == CANTP_PCI_SF) {
            conn->State = CANTP_TX_IDLE;
            finished    = TRUE;
        } else if (conn->Frame == CANTP_PCI_FF) {
            waitForFc = TRUE;
        } else if (conn->Remaining == 0u) {
            conn->State = CANTP_TX_IDLE;
            finished    = TRUE;
        } else {
            if (conn->BlockSize > 0u) {
                if (conn->BlockCounter > 0u) {
                    conn->BlockCounter--;
                }
                waitForFc = (boolean)(conn->BlockCounter == 0u);
            }
            if (waitForFc == FALSE) {
                conn->StminTimer = conn->StminTicks;
                conn->Timer      = CANTP_TICKS(cfg->NcsTicks);
                conn->State      = CANTP_TX_WAIT_SEND;
            }
        }
        if (waitForFc != FALSE) {
            if (conn->EarlyFc != FALSE) {
                conn->EarlyFc = FALSE;
                failed = CanTp_TxApplyFlowControl(cfg, conn, conn->EarlyFs, conn->EarlyBs, conn->EarlyStmin);
            } else {
                conn->Timer = CANTP_TICKS(cfg->NbsTicks);
                conn->State = CANTP_TX_WAIT_FC;
            }
        }
    }
    CANTP_EXIT();

    if (finished != FALSE) {
        PduR_CanTpTxConfirmation(cfg->PduRId, E_OK);
    } else if (failed != FALSE) {
        PduR_CanTpTxConfirmation(cfg->PduRId, E_NOT_OK);
    } else {
        /* transmission continues */
    }
}

/* Builds and sends the next frame of a connection in CANTP_TX_WAIT_SEND. */
static void CanTp_TxSendFrame(PduIdType txId)
{
    const CanTp_TxNSduConfigType* cfg  = &CanTp_ConfigPtr->TxNSdus[txId];
    CanTp_TxConnectionType*       conn = &CanTp_Tx[txId];
    uint8             frame[CANTP_MAX_DL];
    PduInfoType       info;
    PduLengthType     available = 0u;
    PduLengthType     total     = 0u;
    PduLengthType     remaining = 0u;
    uint8             kind    = CANTP_PCI_SF;
    uint8             sn      = 0u;
    uint8             pos     = 0u;
    boolean           claimed = FALSE;
    boolean           timeout = FALSE;

    CANTP_ENTER();
    if (conn->State == CANTP_TX_WAIT_SEND) {
        conn->State = CANTP_TX_SENDING;
        kind        = conn->Frame;
        sn          = conn->Sn;
        total       = conn->Total;
        remaining   = conn->Remaining;
        claimed     = TRUE;
    }
    CANTP_EXIT();
    if (claimed == FALSE) {
        /* nothing to do */
    } else {
        PduLengthType count;
        BufReq_ReturnType result;
        uint8 length;

        if (cfg->AddressingFormat != CANTP_STANDARD) {
            frame[pos] = cfg->TxAddress;
            pos++;
        }
        if (kind == CANTP_PCI_SF) {
            if (total <= ((PduLengthType)7u - (PduLengthType)pos)) {
                frame[pos] = (uint8)total;
                pos++;
            } else {
                frame[pos]      = 0u;               /* CAN FD escape sequence */
                frame[pos + 1u] = (uint8)total;
                pos = (uint8)(pos + 2u);
            }
            count = total;
        } else if (kind == CANTP_PCI_FF) {
            if (total <= CANTP_FF_DL_12BIT_MAX) {
                frame[pos]      = (uint8)((CANTP_PCI_FF << 4) | (total >> 8));
                frame[pos + 1u] = (uint8)total;
                pos = (uint8)(pos + 2u);
            } else {
                frame[pos]      = (uint8)(CANTP_PCI_FF << 4);
                frame[pos + 1u] = 0u;
                frame[pos + 2u] = 0u;               /* PduLengthType is 16 bit wide */
                frame[pos + 3u] = 0u;
                frame[pos + 4u] = (uint8)(total >> 8);
                frame[pos + 5u] = (uint8)total;
                pos = (uint8)(pos + 6u);
            }
            count = (PduLengthType)(cfg->TxDl - pos);
        } else {
            frame[pos] = (uint8)((CANTP_PCI_CF << 4) | sn);
            pos++;
            count = (PduLengthType)(cfg->TxDl - pos);
            if (count > remaining) {
                count = remaining;
            }
        }

        info.SduDataPtr  = &frame[pos];
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = count;
        result = PduR_CanTpCopyTxData(cfg->PduRId, &info, NULL_PTR, &available);

        if (result == BUFREQ_E_BUSY) {
            /* No data yet: try again in the next cycle until N_Cs expires. */
            CANTP_ENTER();
            if (conn->State == CANTP_TX_SENDING) {
                if (conn->Timer > 0u) {
                    conn->Timer--;
                }
                if (conn->Timer == 0u) {
                    conn->State = CANTP_TX_IDLE;
                    timeout     = TRUE;
                } else {
                    conn->State = CANTP_TX_WAIT_SEND;
                }
            }
            CANTP_EXIT();
            if (timeout != FALSE) {
                CANTP_RUNTIME_ERROR(CANTP_SID_MAIN_FUNCTION, CANTP_E_TX_COM);
                PduR_CanTpTxConfirmation(cfg->PduRId, E_NOT_OK);
            }
        } else if (result != BUFREQ_OK) {
            (void)CanTp_TxAbortIf(txId, CANTP_TX_SENDING);
        } else {
            length = (uint8)(pos + count);
            if (length < CANTP_CLASSIC_DL) {
                if (cfg->PaddingActivation != FALSE) {
                    (void)memset(&frame[length], CanTp_ConfigPtr->PaddingByte, (size_t)CANTP_CLASSIC_DL - length);
                    length = CANTP_CLASSIC_DL;
                }
            } else {
                /* CAN FD frames exist in discrete lengths only: fill up to the next one. */
                const uint8 padded = CanTp_FdRoundUp(length);

                if (padded > length) {
                    (void)memset(&frame[length], CanTp_ConfigPtr->PaddingByte, (size_t)padded - length);
                    length = padded;
                }
            }

            claimed = FALSE;
            CANTP_ENTER();
            if (conn->State == CANTP_TX_SENDING) {
                conn->Remaining = (PduLengthType)(remaining - count);
                conn->Sn        = (kind == CANTP_PCI_CF) ? (uint8)((sn + 1u) & 0x0Fu) : (uint8)1u;
                conn->Timer     = CANTP_TICKS(cfg->NasTicks);
                conn->State     = CANTP_TX_WAIT_CONF;
                claimed         = TRUE;
            }
            CANTP_EXIT();
            if (claimed == FALSE) {
                /* cancelled while the data was fetched */
            } else {
                info.SduDataPtr = frame;
                info.SduLength  = length;
                if (CanIf_Transmit(cfg->TxNPduId, &info) != E_OK) {
                    (void)CanTp_TxAbortIf(txId, CANTP_TX_WAIT_CONF);
                }
            }
        }
    }
}

static void CanTp_TxMainFunction(PduIdType txId)
{
    const CanTp_TxNSduConfigType* cfg   = &CanTp_ConfigPtr->TxNSdus[txId];
    CanTp_TxConnectionType*       conn  = &CanTp_Tx[txId];
    const CanTp_TxStateType       state = conn->State;

    if (state == CANTP_TX_WAIT_SEND) {
        boolean ready = FALSE;

        CANTP_ENTER();
        if (conn->State == CANTP_TX_WAIT_SEND) {
            if (conn->StminTimer > 0u) {
                conn->StminTimer--;
            }
            ready = (boolean)(conn->StminTimer == 0u);
        }
        CANTP_EXIT();
        if (ready != FALSE) {
            CanTp_TxSendFrame(txId);
        }
    } else if ((state == CANTP_TX_WAIT_CONF) || (state == CANTP_TX_WAIT_FC)) {
        boolean timeout = FALSE;

        CANTP_ENTER();
        if (conn->State == state) {
            if (conn->Timer > 0u) {
                conn->Timer--;
            }
            if (conn->Timer == 0u) {
                conn->State = CANTP_TX_IDLE;
                timeout     = TRUE;
            }
        }
        CANTP_EXIT();
        if (timeout != FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_MAIN_FUNCTION, CANTP_E_TX_COM);
            PduR_CanTpTxConfirmation(cfg->PduRId, E_NOT_OK);
        }
    } else {
        /* idle */
    }
}

/* ------------------------------------------------------------------------- */
/* Services                                                                   */
/* ------------------------------------------------------------------------- */

static boolean CanTp_ConfigIsValid(const CanTp_ConfigType* CfgPtr)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((CfgPtr == NULL_PTR) || (CfgPtr->RxNSduCount > CANTP_MAX_RX_NSDUS) ||
        (CfgPtr->TxNSduCount > CANTP_MAX_TX_NSDUS) ||
        ((CfgPtr->RxNSduCount > 0u) && (CfgPtr->RxNSdus == NULL_PTR)) ||
        ((CfgPtr->TxNSduCount > 0u) && (CfgPtr->TxNSdus == NULL_PTR))) {
        retVal = FALSE;
    } else {
        PduIdType i;

        for (i = 0u; (retDone == FALSE) && (i < CfgPtr->RxNSduCount); i++) {
            if (CanTp_IsValidStmin(CfgPtr->RxNSdus[i].STmin) == FALSE) {
                retVal = FALSE;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; (retDone == FALSE) && (i < CfgPtr->TxNSduCount); i++) {
                if (CanTp_IsValidDl(CfgPtr->TxNSdus[i].TxDl) == FALSE) {
                    retVal = FALSE;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                retVal = TRUE;
            }
        }
    }

    return retVal;
}

void CanTp_Init(const CanTp_ConfigType* CfgPtr)
{
    if (CanTp_ConfigIsValid(CfgPtr) == FALSE) {
        CanTp_ConfigPtr = NULL_PTR;
        CANTP_DET_REPORT(CANTP_SID_INIT, (CfgPtr == NULL_PTR) ? CANTP_E_PARAM_POINTER : CANTP_E_INIT_FAILED);
    } else {
        PduIdType i;

        (void)memset(CanTp_Rx, 0, sizeof(CanTp_Rx));
        (void)memset(CanTp_Tx, 0, sizeof(CanTp_Tx));
        for (i = 0u; i < CfgPtr->RxNSduCount; i++) {
            CanTp_Rx[i].State     = CANTP_RX_IDLE;
            CanTp_Rx[i].BlockSize = CfgPtr->RxNSdus[i].BlockSize;
            CanTp_Rx[i].STmin     = CfgPtr->RxNSdus[i].STmin;
        }
        for (i = 0u; i < CfgPtr->TxNSduCount; i++) {
            CanTp_Tx[i].State = CANTP_TX_IDLE;
        }
        CanTp_ConfigPtr = CfgPtr;
    }
}

void CanTp_Shutdown(void)
{
    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_SHUTDOWN, CANTP_E_UNINIT);
    } else {
        /* All connections are closed without notification. */
        CanTp_ConfigPtr = NULL_PTR;
    }
}

void CanTp_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_GET_VERSION_INFO, CANTP_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = CANTP_VENDOR_ID;
        versioninfo->moduleID         = CANTP_MODULE_ID;
        versioninfo->sw_major_version = CANTP_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = CANTP_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = CANTP_SW_PATCH_VERSION;
    }
}

Std_ReturnType CanTp_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const CanTp_TxNSduConfigType* cfg;
    CanTp_TxConnectionType*       conn;
    PduLengthType                 length;
    boolean                       single;
    boolean                       accepted = FALSE;
    uint8                         ae;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_TRANSMIT, CANTP_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (TxPduId >= CanTp_ConfigPtr->TxNSduCount) {
        CANTP_DET_REPORT(CANTP_SID_TRANSMIT, CANTP_E_INVALID_TX_ID);
        retVal = E_NOT_OK;
    } else if (PduInfoPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_TRANSMIT, CANTP_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        cfg    = &CanTp_ConfigPtr->TxNSdus[TxPduId];
        conn   = &CanTp_Tx[TxPduId];
        ae     = CanTp_AddressLength(cfg->AddressingFormat);
        length = PduInfoPtr->SduLength;
        if (length == 0u) {
            retVal = E_NOT_OK;
        } else {
            single = (boolean)(length <= CanTp_SfCapacity(cfg->TxDl, ae));
            if (single == FALSE) {
                if (cfg->TaType == CANTP_FUNCTIONAL) {
                    CANTP_RUNTIME_ERROR(CANTP_SID_TRANSMIT, CANTP_E_INVALID_TATYPE);
                    retVal = E_NOT_OK;
                    retDone = TRUE;
                } else if (cfg->RxFcNPduId == PDU_ID_INVALID) {
                    retVal = E_NOT_OK;                /* no flow control channel configured */
                    retDone = TRUE;
                } else {
                    /* nothing to do */
                }
            }
            if (retDone == FALSE) {
                CANTP_ENTER();
                if ((conn->State == CANTP_TX_IDLE) &&
                    ((CanTp_IsHalfDuplex(cfg->Channel) == FALSE) || (CanTp_ChannelHasActiveRx(cfg->Channel) == FALSE))) {
                    conn->Frame      = (single != FALSE) ? (uint8)CANTP_PCI_SF : (uint8)CANTP_PCI_FF;
                    conn->Sn           = 0u;
                    conn->BlockSize    = 0u;
                    conn->BlockCounter = 0u;
                    conn->EarlyFc      = FALSE;
                    conn->StminTicks = 0u;
                    conn->StminTimer = 0u;
                    conn->Total      = length;
                    conn->Remaining  = length;
                    conn->Timer      = CANTP_TICKS(cfg->NcsTicks);
                    conn->State      = CANTP_TX_WAIT_SEND;
                    accepted         = TRUE;
                }
                CANTP_EXIT();
                retVal = (accepted != FALSE) ? (Std_ReturnType)E_OK : (Std_ReturnType)E_NOT_OK;
            }
        }
    }

    return retVal;
}

Std_ReturnType CanTp_CancelTransmit(PduIdType TxPduId)
{
    Std_ReturnType retVal;
    CanTp_TxConnectionType* conn;
    boolean                 cancelled = FALSE;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_CANCEL_TRANSMIT, CANTP_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (TxPduId >= CanTp_ConfigPtr->TxNSduCount) {
        CANTP_DET_REPORT(CANTP_SID_CANCEL_TRANSMIT, CANTP_E_PARAM_ID);
        retVal = E_NOT_OK;
    } else {
        conn = &CanTp_Tx[TxPduId];
        CANTP_ENTER();
        if (conn->State != CANTP_TX_IDLE) {
            conn->State = CANTP_TX_IDLE;
            cancelled   = TRUE;
        }
        CANTP_EXIT();
        if (cancelled == FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_CANCEL_TRANSMIT, CANTP_E_OPER_NOT_SUPPORTED);
            retVal = E_NOT_OK;
        } else {
            PduR_CanTpTxConfirmation(CanTp_ConfigPtr->TxNSdus[TxPduId].PduRId, E_NOT_OK);
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanTp_CancelReceive(PduIdType RxPduId)
{
    Std_ReturnType retVal;
    const CanTp_RxNSduConfigType* cfg;
    CanTp_RxConnectionType*       conn;
    boolean                       active;
    boolean                       cancelled = FALSE;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_CANCEL_RECEIVE, CANTP_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (RxPduId >= CanTp_ConfigPtr->RxNSduCount) {
        CANTP_DET_REPORT(CANTP_SID_CANCEL_RECEIVE, CANTP_E_PARAM_ID);
        retVal = E_NOT_OK;
    } else {
        cfg  = &CanTp_ConfigPtr->RxNSdus[RxPduId];
        conn = &CanTp_Rx[RxPduId];

        CANTP_ENTER();
        active = (boolean)((conn->State == CANTP_RX_WAIT_BUFFER) || (conn->State == CANTP_RX_SEND_FC) ||
                           (conn->State == CANTP_RX_WAIT_FC_CONF) || (conn->State == CANTP_RX_WAIT_CF));
        if ((active != FALSE) && (conn->FcStatus == CANTP_FS_OVFLW) &&
            ((conn->State == CANTP_RX_SEND_FC) || (conn->State == CANTP_RX_WAIT_FC_CONF))) {
            active = FALSE;                     /* message was refused, nothing to cancel */
        }
        if (active != FALSE) {
            const uint8 ae = CanTp_AddressLength(cfg->AddressingFormat);
            const PduLengthType cfMax = (PduLengthType)(conn->RxDl - 1u - ae);

            /* Not allowed once the last consecutive frame is awaited. */
            if (!((conn->State == CANTP_RX_WAIT_CF) && (conn->Remaining <= cfMax))) {
                conn->State = CANTP_RX_IDLE;
                cancelled   = TRUE;
            }
        }
        CANTP_EXIT();

        if (active == FALSE) {
            CANTP_RUNTIME_ERROR(CANTP_SID_CANCEL_RECEIVE, CANTP_E_OPER_NOT_SUPPORTED);
            retVal = E_NOT_OK;
        } else if (cancelled == FALSE) {
            retVal = E_NOT_OK;
        } else {
            PduR_CanTpRxIndication(cfg->PduRId, E_NOT_OK);
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanTp_ChangeParameter(PduIdType id, TPParameterType parameter, uint16 value)
{
    Std_ReturnType retVal;
    CanTp_RxConnectionType* conn;
    Std_ReturnType          result = E_NOT_OK;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_CHANGE_PARAMETER, CANTP_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((id >= CanTp_ConfigPtr->RxNSduCount) || ((parameter != TP_STMIN) && (parameter != TP_BS))) {
        CANTP_DET_REPORT(CANTP_SID_CHANGE_PARAMETER, CANTP_E_PARAM_ID);
        retVal = E_NOT_OK;
    } else if ((value > 0xFFu) || ((parameter == TP_STMIN) && (CanTp_IsValidStmin(value) == FALSE))) {
        CANTP_DET_REPORT(CANTP_SID_CHANGE_PARAMETER, CANTP_E_PARAM_CONFIG);
        retVal = E_NOT_OK;
    } else {
        conn = &CanTp_Rx[id];
        CANTP_ENTER();
        if (conn->State == CANTP_RX_IDLE) {     /* not while a reception is in progress */
            if (parameter == TP_STMIN) {
                conn->STmin = (uint8)value;
            } else {
                conn->BlockSize = (uint8)value;
            }
            result = E_OK;
        }
        CANTP_EXIT();
        retVal = result;
    }

    return retVal;
}

Std_ReturnType CanTp_ReadParameter(PduIdType id, TPParameterType parameter, uint16* value)
{
    Std_ReturnType retVal;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_READ_PARAMETER, CANTP_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((id >= CanTp_ConfigPtr->RxNSduCount) || ((parameter != TP_STMIN) && (parameter != TP_BS))) {
        CANTP_DET_REPORT(CANTP_SID_READ_PARAMETER, CANTP_E_PARAM_ID);
        retVal = E_NOT_OK;
    } else if (value == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_READ_PARAMETER, CANTP_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *value = (parameter == TP_STMIN) ? (uint16)CanTp_Rx[id].STmin : (uint16)CanTp_Rx[id].BlockSize;
        retVal = E_OK;
    }

    return retVal;
}

void CanTp_MainFunction(void)
{
    if (CanTp_ConfigPtr == NULL_PTR) {
        /* nothing to do */
    } else {
        PduIdType i;

        for (i = 0u; i < CanTp_ConfigPtr->RxNSduCount; i++) {
            if (CanTp_Rx[i].State != CANTP_RX_IDLE) {
                CanTp_RxMainFunction(i);
            }
        }
        for (i = 0u; i < CanTp_ConfigPtr->TxNSduCount; i++) {
            if (CanTp_Tx[i].State != CANTP_TX_IDLE) {
                CanTp_TxMainFunction(i);
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Callbacks from the CAN Interface                                           */
/* ------------------------------------------------------------------------- */

void CanTp_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    boolean retDone = FALSE;
    PduLengthType canDl;
    uint8*        data;
    boolean       known = FALSE;
    PduIdType     i;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_RX_INDICATION, CANTP_E_UNINIT);
    } else if ((PduInfoPtr == NULL_PTR) || (PduInfoPtr->SduDataPtr == NULL_PTR)) {
        CANTP_DET_REPORT(CANTP_SID_RX_INDICATION, CANTP_E_PARAM_POINTER);
    } else {
        data  = PduInfoPtr->SduDataPtr;
        canDl = PduInfoPtr->SduLength;

        /* Data frames (SF / FF / CF) belong to a receive N-SDU ... */
        for (i = 0u; (retDone == FALSE) && (i < CanTp_ConfigPtr->RxNSduCount); i++) {
            const CanTp_RxNSduConfigType* cfg = &CanTp_ConfigPtr->RxNSdus[i];
            const uint8 ae = CanTp_AddressLength(cfg->AddressingFormat);
            uint8       pci;

            if (cfg->RxNPduId != RxPduId) {
                continue;
            }
            known = TRUE;
            if ((canDl < ((PduLengthType)ae + 2u)) || ((ae != 0u) && (data[0] != cfg->RxAddress))) {
                continue;
            }
            pci = (uint8)(data[ae] >> 4);
            if (pci == CANTP_PCI_SF) {
                CanTp_RxSingleFrame(i, data, canDl);
                retDone = TRUE;
            } else if (pci == CANTP_PCI_FF) {
                CanTp_RxFirstFrame(i, data, canDl);
                retDone = TRUE;
            } else if (pci == CANTP_PCI_CF) {
                CanTp_RxConsecutiveFrame(i, data, canDl);
                retDone = TRUE;
            } else {
                /* nothing to do */
            }
        }
        if (retDone == FALSE) {
            /* ... flow control frames to a transmit N-SDU. */
            for (i = 0u; (retDone == FALSE) && (i < CanTp_ConfigPtr->TxNSduCount); i++) {
                const CanTp_TxNSduConfigType* cfg = &CanTp_ConfigPtr->TxNSdus[i];
                const uint8 ae = CanTp_AddressLength(cfg->AddressingFormat);

                if (cfg->RxFcNPduId != RxPduId) {
                    continue;
                }
                known = TRUE;
                if ((canDl < ((PduLengthType)ae + 1u)) || ((ae != 0u) && (data[0] != cfg->RxAddress))) {
                    continue;
                }
                if ((uint8)(data[ae] >> 4) == CANTP_PCI_FC) {
                    CanTp_TxFlowControl(i, data, canDl);
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                if (known == FALSE) {
                    CANTP_DET_REPORT(CANTP_SID_RX_INDICATION, CANTP_E_INVALID_RX_ID);
                }
            }
        }
    }
}

void CanTp_TxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    boolean retDone = FALSE;
    boolean   known = FALSE;

    if (CanTp_ConfigPtr == NULL_PTR) {
        CANTP_DET_REPORT(CANTP_SID_TX_CONFIRMATION, CANTP_E_UNINIT);
    } else {
        PduIdType i;

        for (i = 0u; (retDone == FALSE) && (i < CanTp_ConfigPtr->TxNSduCount); i++) {
            if (CanTp_ConfigPtr->TxNSdus[i].TxConfirmationId == TxPduId) {
                known = TRUE;
                if (CanTp_Tx[i].State == CANTP_TX_WAIT_CONF) {
                    CanTp_TxFrameConfirmation(i, result);
                    retDone = TRUE;
                }
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; (retDone == FALSE) && (i < CanTp_ConfigPtr->RxNSduCount); i++) {
                if ((CanTp_ConfigPtr->RxNSdus[i].TxFcNPduId != PDU_ID_INVALID) &&
                    (CanTp_ConfigPtr->RxNSdus[i].TxFcConfirmationId == TxPduId)) {
                    known = TRUE;
                    if (CanTp_Rx[i].State == CANTP_RX_WAIT_FC_CONF) {
                        CanTp_RxFcConfirmation(i, result);
                        retDone = TRUE;
                    }
                }
            }
            if (retDone == FALSE) {
                if (known == FALSE) {
                    CANTP_DET_REPORT(CANTP_SID_TX_CONFIRMATION, CANTP_E_INVALID_TX_ID);
                }
            }
        }
    }
}
