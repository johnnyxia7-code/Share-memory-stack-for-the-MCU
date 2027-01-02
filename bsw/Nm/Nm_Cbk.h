/**
 * @file    Nm_Cbk.h
 * @brief   Nm interface - callbacks invoked by the bus specific network
 *          management modules (SWS_NetworkManagementInterface chapter 8.4).
 */
#ifndef NM_CBK_H
#define NM_CBK_H

#include "NmStack_Types.h"

/** An NM message was received in Bus-Sleep Mode. */
void Nm_NetworkStartIndication(NetworkHandleType nmNetworkHandle);
/** The bus NM entered Network Mode. */
void Nm_NetworkMode(NetworkHandleType nmNetworkHandle);
/** The bus NM entered Bus-Sleep Mode. */
void Nm_BusSleepMode(NetworkHandleType nmNetworkHandle);
/** The bus NM entered Prepare Bus-Sleep Mode. */
void Nm_PrepareBusSleepMode(NetworkHandleType nmNetworkHandle);
/** All other nodes of the cluster are ready to sleep. */
void Nm_RemoteSleepIndication(NetworkHandleType nmNetworkHandle);
/** At least one other node of the cluster is no longer ready to sleep. */
void Nm_RemoteSleepCancellation(NetworkHandleType nmNetworkHandle);
/** Suitable point in time to start a coordinated shutdown (cyclic bus NMs only). */
void Nm_SynchronizationPoint(NetworkHandleType nmNetworkHandle);
/** An NM message was received. */
void Nm_PduRxIndication(NetworkHandleType nmNetworkHandle);
/** The state of the bus NM changed. */
void Nm_StateChangeNotification(NetworkHandleType nmNetworkHandle, Nm_StateType nmPreviousState,
                                Nm_StateType nmCurrentState);
/** An NM message with the Repeat Message Request bit was received. */
void Nm_RepeatMessageIndication(NetworkHandleType nmNetworkHandle, boolean pnLearningBitSet);
/** The transmission of an NM message was not confirmed in time. */
void Nm_TxTimeoutException(NetworkHandleType nmNetworkHandle);
/** A car wake-up request was received in an NM message. */
void Nm_CarWakeUpIndication(NetworkHandleType nmChannelHandle);

#endif /* NM_CBK_H */
