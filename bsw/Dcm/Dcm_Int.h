/**
 * @file    Dcm_Int.h
 * @brief   Diagnostic Communication Manager - interfaces between the DSL/DSD
 *          part (Dcm.c) and the service processing part (Dcm_Dsp.c).
 *          Not for use outside of the module.
 */
#ifndef DCM_INT_H
#define DCM_INT_H

#include "Dcm.h"

extern const Dcm_ConfigType* Dcm_Int_Config;

/* --- provided by Dcm.c ---------------------------------------------------- */
uint8 Dcm_Int_GetSessionRow(void);
Dcm_SecLevelType Dcm_Int_GetSecurityLevel(void);
boolean Dcm_Int_SessionAllowed(uint32 SessionMask);
boolean Dcm_Int_SecurityAllowed(uint32 SecurityMask);
/** Switches to the session of the given table row (security, S3, ComM, callouts). */
void Dcm_Int_SetSession(uint8 Row);
void Dcm_Int_SetSecurityLevel(Dcm_SecLevelType Level);
/** ComM channel of the connection whose request is being processed. */
NetworkHandleType Dcm_Int_GetRequestChannel(void);

/* --- provided by Dcm_Dsp.c ------------------------------------------------ */
void Dcm_Dsp_Init(void);
/** Security delay timers. */
void Dcm_Dsp_MainFunction(void);
/** Called on every session transition, before the session callout. */
void Dcm_Dsp_OnSessionChange(boolean ToDefaultSession);

#endif /* DCM_INT_H */
