/**
 * @file    Com.c
 * @brief   AUTOSAR COM implementation.
 *
 * Data model
 *  - Every I-PDU has one buffer that always holds the current values of all
 *    its signals in network representation.  Transmission hands this buffer to
 *    the PduR, reception copies signal by signal from the received PDU into it
 *    (so that update bits, filters, invalid values and short PDUs can be
 *    handled per signal).
 *  - Signal groups without array access use a shadow buffer of I-PDU length;
 *    group signals keep their bit positions in it.
 *
 * Timing
 *  - All timers count calls of Com_MainFunctionTx / Com_MainFunctionRx.
 *  - Transmissions triggered by the application are executed by the next
 *    Com_MainFunctionTx; Com_TriggerIPDUSend transmits at once.  Both respect
 *    the minimum delay time.
 */
#include <string.h>

#include "Com.h"
#include "Com_Cbk.h"
#include "Com_Cfg.h"
#include "Bsw_BitAccess.h"
#include "PduR_Com.h"
#include "SchM_Com.h"
#include "Det.h"

#if (COM_DEV_ERROR_DETECT == STD_ON)
#define COM_DET_REPORT(api, err)    (void)Det_ReportError(COM_MODULE_ID, 0u, (api), (err))
#else
#define COM_DET_REPORT(api, err)
#endif

#define COM_ARRAY_SIZE(n)           (((n) > 0u) ? (n) : 1u)

#define COM_FLAG_RX_UPDATED         0x01u
#define COM_FLAG_RX_INVALID         0x02u
#define COM_FLAG_GW_UPDATED         0x04u

typedef struct {
    uint64  filterOld;      /* last value seen by MASKED_NEW_DIFFERS_MASKED_OLD */
    uint32  occurrence;     /* ONE_EVERY_N counter                               */
    uint16  dmTimer;        /* reception deadline monitoring, 0 = stopped        */
    uint8   flags;
    boolean tmc;            /* transmission mode condition                       */
} Com_SignalRamType;

typedef struct {
    uint16 dmTimer;
    uint8  flags;
} Com_GroupRamType;

typedef struct {
    uint16  periodTimer;
    uint16  repetitionTimer;
    uint16  mdtTimer;
    uint16  txTimeoutTimer;
    uint8   repetitionsLeft;
    boolean active;
    boolean dmEnabled;
    boolean tms;
    boolean txRequest;          /* direct transmission requested                 */
    boolean txRequestRepeat;    /* ... as n-times transmission                    */
    boolean sendDirect;         /* transmission due, possibly delayed by the MDT  */
    boolean sendCyclic;
    boolean awaitingConf;
    boolean rxPending;          /* deferred reception notifications               */
    boolean confPending;        /* deferred acknowledgement notifications         */
    boolean confError;          /* deferred error notifications                   */
} Com_IpduRamType;

static const Com_ConfigType* Com_ConfigPtr;
static Com_StatusType        Com_Status = COM_UNINIT;
static Com_IpduRamType       Com_IpduRam[COM_ARRAY_SIZE(COM_MAX_IPDUS)];
static Com_SignalRamType     Com_SignalRam[COM_ARRAY_SIZE(COM_MAX_SIGNALS)];
static Com_GroupRamType      Com_GroupRam[COM_ARRAY_SIZE(COM_MAX_SIGNAL_GROUPS)];
static boolean               Com_IpduGroupStarted[COM_ARRAY_SIZE(COM_MAX_IPDU_GROUPS)];
static boolean               Com_IpduGroupDm[COM_ARRAY_SIZE(COM_MAX_IPDU_GROUPS)];

/* ------------------------------------------------------------------------- */
/* Bit level access (shared implementation in Bsw_BitAccess.h)                 */
/* ------------------------------------------------------------------------- */

#define Com_MaskOf(bitSize)             Bsw_MaskOf(bitSize)
#define Com_SignExtend(raw, bitSize)    Bsw_SignExtend((raw), (bitSize))
#define Com_GetBit(buf, pos)            Bsw_GetBit((buf), (pos))
#define Com_SetBit(buf, pos, value)     Bsw_SetBit((buf), (pos), (value))

/* Index of the last I-PDU byte the signal touches. */
static uint32 Com_SignalLastByte(const Com_SignalType* sig)
{
    return Bsw_LastByteOf(sig->bitPosition, sig->bitSize,
                          (boolean)((sig->endianness == COM_BIG_ENDIAN) && (sig->type != COM_UINT8_N)));
}

/* ------------------------------------------------------------------------- */
/* Value conversion                                                           */
/* ------------------------------------------------------------------------- */

/* C object -> raw value (not yet limited to the signal width). */
static uint64 Com_LoadValue(Com_SignalTypeType type, const void* ptr)
{
    uint64 retVal;
    uint64 raw = 0u;

    if (ptr == NULL_PTR) {
        retVal = 0u;
    } else {
        switch (type) {
            case COM_BOOLEAN: raw = (*(const boolean*)ptr != FALSE) ? (uint64)1u : (uint64)0u;      break;
            case COM_UINT8:   raw = *(const uint8*)ptr;                             break;
            case COM_SINT8:   raw = (uint64)(sint64)(*(const sint8*)ptr);           break;
            case COM_UINT16:  raw = *(const uint16*)ptr;                            break;
            case COM_SINT16:  raw = (uint64)(sint64)(*(const sint16*)ptr);          break;
            case COM_UINT32:  raw = *(const uint32*)ptr;                            break;
            case COM_SINT32:  raw = (uint64)(sint64)(*(const sint32*)ptr);          break;
            case COM_UINT64:  raw = *(const uint64*)ptr;                            break;
            case COM_SINT64:  raw = (uint64)(*(const sint64*)ptr);                  break;
            case COM_FLOAT32: { uint32 bits; (void)memcpy(&bits, ptr, sizeof(bits)); raw = bits; } break;
            case COM_FLOAT64: (void)memcpy(&raw, ptr, sizeof(raw));                 break;
            default:          /* COM_UINT8_N is handled by the callers */           break;
        }
        retVal = raw;
    }

    return retVal;
}

/* Raw value -> C object. */
static void Com_StoreValue(Com_SignalTypeType type, uint16 bitSize, uint64 raw, void* ptr)
{
    switch (type) {
        case COM_BOOLEAN: *(boolean*)ptr = (boolean)((raw != 0u) ? TRUE : FALSE);   break;
        case COM_UINT8:   *(uint8*)ptr   = (uint8)raw;                              break;
        case COM_SINT8:   *(sint8*)ptr   = (sint8)Com_SignExtend(raw, bitSize);     break;
        case COM_UINT16:  *(uint16*)ptr  = (uint16)raw;                             break;
        case COM_SINT16:  *(sint16*)ptr  = (sint16)Com_SignExtend(raw, bitSize);    break;
        case COM_UINT32:  *(uint32*)ptr  = (uint32)raw;                             break;
        case COM_SINT32:  *(sint32*)ptr  = (sint32)Com_SignExtend(raw, bitSize);    break;
        case COM_UINT64:  *(uint64*)ptr  = raw;                                     break;
        case COM_SINT64:  *(sint64*)ptr  = Com_SignExtend(raw, bitSize);            break;
        case COM_FLOAT32: { uint32 bits = (uint32)raw; (void)memcpy(ptr, &bits, sizeof(bits)); } break;
        case COM_FLOAT64: (void)memcpy(ptr, &raw, sizeof(raw));                     break;
        default:                                                                    break;
    }
}

static boolean Com_IsSigned(Com_SignalTypeType type)
{
    return (boolean)((type == COM_SINT8) || (type == COM_SINT16) || (type == COM_SINT32) || (type == COM_SINT64));
}

static uint64 Com_ReadSignalRaw(const Com_SignalType* sig, const uint8* buf)
{
    return Bsw_ReadBits(buf, sig->bitPosition, sig->bitSize, (boolean)(sig->endianness == COM_BIG_ENDIAN));
}

static void Com_WriteSignalRaw(const Com_SignalType* sig, uint8* buf, uint64 raw)
{
    Bsw_WriteBits(buf, sig->bitPosition, sig->bitSize, (boolean)(sig->endianness == COM_BIG_ENDIAN),
                  raw & Com_MaskOf(sig->bitSize));
}

static uint64 Com_InitRaw(const Com_SignalType* sig)
{
    return Com_LoadValue(sig->type, sig->initValue) & Com_MaskOf(sig->bitSize);
}

/* Writes the init value of the signal into an I-PDU shaped buffer. */
static void Com_WriteInitValue(const Com_SignalType* sig, uint8* buf)
{
    if (sig->type == COM_UINT8_N) {
        if (sig->initValue != NULL_PTR) {
            (void)memcpy(&buf[sig->bitPosition >> 3], sig->initValue, (size_t)(sig->bitSize >> 3));
        } else {
            (void)memset(&buf[sig->bitPosition >> 3], 0, (size_t)(sig->bitSize >> 3));
        }
    } else {
        Com_WriteSignalRaw(sig, buf, Com_InitRaw(sig));
    }
}

/* Copies one signal between two I-PDU shaped buffers; returns TRUE if the value changed. */
static boolean Com_CopySignal(const Com_SignalType* sig, uint8* dst, const uint8* src)
{
    boolean changed;

    if (sig->type == COM_UINT8_N) {
        uint32 offset = sig->bitPosition >> 3;
        size_t length = (size_t)(sig->bitSize >> 3);

        changed = (boolean)(memcmp(&dst[offset], &src[offset], length) != 0);
        (void)memcpy(&dst[offset], &src[offset], length);
    } else {
        uint64 raw = Com_ReadSignalRaw(sig, src);

        changed = (boolean)(raw != Com_ReadSignalRaw(sig, dst));
        Com_WriteSignalRaw(sig, dst, raw);
    }
    return changed;
}

