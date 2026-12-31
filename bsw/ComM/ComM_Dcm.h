/**
 * @file    ComM_Dcm.h
 * @brief   Communication Manager - interface used by the Dcm.
 */
#ifndef COMM_DCM_H
#define COMM_DCM_H

#include "ComM_Types.h"

/** Diagnostic communication is active on the channel: keep it in full communication. */
void ComM_DCM_ActiveDiagnostic(NetworkHandleType Channel);
/** Diagnostic communication ended: the channel may be released. */
void ComM_DCM_InactiveDiagnostic(NetworkHandleType Channel);

#endif /* COMM_DCM_H */
