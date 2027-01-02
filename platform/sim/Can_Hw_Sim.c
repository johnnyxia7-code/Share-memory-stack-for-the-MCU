/**
 * @file    Can_Hw_Sim.c
 * @brief   Simulated CAN controller port (see Can_Hw_Sim.h).
 */
#include <string.h>

#include "Can_Hw_Sim.h"

/* Mailbox states */
#define CAN_SIM_MB_FREE               0u
#define CAN_SIM_MB_IN_FLIGHT          1u    /* frame sent, acknowledgement outstanding */
#define CAN_SIM_MB_DONE               2u    /* acknowledged, completion not fetched    */

typedef struct {
    boolean                 Initialised;
    Can_ControllerStateType Mode;
    Can_ControllerStateType RequestedMode;
    uint8                   ModeDelay;          /* configured number of polls */
    uint8                   ModeDelayRemaining;
    Can_ErrorStateType      ErrorState;
    uint8                   IrqMask;
    boolean                 BusOffPending;
    CanSim_TxConfModeType   TxConfMode;
    uint8                   MailboxState[CAN_SIM_MAX_MAILBOXES];
    boolean                 MailboxForcedBusy[CAN_SIM_MAX_MAILBOXES];
    uint32                  MailboxSequence[CAN_SIM_MAX_MAILBOXES];
    Can_HwFrameType         RxQueue[CAN_SIM_RX_QUEUE_SIZE];
    uint16                  RxHead;
    uint16                  RxCount;
    uint32                  RxFetched;          /* frames handed to the driver */
    uint32                  TxFrames;
    uint32                  RxOverruns;
    Can_BaudrateConfigType  Baudrate;
    boolean                 BaudrateValid;
} CanSim_ChannelType;

typedef struct {
    uint8           Channel;
    Can_HwFrameType Frame;
} CanSim_CaptureEntryType;

static CanSim_ChannelType      CanSim_Channels[CAN_SIM_MAX_CHANNELS];
static CanSim_CaptureEntryType CanSim_Capture[CAN_SIM_CAPTURE_SIZE];
static uint16                  CanSim_CaptureHead;
static uint16                  CanSim_CaptureCount;
static CanSim_TxCallbackType   CanSim_TxCallback;
static uint32                  CanSim_Sequence;
static boolean                 CanSim_InIsr;

/* ------------------------------------------------------------------------- */
/* Interrupt simulation                                                       */
/* ------------------------------------------------------------------------- */

