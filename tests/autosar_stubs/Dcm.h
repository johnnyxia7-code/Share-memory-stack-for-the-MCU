/**
 * @file    Dcm.h
 * @brief   Mock of the types of the AUTOSAR Diagnostic Communication Manager
 *          that a routine operation uses (AUTOSAR CP R22-11, SWS_Dcm:
 *          Xxx_Start [SWS_Dcm_01203], Dcm_OpStatusType,
 *          Dcm_NegativeResponseCodeType).
 */
#ifndef DCM_H
#define DCM_H

#include "Std_Types.h"

typedef uint8 Dcm_OpStatusType;
#define DCM_INITIAL             ((Dcm_OpStatusType)0x00U)
#define DCM_PENDING             ((Dcm_OpStatusType)0x01U)
#define DCM_CANCEL              ((Dcm_OpStatusType)0x02U)
#define DCM_FORCE_RCRRP_OK      ((Dcm_OpStatusType)0x03U)

typedef uint8 Dcm_NegativeResponseCodeType;
#define DCM_POS_RESP                        ((Dcm_NegativeResponseCodeType)0x00U)
#define DCM_E_GENERALREJECT                 ((Dcm_NegativeResponseCodeType)0x10U)
#define DCM_E_CONDITIONSNOTCORRECT          ((Dcm_NegativeResponseCodeType)0x22U)
#define DCM_E_GENERALPROGRAMMINGFAILURE     ((Dcm_NegativeResponseCodeType)0x72U)

/* extension of Std_ReturnType */
#define DCM_E_PENDING           ((Std_ReturnType)10U)

#endif /* DCM_H */