/* ------------------------------------------------------------------------- */
/* Filters                                                                    */
/* ------------------------------------------------------------------------- */

static boolean Com_EvalFilter(const Com_SignalType* sig, Com_SignalRamType* ram, uint64 raw)
{
    boolean retVal;
    const Com_FilterType* f = sig->filter;
    boolean               result = TRUE;

    if (f == NULL_PTR) {
        retVal = TRUE;
    } else {
        switch (f->algorithm) {
            case COM_FILTER_NEVER:
                result = FALSE;
                break;
            case COM_FILTER_MASKED_NEW_EQUALS_X:
                result = (boolean)((raw & f->mask) == f->x);
                break;
            case COM_FILTER_MASKED_NEW_DIFFERS_X:
                result = (boolean)((raw & f->mask) != f->x);
                break;
            case COM_FILTER_MASKED_NEW_DIFFERS_MASKED_OLD:
                result = (boolean)((raw & f->mask) != (ram->filterOld & f->mask));
                break;
            case COM_FILTER_NEW_IS_WITHIN:
            case COM_FILTER_NEW_IS_OUTSIDE: {
                boolean within;

                if (Com_IsSigned(sig->type) == TRUE) {
                    sint64 value = Com_SignExtend(raw, sig->bitSize);
                    within = (boolean)((value >= f->min) && (value <= f->max));
                } else {
                    within = (boolean)((raw >= (uint64)f->min) && (raw <= (uint64)f->max));
                }
                result = (f->algorithm == COM_FILTER_NEW_IS_WITHIN) ? within : (boolean)(within == FALSE);
                break;
            }
            case COM_FILTER_ONE_EVERY_N:
                result = (boolean)(ram->occurrence == f->offset);
                ram->occurrence++;
                if (ram->occurrence >= f->period) {
                    ram->occurrence = 0u;
                }
                break;
            case COM_FILTER_ALWAYS:
            default:
                result = TRUE;
                break;
        }
        retVal = result;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Notifications                                                              */
/* ------------------------------------------------------------------------- */

typedef enum {
    COM_NOTIFY_ACK = 0,
    COM_NOTIFY_ERROR,
    COM_NOTIFY_TIMEOUT
} Com_NotifyKindType;

static void Com_Call(Com_NotificationType fn)
{
    if (fn != NULL_PTR) {
        fn();
    }
}

/* Calls one kind of notification for every signal and signal group of a Tx I-PDU. */
static void Com_NotifyTxIpdu(const Com_IpduType* ipdu, Com_NotifyKindType kind)
{
    uint16 i;

    for (i = 0u; i < ipdu->numSignals; i++) {
        const Com_SignalType* sig = &Com_ConfigPtr->signals[ipdu->signals[i]];

        Com_Call((kind == COM_NOTIFY_ACK) ? sig->notification :
                 ((kind == COM_NOTIFY_ERROR) ? sig->errorNotification : sig->timeoutNotification));
    }
    for (i = 0u; i < ipdu->numSignalGroups; i++) {
        const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[ipdu->signalGroups[i]];

        Com_Call((kind == COM_NOTIFY_ACK) ? grp->notification :
                 ((kind == COM_NOTIFY_ERROR) ? grp->errorNotification : grp->timeoutNotification));
    }
}

/* Delivers the reception notifications recorded for an Rx I-PDU. */
static void Com_DeliverRxNotifications(const Com_IpduType* ipdu)
{
    uint16 i;
    uint8  flags;

    for (i = 0u; i < ipdu->numSignals; i++) {
        Com_SignalIdType      id  = ipdu->signals[i];
        const Com_SignalType* sig = &Com_ConfigPtr->signals[id];

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        flags = Com_SignalRam[id].flags;
        Com_SignalRam[id].flags = (uint8)(flags & (uint8)~(COM_FLAG_RX_UPDATED | COM_FLAG_RX_INVALID));
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        if ((flags & COM_FLAG_RX_INVALID) != 0u) {
            Com_Call(sig->invalidNotification);
        }
        if ((flags & COM_FLAG_RX_UPDATED) != 0u) {
            Com_Call(sig->notification);
        }
    }
    for (i = 0u; i < ipdu->numSignalGroups; i++) {
        Com_SignalGroupIdType      id  = ipdu->signalGroups[i];
        const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[id];

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        flags = Com_GroupRam[id].flags;
        Com_GroupRam[id].flags = 0u;
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        if ((flags & COM_FLAG_RX_INVALID) != 0u) {
            Com_Call(grp->invalidNotification);
        }
        if ((flags & COM_FLAG_RX_UPDATED) != 0u) {
            Com_Call(grp->notification);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* I-PDU helpers                                                              */
/* ------------------------------------------------------------------------- */

static const Com_TxModeType* Com_CurrentTxMode(const Com_IpduType* ipdu, const Com_IpduRamType* ram)
{
    return (ram->tms == TRUE) ? &ipdu->txModeTrue : &ipdu->txModeFalse;
}

/* Transmission mode selector: TRUE while any transmission mode condition is TRUE
 * (or when no signal of the I-PDU has a filter).                              */
static boolean Com_EvalTms(const Com_IpduType* ipdu)
{
    boolean retVal;
    boolean retDone = FALSE;
    boolean anyFilter = FALSE;
    uint16  i;

    for (i = 0u; (retDone == FALSE) && (i < ipdu->numSignals); i++) {
        Com_SignalIdType id = ipdu->signals[i];

        if (Com_ConfigPtr->signals[id].filter != NULL_PTR) {
            anyFilter = TRUE;
            if (Com_SignalRam[id].tmc == TRUE) {
                retVal = TRUE;
                retDone = TRUE;
            }
        }
    }
    if (retDone == FALSE) {
        uint16 k;

        for (i = 0u; (retDone == FALSE) && (i < ipdu->numSignalGroups); i++) {
            const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[ipdu->signalGroups[i]];

            for (k = 0u; (retDone == FALSE) && (k < grp->numGroupSignals); k++) {
                Com_SignalIdType id = grp->groupSignals[k];

                if (Com_ConfigPtr->signals[id].filter != NULL_PTR) {
                    anyFilter = TRUE;
                    if (Com_SignalRam[id].tmc == TRUE) {
                        retVal = TRUE;
                        retDone = TRUE;
                    }
                }
            }
        }
        if (retDone == FALSE) {
            retVal = (boolean)(anyFilter == FALSE);
        }
    }

    return retVal;
}

/* Applies a new transmission mode selector; the caller holds the exclusive area. */
static void Com_ApplyTms(const Com_IpduType* ipdu, Com_IpduRamType* ram, boolean tms, boolean useOffset)
{
    if (ram->tms == tms) {
        /* nothing to do */
    } else {
        const Com_TxModeType* mode;

        ram->tms = tms;
        mode     = Com_CurrentTxMode(ipdu, ram);
        ram->repetitionsLeft = 0u;

        if ((mode->mode == COM_TX_MODE_PERIODIC) || (mode->mode == COM_TX_MODE_MIXED)) {
            /* Explicit switches honour the time offset, switches caused by a signal
             * start the new cycle with the next main function (SWS_Com_00495).   */
            ram->periodTimer = (useOffset == TRUE) ? mode->timeOffset : 0u;
        }
        if ((useOffset == FALSE) && (mode->mode == COM_TX_MODE_DIRECT)) {
            ram->txRequest       = TRUE;        /* SWS_Com_00582 */
            ram->txRequestRepeat = TRUE;
        }
    }
}

static void Com_ClearUpdateBits(const Com_IpduType* ipdu)
{
    uint16 i;

    for (i = 0u; i < ipdu->numSignals; i++) {
        const Com_SignalType* sig = &Com_ConfigPtr->signals[ipdu->signals[i]];

        if (sig->updateBitPosition != COM_NO_UPDATE_BIT) {
            Com_SetBit(ipdu->buffer, sig->updateBitPosition, FALSE);
        }
    }
    for (i = 0u; i < ipdu->numSignalGroups; i++) {
        const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[ipdu->signalGroups[i]];

        if (grp->updateBitPosition != COM_NO_UPDATE_BIT) {
            Com_SetBit(ipdu->buffer, grp->updateBitPosition, FALSE);
        }
    }
}

/* Loads init values, filter states and (for Tx) the transmission mode of one I-PDU. */
static void Com_InitIpduData(uint16 ipduIdx)
{
    const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[ipduIdx];
    Com_IpduRamType*    ram  = &Com_IpduRam[ipduIdx];
    uint16              i;
    uint16              k;

    (void)memset(ipdu->buffer, (ipdu->direction == COM_SEND) ? (int)ipdu->unusedAreasDefault : 0,
                 (size_t)ipdu->length);

    for (i = 0u; i < ipdu->numSignals; i++) {
        Com_SignalIdType      id  = ipdu->signals[i];
        const Com_SignalType* sig = &Com_ConfigPtr->signals[id];

        Com_WriteInitValue(sig, ipdu->buffer);
        Com_SignalRam[id].filterOld  = (sig->type == COM_UINT8_N) ? 0u : Com_InitRaw(sig);
        Com_SignalRam[id].occurrence = 0u;
        Com_SignalRam[id].flags      = 0u;
        Com_SignalRam[id].dmTimer    = 0u;
        Com_SignalRam[id].tmc        = FALSE;
    }
    for (i = 0u; i < ipdu->numSignalGroups; i++) {
        Com_SignalGroupIdType      gid = ipdu->signalGroups[i];
        const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[gid];

        for (k = 0u; k < grp->numGroupSignals; k++) {
            Com_SignalIdType      id  = grp->groupSignals[k];
            const Com_SignalType* sig = &Com_ConfigPtr->signals[id];

            Com_WriteInitValue(sig, ipdu->buffer);
            Com_SignalRam[id].filterOld  = (sig->type == COM_UINT8_N) ? 0u : Com_InitRaw(sig);
            Com_SignalRam[id].occurrence = 0u;
            Com_SignalRam[id].flags      = 0u;
            Com_SignalRam[id].dmTimer    = 0u;
            Com_SignalRam[id].tmc        = FALSE;
        }
        Com_GroupRam[gid].flags   = 0u;
        Com_GroupRam[gid].dmTimer = 0u;
    }
    Com_ClearUpdateBits(ipdu);
    for (i = 0u; i < ipdu->numSignalGroups; i++) {
        const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[ipdu->signalGroups[i]];

        if (grp->shadowBuffer != NULL_PTR) {
            (void)memcpy(grp->shadowBuffer, ipdu->buffer, (size_t)ipdu->length);
        }
    }

    if (ipdu->direction == COM_SEND) {
        /* Initial transmission mode conditions are evaluated on the init values. */
        for (i = 0u; i < ipdu->numSignals; i++) {
            Com_SignalIdType      id  = ipdu->signals[i];
            const Com_SignalType* sig = &Com_ConfigPtr->signals[id];

            if ((sig->filter != NULL_PTR) && (sig->type != COM_UINT8_N)) {
                Com_SignalRam[id].tmc = Com_EvalFilter(sig, &Com_SignalRam[id], Com_InitRaw(sig));
            }
        }
        for (i = 0u; i < ipdu->numSignalGroups; i++) {
            const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[ipdu->signalGroups[i]];

            for (k = 0u; k < grp->numGroupSignals; k++) {
                Com_SignalIdType      id  = grp->groupSignals[k];
                const Com_SignalType* sig = &Com_ConfigPtr->signals[id];

                if ((sig->filter != NULL_PTR) && (sig->type != COM_UINT8_N)) {
                    Com_SignalRam[id].tmc = Com_EvalFilter(sig, &Com_SignalRam[id], Com_InitRaw(sig));
                }
            }
        }
        ram->tms = Com_EvalTms(ipdu);
    }
}

/* (Re)starts the timers of an I-PDU that becomes active. */
static void Com_StartIpdu(uint16 ipduIdx, boolean initialize)
{
    const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[ipduIdx];
    Com_IpduRamType*    ram  = &Com_IpduRam[ipduIdx];

    if (initialize == TRUE) {
        Com_InitIpduData(ipduIdx);
    }
    ram->periodTimer     = Com_CurrentTxMode(ipdu, ram)->timeOffset;
    ram->repetitionTimer = 0u;
    ram->repetitionsLeft = 0u;
    ram->mdtTimer        = 0u;
    ram->txTimeoutTimer  = 0u;
    ram->txRequest       = FALSE;
    ram->txRequestRepeat = FALSE;
    ram->sendDirect      = FALSE;
    ram->sendCyclic      = FALSE;
    ram->awaitingConf    = FALSE;
    ram->rxPending       = FALSE;
    ram->confPending     = FALSE;
    ram->confError       = FALSE;
    ram->active          = TRUE;
}

/* (Re)loads the reception deadline timers of an I-PDU with the first timeout. */
static void Com_StartRxDeadlineMonitoring(uint16 ipduIdx)
{
    const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[ipduIdx];
    uint16              i;

    for (i = 0u; i < ipdu->numSignals; i++) {
        Com_SignalIdType id = ipdu->signals[i];

        Com_SignalRam[id].dmTimer = (Com_ConfigPtr->signals[id].timeout > 0u)
                                        ? Com_ConfigPtr->signals[id].firstTimeout : 0u;
    }
    for (i = 0u; i < ipdu->numSignalGroups; i++) {
        Com_SignalGroupIdType id = ipdu->signalGroups[i];

        Com_GroupRam[id].dmTimer = (Com_ConfigPtr->signalGroups[id].timeout > 0u)
                                       ? Com_ConfigPtr->signalGroups[id].firstTimeout : 0u;
    }
}

static boolean Com_IpduInGroup(const Com_IpduType* ipdu, Com_IpduGroupIdType group)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < ipdu->numIpduGroups); i++) {
        if (ipdu->ipduGroups[i] == group) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* TRUE if at least one I-PDU group of the I-PDU has the given state set. */
static boolean Com_AnyGroupSet(const Com_IpduType* ipdu, const boolean* groupState)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < ipdu->numIpduGroups); i++) {
        if (groupState[ipdu->ipduGroups[i]] == TRUE) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* Hands the I-PDU to the PduR. */
static void Com_TransmitIpdu(uint16 ipduIdx, boolean cyclic)
{
    const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[ipduIdx];
    Com_IpduRamType*    ram  = &Com_IpduRam[ipduIdx];
    PduInfoType         info;

    info.SduDataPtr  = ipdu->buffer;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = ipdu->length;

    if ((ipdu->txCallout != NULL_PTR) && (ipdu->txCallout(ipduIdx, &info) == FALSE)) {
        /* the callout vetoed this transmission */
    } else {
        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        if ((ipdu->minimumDelayTime > 0u) &&
            ((cyclic == FALSE) || (Com_ConfigPtr->enableMdtForCyclicTransmission == TRUE))) {
            ram->mdtTimer = ipdu->minimumDelayTime;                 /* SWS_Com_00698 */
        }
        ram->awaitingConf = TRUE;
        if ((ipdu->txTimeout > 0u) && (ram->txTimeoutTimer == 0u)) {
            ram->txTimeoutTimer = ipdu->txTimeout;
        }
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        if (PduR_ComTransmit(ipdu->pduRHandleId, &info) == E_OK) {
            if (ipdu->clearUpdateBit == COM_CLEAR_UPDATE_BIT_TRANSMIT) {
                SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
                Com_ClearUpdateBits(ipdu);
                SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
            }
        } else {
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            ram->awaitingConf = FALSE;
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
            (void)Det_ReportRuntimeError(COM_MODULE_ID, 0u, COM_SID_MAIN_FUNCTION_TX, COM_E_SKIPPED_TRANSMISSION);
        }
    }
}

/* Requests a direct transmission according to a transfer property. */
static void Com_TriggerByProperty(uint16 ipduIdx, Com_TransferPropertyType property, boolean changed)
{
    const Com_IpduType* ipdu    = &Com_ConfigPtr->ipdus[ipduIdx];
    Com_IpduRamType*    ram     = &Com_IpduRam[ipduIdx];
    boolean             trigger = FALSE;
    boolean             repeat  = FALSE;

    switch (property) {
        case COM_TRIGGERED:                              trigger = TRUE;    repeat = TRUE;  break;
        case COM_TRIGGERED_ON_CHANGE:                    trigger = changed; repeat = TRUE;  break;
        case COM_TRIGGERED_WITHOUT_REPETITION:           trigger = TRUE;                    break;
        case COM_TRIGGERED_ON_CHANGE_WITHOUT_REPETITION: trigger = changed;                 break;
        case COM_PENDING:
        default:                                                                            break;
    }
    if (trigger == FALSE) {
        /* nothing to do */
    } else {
        Com_TxModeModeType mode;

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        mode = Com_CurrentTxMode(ipdu, ram)->mode;
        if ((mode == COM_TX_MODE_DIRECT) || (mode == COM_TX_MODE_MIXED)) {
            ram->txRequest = TRUE;
            if (repeat == TRUE) {
                ram->txRequestRepeat = TRUE;
            }
        }
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
    }
}

/* ------------------------------------------------------------------------- */
/* Parameter checks                                                           */
/* ------------------------------------------------------------------------- */

static const Com_SignalType* Com_GetSignal(Com_SignalIdType id, uint8 apiId, Com_IpduDirectionType direction)
{
    const Com_SignalType* retVal;
    const Com_SignalType* sig;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(apiId, COM_E_UNINIT);
        retVal = NULL_PTR;
    } else if (id >= Com_ConfigPtr->numSignals) {
        COM_DET_REPORT(apiId, COM_E_PARAM);
        retVal = NULL_PTR;
    } else {
        sig = &Com_ConfigPtr->signals[id];
        if (Com_ConfigPtr->ipdus[sig->ipduId].direction != direction) {
            COM_DET_REPORT(apiId, COM_E_PARAM);
            retVal = NULL_PTR;
        } else {
            (void)apiId;
            retVal = sig;
        }
    }

    return retVal;
}

static const Com_SignalGroupType* Com_GetGroup(Com_SignalGroupIdType id, uint8 apiId,
                                               Com_IpduDirectionType direction)
{
    const Com_SignalGroupType* retVal;
    const Com_SignalGroupType* grp;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(apiId, COM_E_UNINIT);
        retVal = NULL_PTR;
    } else if (id >= Com_ConfigPtr->numSignalGroups) {
        COM_DET_REPORT(apiId, COM_E_PARAM);
        retVal = NULL_PTR;
    } else {
        grp = &Com_ConfigPtr->signalGroups[id];
        if (Com_ConfigPtr->ipdus[grp->ipduId].direction != direction) {
            COM_DET_REPORT(apiId, COM_E_PARAM);
            retVal = NULL_PTR;
        } else {
            (void)apiId;
            retVal = grp;
        }
    }

    return retVal;
}

/* Structural validation of a configuration before it is accepted. */
static boolean Com_ConfigIsValid(const Com_ConfigType* config)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((config == NULL_PTR) ||
        (config->numIpdus > COM_MAX_IPDUS) || (config->numSignals > COM_MAX_SIGNALS) ||
        (config->numSignalGroups > COM_MAX_SIGNAL_GROUPS) || (config->numIpduGroups > COM_MAX_IPDU_GROUPS) ||
        ((config->numIpdus > 0u) && (config->ipdus == NULL_PTR)) ||
        ((config->numSignals > 0u) && (config->signals == NULL_PTR)) ||
        ((config->numSignalGroups > 0u) && (config->signalGroups == NULL_PTR)) ||
        ((config->numGwMappings > 0u) && (config->gwMappings == NULL_PTR))) {
        retVal = FALSE;
    } else {
        uint16 i;

        for (i = 0u; (retDone == FALSE) && (i < config->numSignals); i++) {
            const Com_SignalType* sig = &config->signals[i];

            if ((sig->ipduId >= config->numIpdus) || (sig->bitSize == 0u)) {
                retVal = FALSE;
                retDone = TRUE;
            } else {
                const Com_IpduType* ipdu;

                ipdu = &config->ipdus[sig->ipduId];
                if (sig->type == COM_UINT8_N) {
                    if (((sig->bitSize & 7u) != 0u) || ((sig->bitPosition & 7u) != 0u)) {
                        retVal = FALSE;
                        retDone = TRUE;
                    }
                } else if (sig->bitSize > 64u) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else {
                    /* nothing to do */
                }
                if (retDone == FALSE) {
                    if (Com_SignalLastByte(sig) >= ipdu->length) {
                        retVal = FALSE;
                        retDone = TRUE;
                    } else if ((sig->updateBitPosition != COM_NO_UPDATE_BIT) && ((sig->updateBitPosition >> 3) >= ipdu->length)) {
                        retVal = FALSE;
                        retDone = TRUE;
                    } else if ((sig->signalGroupId != COM_NO_SIGNAL_GROUP) && (sig->signalGroupId >= config->numSignalGroups)) {
                        retVal = FALSE;
                        retDone = TRUE;
                    } else if ((sig->filter != NULL_PTR) && (sig->filter->algorithm == COM_FILTER_ONE_EVERY_N) &&
                        (sig->filter->period == 0u)) {
                        retVal = FALSE;
                        retDone = TRUE;
                    } else {
                        /* nothing to do */
                    }
                }
            }
        }
        if (retDone == FALSE) {
            uint16 k;

            for (i = 0u; (retDone == FALSE) && (i < config->numSignalGroups); i++) {
                const Com_SignalGroupType* grp = &config->signalGroups[i];

                if ((grp->ipduId >= config->numIpdus) || (grp->groupSignals == NULL_PTR)) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else if ((grp->arrayAccess == FALSE) && (grp->shadowBuffer == NULL_PTR)) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else if ((grp->arrayAccess == TRUE) &&
                    (((uint32)grp->arrayStartByte + grp->arrayLength) > config->ipdus[grp->ipduId].length)) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else if ((grp->updateBitPosition != COM_NO_UPDATE_BIT) &&
                    ((grp->updateBitPosition >> 3) >= config->ipdus[grp->ipduId].length)) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else {
                    for (k = 0u; (retDone == FALSE) && (k < grp->numGroupSignals); k++) {
                        if ((grp->groupSignals[k] >= config->numSignals) ||
                            (config->signals[grp->groupSignals[k]].signalGroupId != i) ||
                            (config->signals[grp->groupSignals[k]].ipduId != grp->ipduId)) {
                            retVal = FALSE;
                            retDone = TRUE;
                        }
                    }
                }
            }
            if (retDone == FALSE) {
                for (i = 0u; (retDone == FALSE) && (i < config->numIpdus); i++) {
                    const Com_IpduType* ipdu = &config->ipdus[i];

                    if ((ipdu->buffer == NULL_PTR) || (ipdu->length == 0u)) {
                        retVal = FALSE;
                        retDone = TRUE;
                    } else {
                        for (k = 0u; (retDone == FALSE) && (k < ipdu->numSignals); k++) {
                            if ((ipdu->signals[k] >= config->numSignals) || (config->signals[ipdu->signals[k]].ipduId != i) ||
                                (config->signals[ipdu->signals[k]].signalGroupId != COM_NO_SIGNAL_GROUP)) {
                                retVal = FALSE;
                                retDone = TRUE;
                            }
                        }
                        if (retDone == FALSE) {
                            for (k = 0u; (retDone == FALSE) && (k < ipdu->numSignalGroups); k++) {
                                if ((ipdu->signalGroups[k] >= config->numSignalGroups) ||
                                    (config->signalGroups[ipdu->signalGroups[k]].ipduId != i)) {
                                    retVal = FALSE;
                                    retDone = TRUE;
                                }
                            }
                            if (retDone == FALSE) {
                                for (k = 0u; (retDone == FALSE) && (k < ipdu->numIpduGroups); k++) {
                                    if (ipdu->ipduGroups[k] >= config->numIpduGroups) {
                                        retVal = FALSE;
                                        retDone = TRUE;
                                    }
                                }
                            }
                        }
                    }
                }
                if (retDone == FALSE) {
                    for (i = 0u; (retDone == FALSE) && (i < config->numGwMappings); i++) {
                        if ((config->gwMappings[i].source >= config->numSignals) ||
                            (config->gwMappings[i].destination >= config->numSignals)) {
                            retVal = FALSE;
                            retDone = TRUE;
                        }
                    }
                    if (retDone == FALSE) {
                        retVal = TRUE;
                    }
                }
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Initialisation and I-PDU group control                                     */
/* ------------------------------------------------------------------------- */

void Com_Init(const Com_ConfigType* config)
{
    Com_Status = COM_UNINIT;
    if (Com_ConfigIsValid(config) == FALSE) {
        COM_DET_REPORT(COM_SID_INIT, COM_E_INIT_FAILED);
    } else {
        uint16 i;

        Com_ConfigPtr = config;

        for (i = 0u; i < COM_ARRAY_SIZE(COM_MAX_IPDU_GROUPS); i++) {
            Com_IpduGroupStarted[i] = FALSE;
            Com_IpduGroupDm[i]      = FALSE;
        }
        for (i = 0u; i < config->numIpdus; i++) {
            (void)memset(&Com_IpduRam[i], 0, sizeof(Com_IpduRam[i]));
            Com_InitIpduData(i);
            if (config->ipdus[i].numIpduGroups == 0u) {
                /* I-PDUs outside of any group are permanently started and monitored. */
                Com_StartIpdu(i, FALSE);
                if (config->ipdus[i].direction == COM_RECEIVE) {
                    Com_IpduRam[i].dmEnabled = TRUE;
                    Com_StartRxDeadlineMonitoring(i);
                }
            }
        }
        Com_Status = COM_INIT;
    }
}

void Com_DeInit(void)
{
    if (Com_Status != COM_INIT) {
        /* nothing to do */
    } else {
        uint16 i;

        for (i = 0u; i < Com_ConfigPtr->numIpdus; i++) {
            Com_IpduRam[i].active    = FALSE;
            Com_IpduRam[i].dmEnabled = FALSE;
        }
        for (i = 0u; i < COM_ARRAY_SIZE(COM_MAX_IPDU_GROUPS); i++) {
            Com_IpduGroupStarted[i] = FALSE;
            Com_IpduGroupDm[i]      = FALSE;
        }
        Com_Status = COM_UNINIT;
    }
}

void Com_IpduGroupStart(Com_IpduGroupIdType IpduGroupId, boolean initialize)
{
    uint16 i;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_IPDU_GROUP_START, COM_E_UNINIT);
    } else if (IpduGroupId >= Com_ConfigPtr->numIpduGroups) {
        COM_DET_REPORT(COM_SID_IPDU_GROUP_START, COM_E_PARAM);
    } else {
        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        Com_IpduGroupStarted[IpduGroupId] = TRUE;
        for (i = 0u; i < Com_ConfigPtr->numIpdus; i++) {
            const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[i];

            if ((Com_IpduInGroup(ipdu, IpduGroupId) == TRUE) && (Com_IpduRam[i].active == FALSE)) {
                Com_StartIpdu(i, initialize);
                if ((ipdu->direction == COM_RECEIVE) && (Com_IpduRam[i].dmEnabled == TRUE)) {
                    Com_StartRxDeadlineMonitoring(i);
                }
            }
        }
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
    }
}

void Com_IpduGroupStop(Com_IpduGroupIdType IpduGroupId)
{
    uint16 i;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_IPDU_GROUP_STOP, COM_E_UNINIT);
    } else if (IpduGroupId >= Com_ConfigPtr->numIpduGroups) {
        COM_DET_REPORT(COM_SID_IPDU_GROUP_STOP, COM_E_PARAM);
    } else {
        Com_IpduGroupStarted[IpduGroupId] = FALSE;
        for (i = 0u; i < Com_ConfigPtr->numIpdus; i++) {
            const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[i];
            Com_IpduRamType*    ram  = &Com_IpduRam[i];
            boolean             outstanding = FALSE;

            if ((Com_IpduInGroup(ipdu, IpduGroupId) == FALSE) || (ram->active == FALSE) ||
                (Com_AnyGroupSet(ipdu, Com_IpduGroupStarted) == TRUE)) {
                continue;
            }
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            ram->active = FALSE;
            outstanding = (boolean)((ipdu->direction == COM_SEND) &&
                                    ((ram->awaitingConf == TRUE) || (ram->txRequest == TRUE) ||
                                     (ram->sendDirect == TRUE) || (ram->repetitionsLeft > 0u)));
            ram->awaitingConf    = FALSE;
            ram->txRequest       = FALSE;
            ram->txRequestRepeat = FALSE;
            ram->sendDirect      = FALSE;
            ram->sendCyclic      = FALSE;
            ram->repetitionsLeft = 0u;
            ram->txTimeoutTimer  = 0u;
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

            if (outstanding == TRUE) {
                Com_NotifyTxIpdu(ipdu, COM_NOTIFY_ERROR);           /* SWS_Com_00479 */
            }
        }
    }
}