static boolean CanSim_AnyTxDone(const CanSim_ChannelType* channel)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 mailbox;

    for (mailbox = 0u; (retDone == FALSE) && (mailbox < CAN_SIM_MAX_MAILBOXES); mailbox++) {
        if (channel->MailboxState[mailbox] == CAN_SIM_MB_DONE) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* Runs the driver's interrupt entries for every unmasked pending event.  Like
 * a controller with one interrupt priority, handlers never nest: events raised
 * while a handler runs are served when it has returned.                      */
static void CanSim_DispatchInterrupts(void)
{
    if (CanSim_InIsr != FALSE) {
        /* nothing to do */
    } else {
        boolean fired;
        uint8 id;

        CanSim_InIsr = TRUE;
        do {
            fired = FALSE;
            for (id = 0u; id < CAN_SIM_MAX_CHANNELS; id++) {
                CanSim_ChannelType* channel = &CanSim_Channels[id];

                if ((channel->Initialised == FALSE) || (channel->IrqMask == 0u)) {
                    continue;
                }
                if (((channel->IrqMask & CAN_HW_EVENT_BUSOFF) != 0u) && (channel->BusOffPending != FALSE)) {
                    Can_Isr_BusOff(id);
                    channel->BusOffPending = FALSE;     /* acknowledged even if the driver ignored it */
                    fired = TRUE;
                }
                if (((channel->IrqMask & CAN_HW_EVENT_TX) != 0u) && (CanSim_AnyTxDone(channel) != FALSE)) {
                    uint32 pending[CAN_SIM_MAX_MAILBOXES];
                    uint8  mailbox;

                    for (mailbox = 0u; mailbox < CAN_SIM_MAX_MAILBOXES; mailbox++) {
                        pending[mailbox] = (channel->MailboxState[mailbox] == CAN_SIM_MB_DONE)
                                               ? channel->MailboxSequence[mailbox] : 0u;
                    }
                    Can_Isr_Tx(id);
                    for (mailbox = 0u; mailbox < CAN_SIM_MAX_MAILBOXES; mailbox++) {
                        /* A completion the handler did not fetch is discarded; frames that
                         * were sent from inside the handler are served in the next round. */
                        if ((channel->MailboxState[mailbox] == CAN_SIM_MB_DONE) && (pending[mailbox] != 0u) &&
                            (channel->MailboxSequence[mailbox] == pending[mailbox])) {
                            channel->MailboxState[mailbox] = CAN_SIM_MB_FREE;
                        }
                    }
                    fired = TRUE;
                }
                if (((channel->IrqMask & CAN_HW_EVENT_RX) != 0u) && (channel->RxCount > 0u)) {
                    const uint32 before = channel->RxFetched;

                    Can_Isr_Rx(id);
                    if (channel->RxFetched == before) {
                        channel->RxCount = 0u;          /* driver did not take anything: discard */
                    }
                    fired = TRUE;
                }
            }
        } while (fired != FALSE);
        CanSim_InIsr = FALSE;
    }
}

static void CanSim_AbortTransmissions(CanSim_ChannelType* channel)
{
    (void)memset(channel->MailboxState, CAN_SIM_MB_FREE, sizeof(channel->MailboxState));
}

/* ------------------------------------------------------------------------- */
/* Port interface (Can_Hw.h)                                                  */
/* ------------------------------------------------------------------------- */

Std_ReturnType Can_Hw_Init(uint8 HwChannel, const Can_BaudrateConfigType* Baudrate)
{
    Std_ReturnType retVal;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (Baudrate == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        CanSim_ChannelType* channel;

        channel = &CanSim_Channels[HwChannel];
        channel->Initialised        = TRUE;
        channel->Mode               = CAN_CS_STOPPED;
        channel->RequestedMode      = CAN_CS_STOPPED;
        channel->ModeDelayRemaining = 0u;
        channel->ErrorState         = CAN_ERRORSTATE_ACTIVE;
        channel->IrqMask            = 0u;
        channel->BusOffPending      = FALSE;
        channel->RxHead             = 0u;
        channel->RxCount            = 0u;
        channel->Baudrate           = *Baudrate;
        channel->BaudrateValid      = TRUE;
        CanSim_AbortTransmissions(channel);
        retVal = E_OK;
    }

    return retVal;
}

void Can_Hw_DeInit(uint8 HwChannel)
{
    if (HwChannel < CAN_SIM_MAX_CHANNELS) {
        CanSim_Channels[HwChannel].Initialised = FALSE;
        CanSim_Channels[HwChannel].Mode        = CAN_CS_UNINIT;
        CanSim_Channels[HwChannel].IrqMask     = 0u;
    }
}

Std_ReturnType Can_Hw_SetBaudrate(uint8 HwChannel, const Can_BaudrateConfigType* Baudrate)
{
    Std_ReturnType retVal;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (Baudrate == NULL_PTR) ||
        (CanSim_Channels[HwChannel].Initialised == FALSE)) {
        retVal = E_NOT_OK;
    } else {
        CanSim_Channels[HwChannel].Baudrate = *Baudrate;
        retVal = E_OK;
    }

    return retVal;
}

void Can_Hw_SetRxFilter(uint8 HwChannel, uint8 HwMailbox, Can_IdType Code, Can_IdType Mask)
{
    /* The driver filters in software; the virtual bus delivers every frame. */
    (void)HwChannel;
    (void)HwMailbox;
    (void)Code;
    (void)Mask;
}

Std_ReturnType Can_Hw_RequestMode(uint8 HwChannel, Can_ControllerStateType Mode)
{
    Std_ReturnType retVal;
    CanSim_ChannelType* channel;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (CanSim_Channels[HwChannel].Initialised == FALSE)) {
        retVal = E_NOT_OK;
    } else {
        channel = &CanSim_Channels[HwChannel];
        channel->RequestedMode = Mode;
        if (Mode != CAN_CS_STARTED) {
            /* The controller leaves the bus at once; only the status flag may lag. */
            CanSim_AbortTransmissions(channel);
            channel->RxCount = 0u;
        }
        if (channel->ModeDelay == 0u) {
            channel->Mode = Mode;
            if (Mode == CAN_CS_STARTED) {
                channel->ErrorState = CAN_ERRORSTATE_ACTIVE;
            }
        } else {
            channel->ModeDelayRemaining = channel->ModeDelay;
            if (channel->Mode == CAN_CS_STARTED) {
                channel->Mode = CAN_CS_STOPPED;         /* no longer participating while in transition */
            }
        }
        retVal = E_OK;
    }

    return retVal;
}

