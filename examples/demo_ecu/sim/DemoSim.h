/**
 * @file    DemoSim.h
 * @brief   Simulation harness of the demo ECU for host builds.
 *
 * Runs the ECU on the simulation ports in virtual time (1 ms steps) and plays
 * its environment:
 *   - a CAN node that sends the cyclic TorqueRequest (E2E profile 5 protected)
 *     and BodyStatus frames and records everything the ECU transmits,
 *   - a UDS tester speaking ISO 15765-2 on 0x7E0 / 0x7DF / 0x7E8,
 *   - the application core on the other side of the shared memory channel.
 *
 * The harness encodes and decodes all frames by hand (only the E2E library is
 * reused), so it also checks the wire formats produced by the stack.
 */
#ifndef DEMOSIM_H
#define DEMOSIM_H

#include "Std_Types.h"
#include "Can_GeneralTypes.h"
#include "Rte_Type.h"

/* ---- power and time -------------------------------------------------------- */

/** Resets the simulated hardware and starts the ECU (EcuM_Init). eraseFlash = first start ever. */
void DemoSim_PowerOn(boolean eraseFlash);
/** Advances the simulation. */
void DemoSim_Run(uint32 milliseconds);
/** Runs until the ECU finished its start-up or the time is over; returns TRUE on success. */
boolean DemoSim_RunUntilStarted(uint32 timeoutMs);
/** Milliseconds since DemoSim_PowerOn. */
uint32 DemoSim_Now(void);

/* ---- CAN node --------------------------------------------------------------- */

/** Cyclic TorqueRequest (0x200, 20 ms). */
void DemoSim_SetTorqueRequest(boolean active, sint16 torque, boolean enable);
/** The next `count` TorqueRequest frames are sent with a corrupted payload. */
void DemoSim_CorruptTorqueRequests(uint32 count);
/** Cyclic BodyStatus (0x201, 100 ms). */
void DemoSim_SetBodyStatus(boolean active, uint8 ignitionState, sint8 ambientTemp);
/** Frames with this identifier the ECU has sent since power-on. */
uint32 DemoSim_CanTxCount(Can_IdType id);
/** Copies the last frame with this identifier; FALSE if there was none. */
boolean DemoSim_CanLastTx(Can_IdType id, uint8* data, uint8* length);

/* ---- UDS tester -------------------------------------------------------------- */

/**
 * Sends a diagnostic request and waits for the final response (NRC 0x78 is
 * handled).  Returns the response length, 0 if the ECU did not answer within
 * timeoutMs, or -1 on a transport protocol error.
 */
sint32 DemoSim_Uds(boolean functional, const uint8* request, uint16 requestLength, uint8* response,
                   uint16 responseSize, uint32 timeoutMs);
/** Computes the key of the example security algorithm for a received seed. */
void DemoSim_ComputeKey(const uint8* seed, uint8* key);

/* ---- application core (shared memory peer) ----------------------------------- */

/** Frames with this wire ID received from the ECU since power-on. */
uint32 DemoSim_ShmRxCount(uint16 wireId);
boolean DemoSim_ShmLastRx(uint16 wireId, uint8* data, uint16* length);
/**
 * Decodes the last VehicleStatus message: E2E profile 4 check followed by the
 * SOME/IP deserialization.  Returns FALSE if none was received or it is invalid.
 */
boolean DemoSim_GetVehicleStatus(VehicleStatus_T* status);
/** Sends a DriverCommand (SOME/IP notification, E2E profile 4 protected). */
boolean DemoSim_SendDriverCommand(uint8 command, uint16 parameter, boolean corrupt);
/**
 * Calls CalibrationService.SetTorqueLimit on the ECU through the shared
 * memory channel.  Returns TRUE if a response arrived; returnCode is the
 * SOME/IP return code of the response.
 */
boolean DemoSim_CallSetTorqueLimit(uint16 limit, uint16* applied, uint8* returnCode);

#endif /* DEMOSIM_H */
