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
/** Simulation only: stimulates the sensor inputs. */
void IoHwAb_SetWheelSpeeds(uint16 front, uint16 rear);

#endif /* IOHWAB_H */