/* Recomputes the deadline monitoring state of all I-PDUs of a group. */
static void Com_UpdateReceptionDm(Com_IpduGroupIdType group)
{
    uint16 i;

    for (i = 0u; i < Com_ConfigPtr->numIpdus; i++) {
        const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[i];

        if ((ipdu->direction == COM_RECEIVE) && (Com_IpduInGroup(ipdu, group) == TRUE)) {
            boolean enabled = Com_AnyGroupSet(ipdu, Com_IpduGroupDm);

            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            if ((enabled == TRUE) && (Com_IpduRam[i].dmEnabled == FALSE)) {
                Com_StartRxDeadlineMonitoring(i);               /* SWS_Com_00224 */
            }
            Com_IpduRam[i].dmEnabled = enabled;
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
        }
    }
}

void Com_EnableReceptionDM(Com_IpduGroupIdType IpduGroupId)
{
    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_ENABLE_RECEPTION_DM, COM_E_UNINIT);
    } else if (IpduGroupId >= Com_ConfigPtr->numIpduGroups) {
        COM_DET_REPORT(COM_SID_ENABLE_RECEPTION_DM, COM_E_PARAM);
    } else {
        Com_IpduGroupDm[IpduGroupId] = TRUE;
        Com_UpdateReceptionDm(IpduGroupId);
    }
}

