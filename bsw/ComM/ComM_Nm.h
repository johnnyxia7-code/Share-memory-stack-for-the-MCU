/**
 * @file    ComM_Nm.h
 * @brief   Communication Manager - callbacks invoked by the Nm interface.
 */
#ifndef COMM_NM_H
#define COMM_NM_H

#include "ComM_Types.h"

/** An NM message was received in Bus-Sleep Mode: the network wants to start. */
void ComM_Nm_NetworkStartIndication(NetworkHandleType Channel);
/** The network management entered Network Mode. */
void ComM_Nm_NetworkMode(NetworkHandleType Channel);
/** The network management entered Prepare Bus-Sleep Mode. */
void ComM_Nm_PrepareBusSleepMode(NetworkHandleType Channel);
/** The network management entered Bus-Sleep Mode. */
void ComM_Nm_BusSleepMode(NetworkHandleType Channel);
/** The network management restarted although the channel was already shut down. */
void ComM_Nm_RestartIndication(NetworkHandleType Channel);

#endif /* COMM_NM_H */
