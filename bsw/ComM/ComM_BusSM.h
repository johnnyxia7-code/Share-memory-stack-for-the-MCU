/**
 * @file    ComM_BusSM.h
 * @brief   Communication Manager - callbacks invoked by the bus state managers.
 */
#ifndef COMM_BUSSM_H
#define COMM_BUSSM_H

#include "ComM_Types.h"

/** The bus state manager reached (or was forced into) the given communication mode. */
void ComM_BusSM_ModeIndication(NetworkHandleType Channel, ComM_ModeType ComMode);
/** The bus state manager of a slave channel detected that the bus went to sleep. */
void ComM_BusSM_BusSleepMode(NetworkHandleType Channel);

#endif /* COMM_BUSSM_H */