void Com_DisableReceptionDM(Com_IpduGroupIdType IpduGroupId)
{
    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_DISABLE_RECEPTION_DM, COM_E_UNINIT);
    } else if (IpduGroupId >= Com_ConfigPtr->numIpduGroups) {
        COM_DET_REPORT(COM_SID_DISABLE_RECEPTION_DM, COM_E_PARAM);
    } else {
        Com_IpduGroupDm[IpduGroupId] = FALSE;
        Com_UpdateReceptionDm(IpduGroupId);
    }
}

Com_StatusType Com_GetStatus(void)
{
    return Com_Status;
}

void Com_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        COM_DET_REPORT(COM_SID_GET_VERSION_INFO, COM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = COM_VENDOR_ID;
        versioninfo->moduleID         = COM_MODULE_ID;
        versioninfo->sw_major_version = COM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = COM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = COM_SW_PATCH_VERSION;
    }
}

/* ------------------------------------------------------------------------- */
/* Transmission API                                                           */
/* ------------------------------------------------------------------------- */

/* Common part of Com_SendSignal, Com_InvalidateSignal and the signal gateway:
 * `raw` is used for scalar signals, `bytes` for uint8[n] signals.             */
static uint8 Com_SendInternal(Com_SignalIdType SignalId, const Com_SignalType* sig, uint64 raw,
                              const uint8* bytes)
{
    uint8 retVal;
    const Com_IpduType* ipdu    = &Com_ConfigPtr->ipdus[sig->ipduId];
    Com_IpduRamType*    ram     = &Com_IpduRam[sig->ipduId];
    Com_SignalRamType*  sram    = &Com_SignalRam[SignalId];

    if (sig->signalGroupId != COM_NO_SIGNAL_GROUP) {
        /* Group signal: only the shadow buffer is updated (SWS_Com_00050). */
        const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[sig->signalGroupId];

        if (grp->shadowBuffer == NULL_PTR) {
            COM_DET_REPORT(COM_SID_SEND_SIGNAL, COM_E_PARAM);
            retVal = COM_SERVICE_NOT_AVAILABLE;
        } else {
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            if (sig->type == COM_UINT8_N) {
                (void)memcpy(&grp->shadowBuffer[sig->bitPosition >> 3], bytes, (size_t)(sig->bitSize >> 3));
            } else {
                Com_WriteSignalRaw(sig, grp->shadowBuffer, raw);
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
            retVal = (ram->active == TRUE) ? (uint8)E_OK : (uint8)COM_SERVICE_NOT_AVAILABLE;
        }
    } else {
        boolean active;
        boolean changed;

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        if (sig->type == COM_UINT8_N) {
            uint8* dst = &ipdu->buffer[sig->bitPosition >> 3];

            changed = (boolean)(memcmp(dst, bytes, (size_t)(sig->bitSize >> 3)) != 0);
            (void)memcpy(dst, bytes, (size_t)(sig->bitSize >> 3));
        } else {
            uint64 masked = raw & Com_MaskOf(sig->bitSize);

            changed = (boolean)(masked != Com_ReadSignalRaw(sig, ipdu->buffer));
            Com_WriteSignalRaw(sig, ipdu->buffer, masked);
            if (sig->filter != NULL_PTR) {
                sram->tmc       = Com_EvalFilter(sig, sram, masked);
                sram->filterOld = masked;
                Com_ApplyTms(ipdu, ram, Com_EvalTms(ipdu), FALSE);
            }
        }
        if (sig->updateBitPosition != COM_NO_UPDATE_BIT) {
            Com_SetBit(ipdu->buffer, sig->updateBitPosition, TRUE);
        }
        active = ram->active;
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        if (active == FALSE) {
            retVal = COM_SERVICE_NOT_AVAILABLE;       /* the value is stored nevertheless (SWS_Com_00334) */
        } else {
            Com_TriggerByProperty(sig->ipduId, sig->transferProperty, changed);
            retVal = E_OK;
        }
    }

    return retVal;
}

uint8 Com_SendSignal(Com_SignalIdType SignalId, const void* SignalDataPtr)
{
    uint8 retVal;
    const Com_SignalType* sig = Com_GetSignal(SignalId, COM_SID_SEND_SIGNAL, COM_SEND);

    if (sig == NULL_PTR) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (SignalDataPtr == NULL_PTR) {
        COM_DET_REPORT(COM_SID_SEND_SIGNAL, COM_E_PARAM_POINTER);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        retVal = Com_SendInternal(SignalId, sig, Com_LoadValue(sig->type, SignalDataPtr),
                                (const uint8*)SignalDataPtr);
    }

    return retVal;
}

uint8 Com_InvalidateSignal(Com_SignalIdType SignalId)
{
    uint8 retVal;
    const Com_SignalType* sig = Com_GetSignal(SignalId, COM_SID_INVALIDATE_SIGNAL, COM_SEND);

    if ((sig == NULL_PTR) || (sig->invalidValue == NULL_PTR)) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        retVal = Com_SendInternal(SignalId, sig, Com_LoadValue(sig->type, sig->invalidValue),
                                (const uint8*)sig->invalidValue);
    }

    return retVal;
}

