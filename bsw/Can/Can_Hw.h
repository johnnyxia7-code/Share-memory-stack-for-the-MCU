/**
 * @file    Can_Hw.h
 * @brief   CAN Driver - hardware port interface.
 *
 * A port (platform/<target>/Can_Hw_xxx.c) implements the Can_Hw_ functions for
 * its CAN controller.  The driver calls them from task level with the
 * controller's interrupts either enabled or masked.  A port that works with
 * interrupts calls the Can_Isr_ entry points from its interrupt handlers; a
 * polling port never calls them and the driver collects all events from the
 * Can_MainFunction_xxx services instead.  Which of the two is used is chosen
 * per controller and per event class in Can_ControllerConfigType.
 */
#ifndef CAN_HW_H
#define CAN_HW_H

#include "Can.h"

/** Frame exchanged with the port: identifier incl. CAN_ID_EXTENDED_FLAG / CAN_ID_FD_FLAG. */
typedef struct {
    Can_IdType id;
    uint8      length;
    uint8      data[CAN_MAX_FD_DATA_LENGTH];
} Can_HwFrameType;

/* Event classes for Can_Hw_EnableInterrupts(). */
#define CAN_HW_EVENT_RX               0x01u
#define CAN_HW_EVENT_TX               0x02u
#define CAN_HW_EVENT_BUSOFF           0x04u

/* --- implemented by the port --------------------------------------------- */

/** Brings the channel into its stopped (initialisation) state with the given bit timing. */
Std_ReturnType Can_Hw_Init(uint8 HwChannel, const Can_BaudrateConfigType* Baudrate);
/** Powers the channel down; the driver is uninitialised afterwards. */
void Can_Hw_DeInit(uint8 HwChannel);
/** Changes the bit timing of a stopped channel. */
Std_ReturnType Can_Hw_SetBaudrate(uint8 HwChannel, const Can_BaudrateConfigType* Baudrate);
/** Programs the acceptance filter of one receive mailbox (may be a no-op). */
void Can_Hw_SetRxFilter(uint8 HwChannel, uint8 HwMailbox, Can_IdType Code, Can_IdType Mask);
/** Requests CAN_CS_STARTED, CAN_CS_STOPPED or CAN_CS_SLEEP.  Leaving CAN_CS_STARTED aborts
 *  pending transmissions and discards their completion events. */
Std_ReturnType Can_Hw_RequestMode(uint8 HwChannel, Can_ControllerStateType Mode);
/** Mode the channel has actually reached. */
Can_ControllerStateType Can_Hw_GetMode(uint8 HwChannel);
Can_ErrorStateType Can_Hw_GetErrorState(uint8 HwChannel);
/** Starts the transmission of one frame; CAN_BUSY if the mailbox still holds a frame.
 *  A completion of an earlier frame that was never polled is discarded. */
Std_ReturnType Can_Hw_Transmit(uint8 HwChannel, uint8 HwMailbox, const Can_HwFrameType* Frame);
/** TRUE exactly once for every completed transmission of the mailbox. */
boolean Can_Hw_PollTxDone(uint8 HwChannel, uint8 HwMailbox);
/** Fetches the next received frame of the channel, FALSE if there is none. */
boolean Can_Hw_PollRx(uint8 HwChannel, Can_HwFrameType* Frame);
/** TRUE exactly once for every bus-off event of the channel. */
boolean Can_Hw_PollBusOff(uint8 HwChannel);
/** Unmasks the interrupt sources of the given event classes. */
void Can_Hw_EnableInterrupts(uint8 HwChannel, uint8 EventMask);
/** Masks all interrupt sources of the channel. */
void Can_Hw_DisableInterrupts(uint8 HwChannel);

/* --- implemented by the driver, called by the port's interrupt handlers --- */

void Can_Isr_Rx(uint8 HwChannel);
void Can_Isr_Tx(uint8 HwChannel);
void Can_Isr_BusOff(uint8 HwChannel);

#endif /* CAN_HW_H */
