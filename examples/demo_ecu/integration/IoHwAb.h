/**
 * @file    IoHwAb.h
 * @brief   I/O hardware abstraction of the demo ECU (signals of the wheel speed sensors).
 *
 * On a target the two getters read the timer capture / ADC drivers; the host
 * build keeps the values in RAM and lets the simulation set them.
 */
#ifndef IOHWAB_H
#define IOHWAB_H

#include "Std_Types.h"

void IoHwAb_Init(void);
/** Axle speeds in 0.01 km/h. */
void IoHwAb_GetWheelSpeeds(uint16* front, uint16* rear);
/**
 * Entropy for security functions such as the seed of the UDS security access.
 * A real ECU returns the output of the true random number generator of the
 * MCU or of its security module here.  This example has no such source: it
 * stirs the sensor readings and the time of the calls into a pool, which makes
 * the values differ from start to start on real hardware but is NOT a
 * cryptographically secure source.
 */
uint32 IoHwAb_GetEntropy(void);
/** Simulation only: stimulates the sensor inputs. */
void IoHwAb_SetWheelSpeeds(uint16 front, uint16 rear);

#endif /* IOHWAB_H */
