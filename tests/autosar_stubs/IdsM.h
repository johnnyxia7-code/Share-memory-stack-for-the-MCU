/**
 * @file    IdsM.h
 * @brief   TEST STUB of the Intrusion Detection System Manager interface
 *          (SWS IdsM R22-11, 8.3) used by the example event callout.
 */
#ifndef IDSM_H
#define IDSM_H

#include "Std_Types.h"

typedef uint16 IdsM_SecurityEventIdType;

void IdsM_SetSecurityEvent(IdsM_SecurityEventIdType securityEventId);
void IdsM_SetSecurityEventWithContextData(IdsM_SecurityEventIdType securityEventId,
                                          const uint8 *contextData, uint16 contextDataSize);

/* --- generated security event identifiers of the example system ----------- */
#define IdsMConf_IdsMEvent_ShM_AccessViolation      ((IdsM_SecurityEventIdType)0x8001U)
#define IdsMConf_IdsMEvent_ShM_Manipulation         ((IdsM_SecurityEventIdType)0x8002U)
#define IdsMConf_IdsMEvent_ShM_AuthenticationFailed ((IdsM_SecurityEventIdType)0x8003U)
#define IdsMConf_IdsMEvent_ShM_Replay               ((IdsM_SecurityEventIdType)0x8004U)
#define IdsMConf_IdsMEvent_ShM_Isolation            ((IdsM_SecurityEventIdType)0x8005U)
#define IdsMConf_IdsMEvent_ShM_HistoryErased        ((IdsM_SecurityEventIdType)0x8006U)
#define IdsMConf_IdsMEvent_ShM_HistoryForged        ((IdsM_SecurityEventIdType)0x8007U)

#endif /* IDSM_H */
