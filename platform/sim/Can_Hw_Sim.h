/**
 * @file    Can_Hw_Sim.h
 * @brief   Simulated CAN controller port: an in-process virtual bus.
 *
 * Can_Hw_Sim.c implements the port interface of bsw/Can/Can_Hw.h without any
 * hardware.  The functions below form the "tester" side of the bus: they see
 * every frame the ECU transmits, inject frames for the ECU to receive and
 * provoke the error situations a real controller can run into.
 *
 * Interrupts are simulated synchronously: when an event class is unmasked,
 * the matching Can_Isr_xxx() entry of the driver runs inside the call that
 * produced the event (CanSim_InjectRx(), Can_Write(), ...), one interrupt at
 * a time.  Masked or polled events stay pending until the driver fetches them.
 */
#ifndef CAN_HW_SIM_H
#define CAN_HW_SIM_H

#include "Can_Hw.h"

#ifndef CAN_SIM_MAX_CHANNELS
#define CAN_SIM_MAX_CHANNELS          4u
#endif
#ifndef CAN_SIM_MAX_MAILBOXES
#define CAN_SIM_MAX_MAILBOXES         16u   /* per channel */
#endif
#ifndef CAN_SIM_RX_QUEUE_SIZE
#define CAN_SIM_RX_QUEUE_SIZE         64u   /* frames per channel waiting for the driver */
#endif
#ifndef CAN_SIM_CAPTURE_SIZE
#define CAN_SIM_CAPTURE_SIZE          256u  /* transmitted frames kept for the tester */
#endif

/** Selects every mailbox of a channel in CanSim_SetMailboxBusy(). */
#define CAN_SIM_ALL_MAILBOXES         0xFFu

/** What happens to the transmit confirmation of a frame the ECU sends. */
typedef enum {
    CAN_SIM_TXCONF_IMMEDIATE = 0,   /**< frame is acknowledged at once (default)                    */
    CAN_SIM_TXCONF_MANUAL    = 1,   /**< held back until CanSim_ReleaseTxConfirmations()            */
    CAN_SIM_TXCONF_DROP      = 2    /**< never confirmed: nobody acknowledges, mailbox stays busy   */
} CanSim_TxConfModeType;

/** Tester hook, called for every frame the ECU puts on the bus. */
typedef void (*CanSim_TxCallbackType)(uint8 HwChannel, const Can_HwFrameType* Frame);

/** Returns the whole simulation to its power-on state (no callback, empty queues, default behaviour). */
void CanSim_Reset(void);

/* --- observing the ECU ---------------------------------------------------- */

void CanSim_SetTxCallback(CanSim_TxCallbackType Callback);
/** Number of captured frames not yet fetched with CanSim_PopTxFrame(). */
uint16 CanSim_GetCapturedCount(void);
/** Fetches the oldest captured frame; FALSE if the capture queue is empty. */
boolean CanSim_PopTxFrame(uint8* HwChannel, Can_HwFrameType* Frame);
void CanSim_ClearCaptured(void);
/** Frames transmitted on the channel since CanSim_Reset(). */
uint32 CanSim_GetTxFrameCount(uint8 HwChannel);
/** Injected frames that were lost because the receive queue of the channel was full. */
uint32 CanSim_GetRxOverrunCount(uint8 HwChannel);
/** Mode the simulated controller is in. */
Can_ControllerStateType CanSim_GetControllerMode(uint8 HwChannel);
/** Bit timing last applied to the channel (NULL_PTR before Can_Hw_Init). */
const Can_BaudrateConfigType* CanSim_GetBaudrate(uint8 HwChannel);
/** Event classes currently unmasked on the channel (CAN_HW_EVENT_xxx bits). */
uint8 CanSim_GetEnabledInterrupts(uint8 HwChannel);

/* --- acting on the ECU ---------------------------------------------------- */

/** Puts a frame on the bus for the ECU.  E_NOT_OK if the controller is not started or the queue is full. */
Std_ReturnType CanSim_InjectRx(uint8 HwChannel, Can_IdType Id, const uint8* Data, uint8 Length);
/** Drives the controller into bus-off: it stops and all pending transmissions are aborted. */
void CanSim_TriggerBusOff(uint8 HwChannel);
/** Sets the error state reported by Can_Hw_GetErrorState() (bus-off is set by CanSim_TriggerBusOff()). */
void CanSim_SetErrorState(uint8 HwChannel, Can_ErrorStateType State);

void CanSim_SetTxConfirmationMode(uint8 HwChannel, CanSim_TxConfModeType Mode);
/** Acknowledges up to @p MaxCount held-back frames in transmit order; returns how many were released. */
uint8 CanSim_ReleaseTxConfirmations(uint8 HwChannel, uint8 MaxCount);
/** Forces Can_Hw_Transmit() of a mailbox (or CAN_SIM_ALL_MAILBOXES) to answer CAN_BUSY. */
void CanSim_SetMailboxBusy(uint8 HwChannel, uint8 HwMailbox, boolean Busy);
/** A requested mode is reached with the @p Polls-th call of Can_Hw_GetMode() (0 or 1 = at once;
 *  2 = completed by the first Can_MainFunction_Mode() after the request). */
void CanSim_SetModeTransitionDelay(uint8 HwChannel, uint8 Polls);

#endif /* CAN_HW_SIM_H */
