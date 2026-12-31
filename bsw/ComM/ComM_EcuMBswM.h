/**
 * @file    ComM_EcuMBswM.h
 * @brief   Communication Manager - interface used by EcuM and BswM.
 */
#ifndef COMM_ECUMBSWM_H
#define COMM_ECUMBSWM_H

#include "ComM_Types.h"

/** A validated wake-up event occurred on the channel (passive wake-up). */
void ComM_EcuM_WakeUpIndication(NetworkHandleType Channel);
/** Allows or forbids the channel to leave NO_COMMUNICATION. */
void ComM_CommunicationAllowed(NetworkHandleType Channel, boolean Allowed);

#endif /* COMM_ECUMBSWM_H */