Can_ControllerStateType Can_Hw_GetMode(uint8 HwChannel)
{
    Can_ControllerStateType retVal;
    boolean retDone = FALSE;
    CanSim_ChannelType* channel;

    if (HwChannel >= CAN_SIM_MAX_CHANNELS) {
        retVal = CAN_CS_UNINIT;
    } else {
        channel = &CanSim_Channels[HwChannel];
        if (channel->ModeDelayRemaining > 0u) {
            channel->ModeDelayRemaining--;
            if (channel->ModeDelayRemaining > 0u) {
                /* Still in transition: report a mode that differs from the requested one. */
                retVal = (channel->RequestedMode == CAN_CS_STOPPED) ? CAN_CS_STARTED : CAN_CS_STOPPED;
                retDone = TRUE;
            } else {
                channel->Mode = channel->RequestedMode;
                if (channel->Mode == CAN_CS_STARTED) {
                    channel->ErrorState = CAN_ERRORSTATE_ACTIVE;
                }
            }
        }
        if (retDone == FALSE) {
            retVal = channel->Mode;
        }
    }

    return retVal;
}

Can_ErrorStateType Can_Hw_GetErrorState(uint8 HwChannel)
{
    return (HwChannel < CAN_SIM_MAX_CHANNELS) ? CanSim_Channels[HwChannel].ErrorState : CAN_ERRORSTATE_ACTIVE;
}