/* Evaluates the transmission mode conditions of all group signals from the I-PDU buffer. */
static void Com_EvalGroupTmc(const Com_SignalGroupType* grp, const Com_IpduType* ipdu, Com_IpduRamType* ram)
{
    boolean anyFilter = FALSE;
    uint16  k;

    for (k = 0u; k < grp->numGroupSignals; k++) {
        Com_SignalIdType      id  = grp->groupSignals[k];
        const Com_SignalType* sig = &Com_ConfigPtr->signals[id];

        if ((sig->filter != NULL_PTR) && (sig->type != COM_UINT8_N)) {
            uint64 raw = Com_ReadSignalRaw(sig, ipdu->buffer);

            Com_SignalRam[id].tmc       = Com_EvalFilter(sig, &Com_SignalRam[id], raw);
            Com_SignalRam[id].filterOld = raw;
            anyFilter = TRUE;
        }
    }
    if (anyFilter == TRUE) {
        Com_ApplyTms(ipdu, ram, Com_EvalTms(ipdu), FALSE);
    }
}

uint8 Com_SendSignalGroup(Com_SignalGroupIdType SignalGroupId)
{
    uint8 retVal;
    const Com_SignalGroupType* grp = Com_GetGroup(SignalGroupId, COM_SID_SEND_SIGNAL_GROUP, COM_SEND);
    const Com_IpduType*        ipdu;
    Com_IpduRamType*           ram;
    boolean                    changed = FALSE;
    boolean                    active;
    uint16                     k;

    if (grp == NULL_PTR) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (grp->shadowBuffer == NULL_PTR) {
        COM_DET_REPORT(COM_SID_SEND_SIGNAL_GROUP, COM_E_PARAM);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        ipdu = &Com_ConfigPtr->ipdus[grp->ipduId];
        ram  = &Com_IpduRam[grp->ipduId];

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        for (k = 0u; k < grp->numGroupSignals; k++) {
            if (Com_CopySignal(&Com_ConfigPtr->signals[grp->groupSignals[k]], ipdu->buffer, grp->shadowBuffer) == TRUE) {
                changed = TRUE;
            }
        }
        if (grp->updateBitPosition != COM_NO_UPDATE_BIT) {
            Com_SetBit(ipdu->buffer, grp->updateBitPosition, TRUE);
        }
        Com_EvalGroupTmc(grp, ipdu, ram);
        active = ram->active;
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        if (active == FALSE) {
            retVal = COM_SERVICE_NOT_AVAILABLE;
        } else {
            Com_TriggerByProperty(grp->ipduId, grp->transferProperty, changed);
            retVal = E_OK;
        }
    }

    return retVal;
}

