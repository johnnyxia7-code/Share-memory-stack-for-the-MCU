/**
 * @file    DemoEcu_Integration.h
 * @brief   Integration code of the demo ECU: callouts referenced by the
 *          configuration and state the simulation may inspect.
 */
#ifndef DEMOECU_INTEGRATION_H
#define DEMOECU_INTEGRATION_H

#include "Std_Types.h"

/** Dcm callout: executes the reset requested with UDS 0x11 after the positive response. */
void DemoEcu_DcmEcuResetExecute(uint8 ResetType);

/** TRUE once the BswM finished the start-up (all modules initialised, RTE started). */
boolean DemoEcu_IsRunning(void);

#endif /* DEMOECU_INTEGRATION_H */