Std_ReturnType Can_Hw_Transmit(uint8 HwChannel, uint8 HwMailbox, const Can_HwFrameType* Frame)
{
    Std_ReturnType retVal;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (HwMailbox >= CAN_SIM_MAX_MAILBOXES) || (Frame == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else {
        CanSim_ChannelType* channel;
        CanSim_CaptureEntryType* entry;

        channel = &CanSim_Channels[HwChannel];
        if ((channel->Initialised == FALSE) || (channel->Mode != CAN_CS_STARTED)) {
            retVal = E_NOT_OK;
        } else if ((channel->MailboxForcedBusy[HwMailbox] != FALSE) ||
            (channel->MailboxState[HwMailbox] == CAN_SIM_MB_IN_FLIGHT)) {
            retVal = CAN_BUSY;
        } else {
            /* The frame is on the bus: record it for the tester. */
            if (CanSim_CaptureCount >= CAN_SIM_CAPTURE_SIZE) {
                CanSim_CaptureHead = (uint16)((CanSim_CaptureHead + 1u) % CAN_SIM_CAPTURE_SIZE);   /* drop oldest */
                CanSim_CaptureCount--;
            }
            entry = &CanSim_Capture[(CanSim_CaptureHead + CanSim_CaptureCount) % CAN_SIM_CAPTURE_SIZE];
            entry->Channel = HwChannel;
            entry->Frame   = *Frame;
            CanSim_CaptureCount++;
            channel->TxFrames++;

            CanSim_Sequence++;
            channel->MailboxSequence[HwMailbox] = CanSim_Sequence;
            channel->MailboxState[HwMailbox] =
                (channel->TxConfMode == CAN_SIM_TXCONF_IMMEDIATE) ? CAN_SIM_MB_DONE : CAN_SIM_MB_IN_FLIGHT;

            /* Acknowledge first (transmit interrupt), then let the tester react. */
            CanSim_DispatchInterrupts();
            if (CanSim_TxCallback != NULL_PTR) {
                CanSim_TxCallback(HwChannel, Frame);
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

boolean Can_Hw_PollTxDone(uint8 HwChannel, uint8 HwMailbox)
{
    boolean retVal;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (HwMailbox >= CAN_SIM_MAX_MAILBOXES)) {
        retVal = FALSE;
    } else if (CanSim_Channels[HwChannel].MailboxState[HwMailbox] == CAN_SIM_MB_DONE) {
        CanSim_Channels[HwChannel].MailboxState[HwMailbox] = CAN_SIM_MB_FREE;
        retVal = TRUE;
    } else {
        retVal = FALSE;
    }

    return retVal;
}

boolean Can_Hw_PollRx(uint8 HwChannel, Can_HwFrameType* Frame)
{
    boolean retVal;
    CanSim_ChannelType* channel;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (Frame == NULL_PTR)) {
        retVal = FALSE;
    } else {
        channel = &CanSim_Channels[HwChannel];
        if (channel->RxCount == 0u) {
            retVal = FALSE;
        } else {
            *Frame = channel->RxQueue[channel->RxHead];
            channel->RxHead = (uint16)((channel->RxHead + 1u) % CAN_SIM_RX_QUEUE_SIZE);
            channel->RxCount--;
            channel->RxFetched++;
            retVal = TRUE;
        }
    }

    return retVal;
}

boolean Can_Hw_PollBusOff(uint8 HwChannel)
{
    boolean retVal;

    if (HwChannel >= CAN_SIM_MAX_CHANNELS) {
        retVal = FALSE;
    } else if (CanSim_Channels[HwChannel].BusOffPending != FALSE) {
        CanSim_Channels[HwChannel].BusOffPending = FALSE;
        retVal = TRUE;
    } else {
        retVal = FALSE;
    }

    return retVal;
}

void Can_Hw_EnableInterrupts(uint8 HwChannel, uint8 EventMask)
{
    if (HwChannel < CAN_SIM_MAX_CHANNELS) {
        CanSim_Channels[HwChannel].IrqMask = EventMask;
        CanSim_DispatchInterrupts();        /* events that arrived while masked fire now */
    }
}

void Can_Hw_DisableInterrupts(uint8 HwChannel)
{
    if (HwChannel < CAN_SIM_MAX_CHANNELS) {
        CanSim_Channels[HwChannel].IrqMask = 0u;
    }
}

/* ------------------------------------------------------------------------- */
/* Tester interface                                                           */
/* ------------------------------------------------------------------------- */

void CanSim_Reset(void)
{
    (void)memset(CanSim_Channels, 0, sizeof(CanSim_Channels));
    CanSim_CaptureHead  = 0u;
    CanSim_CaptureCount = 0u;
    CanSim_TxCallback   = NULL_PTR;
    CanSim_Sequence     = 0u;
    CanSim_InIsr        = FALSE;
}

void CanSim_SetTxCallback(CanSim_TxCallbackType Callback)
{
    CanSim_TxCallback = Callback;
}

uint16 CanSim_GetCapturedCount(void)
{
    return CanSim_CaptureCount;
}

boolean CanSim_PopTxFrame(uint8* HwChannel, Can_HwFrameType* Frame)
{
    boolean retVal;

    if (CanSim_CaptureCount == 0u) {
        retVal = FALSE;
    } else {
        if (HwChannel != NULL_PTR) {
            *HwChannel = CanSim_Capture[CanSim_CaptureHead].Channel;
        }
        if (Frame != NULL_PTR) {
            *Frame = CanSim_Capture[CanSim_CaptureHead].Frame;
        }
        CanSim_CaptureHead = (uint16)((CanSim_CaptureHead + 1u) % CAN_SIM_CAPTURE_SIZE);
        CanSim_CaptureCount--;
        retVal = TRUE;
    }

    return retVal;
}

void CanSim_ClearCaptured(void)
{
    CanSim_CaptureHead  = 0u;
    CanSim_CaptureCount = 0u;
}

uint32 CanSim_GetTxFrameCount(uint8 HwChannel)
{
    return (HwChannel < CAN_SIM_MAX_CHANNELS) ? CanSim_Channels[HwChannel].TxFrames : 0u;
}

uint32 CanSim_GetRxOverrunCount(uint8 HwChannel)
{
    return (HwChannel < CAN_SIM_MAX_CHANNELS) ? CanSim_Channels[HwChannel].RxOverruns : 0u;
}

Can_ControllerStateType CanSim_GetControllerMode(uint8 HwChannel)
{
    return (HwChannel < CAN_SIM_MAX_CHANNELS) ? CanSim_Channels[HwChannel].Mode : CAN_CS_UNINIT;
}

const Can_BaudrateConfigType* CanSim_GetBaudrate(uint8 HwChannel)
{
    const Can_BaudrateConfigType* retVal;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (CanSim_Channels[HwChannel].BaudrateValid == FALSE)) {
        retVal = NULL_PTR;
    } else {
        retVal = &CanSim_Channels[HwChannel].Baudrate;
    }

    return retVal;
}

uint8 CanSim_GetEnabledInterrupts(uint8 HwChannel)
{
    return (HwChannel < CAN_SIM_MAX_CHANNELS) ? CanSim_Channels[HwChannel].IrqMask : 0u;
}

Std_ReturnType CanSim_InjectRx(uint8 HwChannel, Can_IdType Id, const uint8* Data, uint8 Length)
{
    Std_ReturnType retVal;
    CanSim_ChannelType* channel;
    Can_HwFrameType*    frame;

    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (Length > CAN_MAX_FD_DATA_LENGTH) ||
        ((Data == NULL_PTR) && (Length > 0u))) {
        retVal = E_NOT_OK;
    } else {
        channel = &CanSim_Channels[HwChannel];
        if ((channel->Initialised == FALSE) || (channel->Mode != CAN_CS_STARTED)) {
            retVal = E_NOT_OK;                    /* nobody is listening */
        } else if (channel->RxCount >= CAN_SIM_RX_QUEUE_SIZE) {
            channel->RxOverruns++;
            retVal = E_NOT_OK;
        } else {
            frame = &channel->RxQueue[(channel->RxHead + channel->RxCount) % CAN_SIM_RX_QUEUE_SIZE];
            frame->id     = Id;
            frame->length = Length;
            if (Length > 0u) {
                (void)memcpy(frame->data, Data, Length);
            }
            channel->RxCount++;
            CanSim_DispatchInterrupts();
            retVal = E_OK;
        }
    }

    return retVal;
}

void CanSim_TriggerBusOff(uint8 HwChannel)
{
    if ((HwChannel >= CAN_SIM_MAX_CHANNELS) || (CanSim_Channels[HwChannel].Initialised == FALSE)) {
        /* nothing to do */
    } else {
        CanSim_ChannelType* channel;

        channel = &CanSim_Channels[HwChannel];
        channel->Mode               = CAN_CS_STOPPED;
        channel->RequestedMode      = CAN_CS_STOPPED;
        channel->ModeDelayRemaining = 0u;
        channel->ErrorState         = CAN_ERRORSTATE_BUSOFF;
        channel->BusOffPending      = TRUE;
        channel->RxCount            = 0u;
        CanSim_AbortTransmissions(channel);
        CanSim_DispatchInterrupts();
    }
}

void CanSim_SetErrorState(uint8 HwChannel, Can_ErrorStateType State)
{
    if (HwChannel < CAN_SIM_MAX_CHANNELS) {
        CanSim_Channels[HwChannel].ErrorState = State;
    }
}

void CanSim_SetTxConfirmationMode(uint8 HwChannel, CanSim_TxConfModeType Mode)
{
    if (HwChannel < CAN_SIM_MAX_CHANNELS) {
        CanSim_Channels[HwChannel].TxConfMode = Mode;
    }
}

uint8 CanSim_ReleaseTxConfirmations(uint8 HwChannel, uint8 MaxCount)
{
    uint8 retVal;

    if (HwChannel >= CAN_SIM_MAX_CHANNELS) {
        retVal = 0u;
    } else {
        CanSim_ChannelType* channel;
        uint8 released = 0u;

        channel = &CanSim_Channels[HwChannel];
        while (released < MaxCount) {
            uint8   oldest = 0u;
            boolean found  = FALSE;
            uint8   mailbox;

            for (mailbox = 0u; mailbox < CAN_SIM_MAX_MAILBOXES; mailbox++) {
                if ((channel->MailboxState[mailbox] == CAN_SIM_MB_IN_FLIGHT) &&
                    ((found == FALSE) || (channel->MailboxSequence[mailbox] < channel->MailboxSequence[oldest]))) {
                    oldest = mailbox;
                    found  = TRUE;
                }
            }
            if (found == FALSE) {
                break;
            }
            channel->MailboxState[oldest] = CAN_SIM_MB_DONE;
            released++;
        }
        if (released > 0u) {
            CanSim_DispatchInterrupts();
        }
        retVal = released;
    }

    return retVal;
}

void CanSim_SetMailboxBusy(uint8 HwChannel, uint8 HwMailbox, boolean Busy)
{
    if (HwChannel >= CAN_SIM_MAX_CHANNELS) {
        /* nothing to do */
    } else {
        uint8 mailbox;

        for (mailbox = 0u; mailbox < CAN_SIM_MAX_MAILBOXES; mailbox++) {
            if ((HwMailbox == CAN_SIM_ALL_MAILBOXES) || (HwMailbox == mailbox)) {
                CanSim_Channels[HwChannel].MailboxForcedBusy[mailbox] = Busy;
            }
        }
    }
}

void CanSim_SetModeTransitionDelay(uint8 HwChannel, uint8 Polls)
{
    if (HwChannel < CAN_SIM_MAX_CHANNELS) {
        CanSim_Channels[HwChannel].ModeDelay = Polls;
    }
}