uint8 Com_SendSignalGroupArray(Com_SignalGroupIdType SignalGroupId, const uint8* SignalGroupArrayPtr)
{
    uint8 retVal;
    const Com_SignalGroupType* grp = Com_GetGroup(SignalGroupId, COM_SID_SEND_SIGNAL_GROUP_ARRAY, COM_SEND);
    const Com_IpduType*        ipdu;
    Com_IpduRamType*           ram;
    boolean                    changed;
    boolean                    active;

    if (grp == NULL_PTR) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (SignalGroupArrayPtr == NULL_PTR) {
        COM_DET_REPORT(COM_SID_SEND_SIGNAL_GROUP_ARRAY, COM_E_PARAM_POINTER);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (grp->arrayAccess == FALSE) {
        COM_DET_REPORT(COM_SID_SEND_SIGNAL_GROUP_ARRAY, COM_E_PARAM);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        ipdu = &Com_ConfigPtr->ipdus[grp->ipduId];
        ram  = &Com_IpduRam[grp->ipduId];

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        changed = (boolean)(memcmp(&ipdu->buffer[grp->arrayStartByte], SignalGroupArrayPtr,
                                   (size_t)grp->arrayLength) != 0);
        (void)memcpy(&ipdu->buffer[grp->arrayStartByte], SignalGroupArrayPtr, (size_t)grp->arrayLength);
        if (grp->updateBitPosition != COM_NO_UPDATE_BIT) {
            Com_SetBit(ipdu->buffer, grp->updateBitPosition, TRUE);
        }
        Com_EvalGroupTmc(grp, ipdu, ram);
        active = ram->active;
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        if (active == FALSE) {
            retVal = COM_SERVICE_NOT_AVAILABLE;
        } else {
            Com_TriggerByProperty(grp->ipduId, grp->transferProperty, changed);
            retVal = E_OK;
        }
    }

    return retVal;
}

uint8 Com_InvalidateSignalGroup(Com_SignalGroupIdType SignalGroupId)
{
    uint8 retVal;
    const Com_SignalGroupType* grp = Com_GetGroup(SignalGroupId, COM_SID_INVALIDATE_SIGNAL_GROUP, COM_SEND);
    boolean                    any = FALSE;

    if ((grp == NULL_PTR) || (grp->shadowBuffer == NULL_PTR)) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        uint16 k;

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        for (k = 0u; k < grp->numGroupSignals; k++) {
            const Com_SignalType* sig = &Com_ConfigPtr->signals[grp->groupSignals[k]];

            if (sig->invalidValue != NULL_PTR) {
                any = TRUE;
                if (sig->type == COM_UINT8_N) {
                    (void)memcpy(&grp->shadowBuffer[sig->bitPosition >> 3], sig->invalidValue,
                                 (size_t)(sig->bitSize >> 3));
                } else {
                    Com_WriteSignalRaw(sig, grp->shadowBuffer, Com_LoadValue(sig->type, sig->invalidValue));
                }
            }
        }
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
        if (any == FALSE) {
            retVal = COM_SERVICE_NOT_AVAILABLE;
        } else {
            retVal = Com_SendSignalGroup(SignalGroupId);
        }
    }

    return retVal;
}

Std_ReturnType Com_TriggerIPDUSend(PduIdType PduId)
{
    Std_ReturnType retVal;
    Com_IpduRamType* ram;
    boolean          sendNow;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_TRIGGER_IPDU_SEND, COM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((PduId >= Com_ConfigPtr->numIpdus) || (Com_ConfigPtr->ipdus[PduId].direction != COM_SEND)) {
        COM_DET_REPORT(COM_SID_TRIGGER_IPDU_SEND, COM_E_PARAM);
        retVal = E_NOT_OK;
    } else {
        ram = &Com_IpduRam[PduId];
        if (ram->active == FALSE) {
            retVal = E_NOT_OK;
        } else {
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            sendNow = (boolean)(ram->mdtTimer == 0u);
            if (sendNow == FALSE) {
                ram->sendDirect = TRUE;                 /* sent by the main function once the MDT elapsed */
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
            if (sendNow == TRUE) {
                Com_TransmitIpdu(PduId, FALSE);
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

void Com_SwitchIpduTxMode(PduIdType PduId, boolean Mode)
{
    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_SWITCH_IPDU_TX_MODE, COM_E_UNINIT);
    } else if ((PduId >= Com_ConfigPtr->numIpdus) || (Com_ConfigPtr->ipdus[PduId].direction != COM_SEND)) {
        COM_DET_REPORT(COM_SID_SWITCH_IPDU_TX_MODE, COM_E_PARAM);
    } else {
        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        Com_ApplyTms(&Com_ConfigPtr->ipdus[PduId], &Com_IpduRam[PduId], (boolean)(Mode != FALSE), TRUE);
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
    }
}

/* ------------------------------------------------------------------------- */
/* Reception API                                                              */
/* ------------------------------------------------------------------------- */

uint8 Com_ReceiveSignal(Com_SignalIdType SignalId, void* SignalDataPtr)
{
    uint8 retVal;
    const Com_SignalType* sig = Com_GetSignal(SignalId, COM_SID_RECEIVE_SIGNAL, COM_RECEIVE);
    const uint8*          source;

    if (sig == NULL_PTR) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (SignalDataPtr == NULL_PTR) {
        COM_DET_REPORT(COM_SID_RECEIVE_SIGNAL, COM_E_PARAM_POINTER);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        source = Com_ConfigPtr->ipdus[sig->ipduId].buffer;
        if ((sig->signalGroupId != COM_NO_SIGNAL_GROUP) &&
            (Com_ConfigPtr->signalGroups[sig->signalGroupId].shadowBuffer != NULL_PTR)) {
            source = Com_ConfigPtr->signalGroups[sig->signalGroupId].shadowBuffer;
        }

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        if (sig->type == COM_UINT8_N) {
            (void)memcpy(SignalDataPtr, &source[sig->bitPosition >> 3], (size_t)(sig->bitSize >> 3));
        } else {
            Com_StoreValue(sig->type, sig->bitSize, Com_ReadSignalRaw(sig, source), SignalDataPtr);
        }
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        retVal = (Com_IpduRam[sig->ipduId].active == TRUE) ? (uint8)E_OK : (uint8)COM_SERVICE_NOT_AVAILABLE;
    }

    return retVal;
}

uint8 Com_ReceiveSignalGroup(Com_SignalGroupIdType SignalGroupId)
{
    uint8 retVal;
    const Com_SignalGroupType* grp = Com_GetGroup(SignalGroupId, COM_SID_RECEIVE_SIGNAL_GROUP, COM_RECEIVE);
    const Com_IpduType*        ipdu;
    uint16                     k;

    if (grp == NULL_PTR) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (grp->shadowBuffer == NULL_PTR) {
        COM_DET_REPORT(COM_SID_RECEIVE_SIGNAL_GROUP, COM_E_PARAM);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        ipdu = &Com_ConfigPtr->ipdus[grp->ipduId];

        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        for (k = 0u; k < grp->numGroupSignals; k++) {
            (void)Com_CopySignal(&Com_ConfigPtr->signals[grp->groupSignals[k]], grp->shadowBuffer, ipdu->buffer);
        }
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        retVal = (Com_IpduRam[grp->ipduId].active == TRUE) ? (uint8)E_OK : (uint8)COM_SERVICE_NOT_AVAILABLE;
    }

    return retVal;
}

uint8 Com_ReceiveSignalGroupArray(Com_SignalGroupIdType SignalGroupId, uint8* SignalGroupArrayPtr)
{
    uint8 retVal;
    const Com_SignalGroupType* grp = Com_GetGroup(SignalGroupId, COM_SID_RECEIVE_SIGNAL_GROUP_ARRAY, COM_RECEIVE);

    if (grp == NULL_PTR) {
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (SignalGroupArrayPtr == NULL_PTR) {
        COM_DET_REPORT(COM_SID_RECEIVE_SIGNAL_GROUP_ARRAY, COM_E_PARAM_POINTER);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else if (grp->arrayAccess == FALSE) {
        COM_DET_REPORT(COM_SID_RECEIVE_SIGNAL_GROUP_ARRAY, COM_E_PARAM);
        retVal = COM_SERVICE_NOT_AVAILABLE;
    } else {
        SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
        (void)memcpy(SignalGroupArrayPtr, &Com_ConfigPtr->ipdus[grp->ipduId].buffer[grp->arrayStartByte],
                     (size_t)grp->arrayLength);
        SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

        retVal = (Com_IpduRam[grp->ipduId].active == TRUE) ? (uint8)E_OK : (uint8)COM_SERVICE_NOT_AVAILABLE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Reception processing                                                       */
/* ------------------------------------------------------------------------- */

/* Update-bit evaluation: a bit that was not received counts as set (SWS_Com_00794). */
static boolean Com_RxIsUpdated(uint32 updateBitPosition, const PduInfoType* info)
{
    boolean retVal;

    if ((updateBitPosition == COM_NO_UPDATE_BIT) || ((updateBitPosition >> 3) >= info->SduLength)) {
        retVal = TRUE;
    } else {
        retVal = Com_GetBit(info->SduDataPtr, updateBitPosition);
    }

    return retVal;
}

/* Takes one plain signal from a received PDU; the caller holds the exclusive area. */
static void Com_RxProcessSignal(Com_SignalIdType id, const Com_IpduType* ipdu, const PduInfoType* info)
{
    boolean retDone = FALSE;
    const Com_SignalType* sig  = &Com_ConfigPtr->signals[id];
    Com_SignalRamType*    sram = &Com_SignalRam[id];
    uint64                raw;

    if (Com_SignalLastByte(sig) >= info->SduLength) {
        /* not completely received (SWS_Com_00574) */
    } else if (Com_RxIsUpdated(sig->updateBitPosition, info) == FALSE) {
        /* nothing to do */
    } else {
        if (sig->timeout > 0u) {
            sram->dmTimer = sig->timeout;                   /* restart deadline monitoring */
        }
        if (sig->type == COM_UINT8_N) {
            (void)memcpy(&ipdu->buffer[sig->bitPosition >> 3], &info->SduDataPtr[sig->bitPosition >> 3],
                         (size_t)(sig->bitSize >> 3));
            sram->flags |= (uint8)(COM_FLAG_RX_UPDATED | COM_FLAG_GW_UPDATED);
        } else {
            raw = Com_ReadSignalRaw(sig, info->SduDataPtr);
            if ((sig->invalidValue != NULL_PTR) &&
                (raw == (Com_LoadValue(sig->type, sig->invalidValue) & Com_MaskOf(sig->bitSize)))) {
                if (sig->invalidAction == COM_INVALID_ACTION_NOTIFY) {
                    sram->flags |= COM_FLAG_RX_INVALID;         /* SWS_Com_00680: value is not stored */
                    retDone = TRUE;
                } else {
                    raw = Com_InitRaw(sig);                         /* SWS_Com_00681 */
                }
            } else if (sig->filter != NULL_PTR) {
                if (Com_EvalFilter(sig, sram, raw) == FALSE) {
                    /* filtered out */
                    retDone = TRUE;
                } else {
                    sram->filterOld = raw;
                }
            } else {
                /* nothing to do */
            }
            if (retDone == FALSE) {
                Com_WriteSignalRaw(sig, ipdu->buffer, raw);
                sram->flags |= (uint8)(COM_FLAG_RX_UPDATED | COM_FLAG_GW_UPDATED);
            }
        }
    }
}

/* Takes one signal group from a received PDU; the caller holds the exclusive area. */
static void Com_RxProcessGroup(Com_SignalGroupIdType id, const Com_IpduType* ipdu, const PduInfoType* info)
{
    boolean retDone = FALSE;
    const Com_SignalGroupType* grp  = &Com_ConfigPtr->signalGroups[id];
    Com_GroupRamType*          gram = &Com_GroupRam[id];
    boolean                    invalid = FALSE;
    Com_DataInvalidActionType  action  = COM_INVALID_ACTION_NOTIFY;
    uint16                     k;

    /* A signal group is only taken over as a whole. */
    if (grp->arrayAccess == TRUE) {
        if (((uint32)grp->arrayStartByte + grp->arrayLength) > info->SduLength) {
            retDone = TRUE;
        }
    } else {
        for (k = 0u; (retDone == FALSE) && (k < grp->numGroupSignals); k++) {
            if (Com_SignalLastByte(&Com_ConfigPtr->signals[grp->groupSignals[k]]) >= info->SduLength) {
                retDone = TRUE;
            }
        }
    }
    if (retDone == FALSE) {
        if (Com_RxIsUpdated(grp->updateBitPosition, info) == FALSE) {
            /* nothing to do */
        } else {
            if (grp->timeout > 0u) {
                gram->dmTimer = grp->timeout;
            }

            for (k = 0u; k < grp->numGroupSignals; k++) {
                const Com_SignalType* sig = &Com_ConfigPtr->signals[grp->groupSignals[k]];

                if ((sig->invalidValue != NULL_PTR) && (sig->type != COM_UINT8_N) &&
                    (Com_ReadSignalRaw(sig, info->SduDataPtr) ==
                     (Com_LoadValue(sig->type, sig->invalidValue) & Com_MaskOf(sig->bitSize)))) {
                    invalid = TRUE;
                    action  = sig->invalidAction;
                    break;
                }
            }
            if ((invalid == TRUE) && (action == COM_INVALID_ACTION_NOTIFY)) {
                gram->flags |= COM_FLAG_RX_INVALID;             /* SWS_Com_00682: group is not stored */
            } else {
                if (invalid == TRUE) {
                    for (k = 0u; k < grp->numGroupSignals; k++) {   /* SWS_Com_00683: replace the whole group */
                        Com_WriteInitValue(&Com_ConfigPtr->signals[grp->groupSignals[k]], ipdu->buffer);
                    }
                } else if (grp->arrayAccess == TRUE) {
                    (void)memcpy(&ipdu->buffer[grp->arrayStartByte], &info->SduDataPtr[grp->arrayStartByte],
                                 (size_t)grp->arrayLength);
                } else {
                    for (k = 0u; k < grp->numGroupSignals; k++) {
                        (void)Com_CopySignal(&Com_ConfigPtr->signals[grp->groupSignals[k]], ipdu->buffer, info->SduDataPtr);
                    }
                }
                gram->flags |= COM_FLAG_RX_UPDATED;
                for (k = 0u; k < grp->numGroupSignals; k++) {
                    Com_SignalRam[grp->groupSignals[k]].flags |= COM_FLAG_GW_UPDATED;
                }
            }
        }
    }
}

void Com_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    const Com_IpduType* ipdu;
    Com_IpduRamType*    ram;
    uint16              i;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_RX_INDICATION, COM_E_UNINIT);
    } else if ((RxPduId >= Com_ConfigPtr->numIpdus) || (Com_ConfigPtr->ipdus[RxPduId].direction != COM_RECEIVE)) {
        COM_DET_REPORT(COM_SID_RX_INDICATION, COM_E_PARAM);
    } else if ((PduInfoPtr == NULL_PTR) || (PduInfoPtr->SduDataPtr == NULL_PTR)) {
        COM_DET_REPORT(COM_SID_RX_INDICATION, COM_E_PARAM_POINTER);
    } else {
        ipdu = &Com_ConfigPtr->ipdus[RxPduId];
        ram  = &Com_IpduRam[RxPduId];
        if (ram->active == FALSE) {
            /* stopped I-PDUs are ignored (SWS_Com_00684) */
        } else if ((ipdu->rxCallout != NULL_PTR) && (ipdu->rxCallout(RxPduId, PduInfoPtr) == FALSE)) {
            /* nothing to do */
        } else {
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            for (i = 0u; i < ipdu->numSignals; i++) {
                Com_RxProcessSignal(ipdu->signals[i], ipdu, PduInfoPtr);
            }
            for (i = 0u; i < ipdu->numSignalGroups; i++) {
                Com_RxProcessGroup(ipdu->signalGroups[i], ipdu, PduInfoPtr);
            }
            if (ipdu->signalProcessing == COM_DEFERRED) {
                ram->rxPending = TRUE;
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

            if (ipdu->signalProcessing == COM_IMMEDIATE) {
                Com_DeliverRxNotifications(ipdu);
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Transmission callbacks                                                     */
/* ------------------------------------------------------------------------- */

void Com_TxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    const Com_IpduType* ipdu;
    Com_IpduRamType*    ram;
    boolean             notifyAck   = FALSE;
    boolean             notifyError = FALSE;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_TX_CONFIRMATION, COM_E_UNINIT);
    } else if ((TxPduId >= Com_ConfigPtr->numIpdus) || (Com_ConfigPtr->ipdus[TxPduId].direction != COM_SEND)) {
        COM_DET_REPORT(COM_SID_TX_CONFIRMATION, COM_E_PARAM);
    } else {
        ipdu = &Com_ConfigPtr->ipdus[TxPduId];
        ram  = &Com_IpduRam[TxPduId];
        if (ram->active == FALSE) {
            /* nothing to do */
        } else {
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            ram->awaitingConf = FALSE;
            if (result == E_OK) {
                if (ram->mdtTimer > 0u) {
                    ram->mdtTimer = ipdu->minimumDelayTime;             /* SWS_Com_00469 */
                }
                if (ipdu->clearUpdateBit == COM_CLEAR_UPDATE_BIT_CONFIRMATION) {
                    Com_ClearUpdateBits(ipdu);
                }
                /* An n-times transmission is acknowledged with its last repetition. */
                if ((ram->repetitionsLeft == 0u) && (ram->txRequest == FALSE) && (ram->sendDirect == FALSE)) {
                    ram->txTimeoutTimer = 0u;
                    if (ipdu->signalProcessing == COM_DEFERRED) {
                        ram->confPending = TRUE;
                    } else {
                        notifyAck = TRUE;
                    }
                }
            } else if (ipdu->signalProcessing == COM_DEFERRED) {
                ram->confError = TRUE;
            } else {
                notifyError = TRUE;
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

            if (notifyAck == TRUE) {
                Com_NotifyTxIpdu(ipdu, COM_NOTIFY_ACK);
            }
            if (notifyError == TRUE) {
                Com_NotifyTxIpdu(ipdu, COM_NOTIFY_ERROR);
            }
        }
    }
}

Std_ReturnType Com_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    const Com_IpduType* ipdu;

    if (Com_Status != COM_INIT) {
        COM_DET_REPORT(COM_SID_TRIGGER_TRANSMIT, COM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((TxPduId >= Com_ConfigPtr->numIpdus) || (Com_ConfigPtr->ipdus[TxPduId].direction != COM_SEND)) {
        COM_DET_REPORT(COM_SID_TRIGGER_TRANSMIT, COM_E_PARAM);
        retVal = E_NOT_OK;
    } else if ((PduInfoPtr == NULL_PTR) || (PduInfoPtr->SduDataPtr == NULL_PTR)) {
        COM_DET_REPORT(COM_SID_TRIGGER_TRANSMIT, COM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        ipdu = &Com_ConfigPtr->ipdus[TxPduId];
        if (PduInfoPtr->SduLength < ipdu->length) {
            retVal = E_NOT_OK;                                /* SWS_Com_00475: buffer too small */
        } else {
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            (void)memcpy(PduInfoPtr->SduDataPtr, ipdu->buffer, (size_t)ipdu->length);
            PduInfoPtr->SduLength = ipdu->length;
            if (ipdu->clearUpdateBit == COM_CLEAR_UPDATE_BIT_TRIGGER_TRANSMIT) {
                Com_ClearUpdateBits(ipdu);
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

            if (ipdu->triggerTransmitCallout != NULL_PTR) {
                (void)ipdu->triggerTransmitCallout(TxPduId, PduInfoPtr);
            }
            /* The data is provided even for a stopped I-PDU, but flagged (SWS_Com_00884). */
            retVal = (Com_IpduRam[TxPduId].active == TRUE) ? (Std_ReturnType)E_OK : (Std_ReturnType)E_NOT_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Main functions                                                             */
/* ------------------------------------------------------------------------- */

/* Counts one deadline timer down; returns TRUE when it expires (and restarts it). */
static boolean Com_RxDeadlineTick(uint16* timer, uint16 timeout)
{
    boolean retVal;

    if (*timer == 0u) {
        retVal = FALSE;
    } else {
        (*timer)--;
        if (*timer > 0u) {
            retVal = FALSE;
        } else {
            *timer = timeout;                                   /* monitoring continues */
            retVal = TRUE;
        }
    }

    return retVal;
}

void Com_MainFunctionRx(void)
{
    if (Com_Status != COM_INIT) {
        /* nothing to do */
    } else {
        uint16 i;
        uint16 k;
        uint16 g;

        for (i = 0u; i < Com_ConfigPtr->numIpdus; i++) {
            const Com_IpduType* ipdu = &Com_ConfigPtr->ipdus[i];
            Com_IpduRamType*    ram  = &Com_IpduRam[i];
            boolean             pending;

            if ((ipdu->direction != COM_RECEIVE) || (ram->active == FALSE)) {
                continue;
            }

            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            pending        = ram->rxPending;
            ram->rxPending = FALSE;
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
            if (pending == TRUE) {
                Com_DeliverRxNotifications(ipdu);
            }

            if (ram->dmEnabled == FALSE) {
                continue;
            }
            for (k = 0u; k < ipdu->numSignals; k++) {
                Com_SignalIdType      id  = ipdu->signals[k];
                const Com_SignalType* sig = &Com_ConfigPtr->signals[id];
                boolean               expired;

                SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
                expired = Com_RxDeadlineTick(&Com_SignalRam[id].dmTimer, sig->timeout);
                if ((expired == TRUE) && (sig->timeoutAction == COM_TIMEOUT_ACTION_REPLACE)) {
                    Com_WriteInitValue(sig, ipdu->buffer);
                }
                SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
                if (expired == TRUE) {
                    Com_Call(sig->timeoutNotification);
                }
            }
            for (k = 0u; k < ipdu->numSignalGroups; k++) {
                Com_SignalGroupIdType      id  = ipdu->signalGroups[k];
                const Com_SignalGroupType* grp = &Com_ConfigPtr->signalGroups[id];
                boolean                    expired;

                SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
                expired = Com_RxDeadlineTick(&Com_GroupRam[id].dmTimer, grp->timeout);
                if ((expired == TRUE) && (grp->timeoutAction == COM_TIMEOUT_ACTION_REPLACE)) {
                    for (g = 0u; g < grp->numGroupSignals; g++) {
                        Com_WriteInitValue(&Com_ConfigPtr->signals[grp->groupSignals[g]], ipdu->buffer);
                    }
                }
                SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();
                if (expired == TRUE) {
                    Com_Call(grp->timeoutNotification);
                }
            }
        }
    }
}

void Com_MainFunctionTx(void)
{
    if (Com_Status != COM_INIT) {
        /* nothing to do */
    } else {
        uint16 i;

        for (i = 0u; i < Com_ConfigPtr->numIpdus; i++) {
            const Com_IpduType*   ipdu = &Com_ConfigPtr->ipdus[i];
            Com_IpduRamType*      ram  = &Com_IpduRam[i];
            const Com_TxModeType* mode;
            boolean               timedOut    = FALSE;
            boolean               notifyAck   = FALSE;
            boolean               notifyError = FALSE;
            boolean               transmit    = FALSE;
            boolean               cyclic      = FALSE;

            if ((ipdu->direction != COM_SEND) || (ram->active == FALSE)) {
                continue;
            }

            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            mode = Com_CurrentTxMode(ipdu, ram);

            notifyAck        = ram->confPending;
            notifyError      = ram->confError;
            ram->confPending = FALSE;
            ram->confError   = FALSE;

            if (ram->mdtTimer > 0u) {
                ram->mdtTimer--;
            }

            /* Transmission deadline monitoring */
            if (ram->txTimeoutTimer > 0u) {
                ram->txTimeoutTimer--;
                if (ram->txTimeoutTimer == 0u) {
                    timedOut             = TRUE;
                    ram->awaitingConf    = FALSE;
                    ram->repetitionsLeft = 0u;
                    ram->mdtTimer        = 0u;              /* SWS_Com_00812 */
                }
            }

            /* Periodic part */
            if ((mode->mode == COM_TX_MODE_PERIODIC) || (mode->mode == COM_TX_MODE_MIXED)) {
                if (ram->periodTimer > 0u) {
                    ram->periodTimer--;
                }
                if (ram->periodTimer == 0u) {
                    ram->sendCyclic  = TRUE;
                    ram->periodTimer = mode->timePeriod;
                }
            }

            /* Direct / n-times part */
            if (ram->txRequest == TRUE) {
                ram->txRequest  = FALSE;
                ram->sendDirect = TRUE;
                if (ram->txRequestRepeat == TRUE) {
                    ram->txRequestRepeat = FALSE;
                    ram->repetitionsLeft = (mode->numberOfRepetitions > 1u)
                                               ? (uint8)(mode->numberOfRepetitions - 1u) : 0u;
                }
                ram->repetitionTimer = mode->repetitionPeriod;
            } else if (ram->repetitionsLeft > 0u) {
                if (ram->repetitionTimer > 0u) {
                    ram->repetitionTimer--;
                }
                if (ram->repetitionTimer == 0u) {
                    ram->repetitionsLeft--;
                    ram->sendDirect      = TRUE;
                    ram->repetitionTimer = mode->repetitionPeriod;
                }
            } else {
                /* nothing requested */
            }

            /* A direct transmission also satisfies a cyclic one that is due. */
            if ((ram->sendDirect == TRUE) && (ram->mdtTimer == 0u)) {
                ram->sendDirect = FALSE;
                ram->sendCyclic = FALSE;
                transmit        = TRUE;
            } else if ((ram->sendCyclic == TRUE) &&
                       ((ram->mdtTimer == 0u) || (Com_ConfigPtr->enableMdtForCyclicTransmission == FALSE))) {
                ram->sendCyclic = FALSE;
                transmit        = TRUE;
                cyclic          = TRUE;
            } else {
                /* nothing due or delayed by the minimum delay time */
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

            if (notifyAck == TRUE) {
                Com_NotifyTxIpdu(ipdu, COM_NOTIFY_ACK);
            }
            if (notifyError == TRUE) {
                Com_NotifyTxIpdu(ipdu, COM_NOTIFY_ERROR);
            }
            if (timedOut == TRUE) {
                Com_NotifyTxIpdu(ipdu, COM_NOTIFY_TIMEOUT);
            }
            if (transmit == TRUE) {
                Com_TransmitIpdu(i, cyclic);
            }
        }
    }
}

void Com_MainFunctionRouteSignals(void)
{
    if (Com_Status != COM_INIT) {
        /* nothing to do */
    } else {
        uint16 i;

        for (i = 0u; i < Com_ConfigPtr->numGwMappings; i++) {
            Com_SignalIdType      srcId = Com_ConfigPtr->gwMappings[i].source;
            Com_SignalIdType      dstId = Com_ConfigPtr->gwMappings[i].destination;
            const Com_SignalType* src   = &Com_ConfigPtr->signals[srcId];
            const Com_SignalType* dst   = &Com_ConfigPtr->signals[dstId];
            boolean               updated;
            uint64                raw = 0u;

            if ((src->type == COM_UINT8_N) || (dst->type == COM_UINT8_N) ||
                (Com_ConfigPtr->ipdus[src->ipduId].direction != COM_RECEIVE) ||
                (Com_ConfigPtr->ipdus[dst->ipduId].direction != COM_SEND)) {
                continue;
            }
            SchM_Enter_Com_COM_EXCLUSIVE_AREA_0();
            updated = (boolean)((Com_SignalRam[srcId].flags & COM_FLAG_GW_UPDATED) != 0u);
            if (updated == TRUE) {
                Com_SignalRam[srcId].flags &= (uint8)~COM_FLAG_GW_UPDATED;
                raw = Com_ReadSignalRaw(src, Com_ConfigPtr->ipdus[src->ipduId].buffer);
                if (Com_IsSigned(src->type) == TRUE) {
                    raw = (uint64)Com_SignExtend(raw, src->bitSize);
                }
            }
            SchM_Exit_Com_COM_EXCLUSIVE_AREA_0();

            if (updated == TRUE) {
                (void)Com_SendInternal(dstId, dst, raw, NULL_PTR);
            }
        }
    }
}
