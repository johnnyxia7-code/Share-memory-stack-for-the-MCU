/**
 * @file    Dcm_Types.h
 * @brief   Diagnostic Communication Manager - types.
 */
#ifndef DCM_TYPES_H
#define DCM_TYPES_H

#include "ComStack_Types.h"

/** Communication mode requested through UDS 0x28 CommunicationControl. */
typedef uint8 Dcm_CommunicationModeType;
#define DCM_ENABLE_RX_TX_NORM                   0x00u
#define DCM_ENABLE_RX_DISABLE_TX_NORM           0x01u
#define DCM_DISABLE_RX_ENABLE_TX_NORM           0x02u
#define DCM_DISABLE_RX_TX_NORMAL                0x03u
#define DCM_ENABLE_RX_TX_NM                     0x04u
#define DCM_ENABLE_RX_DISABLE_TX_NM             0x05u
#define DCM_DISABLE_RX_ENABLE_TX_NM             0x06u
#define DCM_DISABLE_RX_TX_NM                    0x07u
#define DCM_ENABLE_RX_TX_NORM_NM                0x08u
#define DCM_ENABLE_RX_DISABLE_TX_NORM_NM        0x09u
#define DCM_DISABLE_RX_ENABLE_TX_NORM_NM        0x0Au
#define DCM_DISABLE_RX_TX_NORM_NM               0x0Bu

/* ------------------------------------------------------------------------- */
/* Status and operation types                                                 */
/* ------------------------------------------------------------------------- */
typedef uint8 Dcm_StatusType;
#define DCM_E_OK                                0x00u
#define DCM_E_ROE_NOT_ACCEPTED                  0x06u
#define DCM_E_PERIODICID_NOT_ACCEPTED           0x07u

/* Extensions of Std_ReturnType used by the Dcm callouts */
#define DCM_E_REQUEST_NOT_ACCEPTED              8u      /* indication callout: drop the request silently */
#define DCM_E_PENDING                           10u     /* call again in the next Dcm_MainFunction()      */
#define DCM_E_COMPARE_KEY_FAILED                11u
#define DCM_E_FORCE_RCRRP                       12u     /* send NRC 0x78 now, then call with DCM_FORCE_RCRRP_OK */

typedef uint8 Dcm_OpStatusType;
#define DCM_INITIAL                             0x00u
#define DCM_PENDING                             0x01u
#define DCM_CANCEL                              0x02u
#define DCM_FORCE_RCRRP_OK                      0x03u

/** Dcm_OpStatusType plus the confirmation values passed to service handlers. */
typedef uint8 Dcm_ExtendedOpStatusType;
#define DCM_POS_RESPONSE_SENT                   0x04u
#define DCM_POS_RESPONSE_FAILED                 0x05u
#define DCM_NEG_RESPONSE_SENT                   0x06u
#define DCM_NEG_RESPONSE_FAILED                 0x07u

typedef uint8 Dcm_ConfirmationStatusType;
#define DCM_RES_POS_OK                          0x00u
#define DCM_RES_POS_NOT_OK                      0x01u
#define DCM_RES_NEG_OK                          0x02u
#define DCM_RES_NEG_NOT_OK                      0x03u

typedef uint8 Dcm_SecLevelType;
#define DCM_SEC_LEV_LOCKED                      0x00u
#define DCM_SEC_LEV_ALL                         0xFFu

typedef uint8 Dcm_SesCtrlType;
#define DCM_DEFAULT_SESSION                     0x01u
#define DCM_PROGRAMMING_SESSION                 0x02u
#define DCM_EXTENDED_DIAGNOSTIC_SESSION         0x03u
#define DCM_SAFETY_SYSTEM_DIAGNOSTIC_SESSION    0x04u
#define DCM_ALL_SESSION_LEVEL                   0xFFu

typedef uint8 Dcm_ProtocolType;
#define DCM_OBD_ON_CAN                          0x00u
#define DCM_OBD_ON_FLEXRAY                      0x01u
#define DCM_OBD_ON_IP                           0x02u
#define DCM_UDS_ON_CAN                          0x03u
#define DCM_UDS_ON_FLEXRAY                      0x04u
#define DCM_UDS_ON_IP                           0x05u
#define DCM_NO_ACTIVE_PROTOCOL                  0x0Cu

typedef uint8 Dcm_NegativeResponseCodeType;
#define DCM_POS_RESP                                    0x00u
#define DCM_E_GENERALREJECT                             0x10u
#define DCM_E_SERVICENOTSUPPORTED                       0x11u
#define DCM_E_SUBFUNCTIONNOTSUPPORTED                   0x12u
#define DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT     0x13u
#define DCM_E_RESPONSETOOLONG                           0x14u
#define DCM_E_BUSYREPEATREQUEST                         0x21u
#define DCM_E_CONDITIONSNOTCORRECT                      0x22u
#define DCM_E_REQUESTSEQUENCEERROR                      0x24u
#define DCM_E_NORESPONSEFROMSUBNETCOMPONENT             0x25u
#define DCM_E_FAILUREPREVENTSEXECUTIONOFREQUESTEDACTION 0x26u
#define DCM_E_REQUESTOUTOFRANGE                         0x31u
#define DCM_E_SECURITYACCESSDENIED                      0x33u
#define DCM_E_AUTHENTICATIONREQUIRED                    0x34u
#define DCM_E_INVALIDKEY                                0x35u
#define DCM_E_EXCEEDNUMBEROFATTEMPTS                    0x36u
#define DCM_E_REQUIREDTIMEDELAYNOTEXPIRED               0x37u
#define DCM_E_UPLOADDOWNLOADNOTACCEPTED                 0x70u
#define DCM_E_TRANSFERDATASUSPENDED                     0x71u
#define DCM_E_GENERALPROGRAMMINGFAILURE                 0x72u
#define DCM_E_WRONGBLOCKSEQUENCECOUNTER                 0x73u
#define DCM_E_REQUESTCORRECTLYRECEIVEDRESPONSEPENDING   0x78u
#define DCM_E_SUBFUNCTIONNOTSUPPORTEDINACTIVESESSION    0x7Eu
#define DCM_E_SERVICENOTSUPPORTEDINACTIVESESSION        0x7Fu
#define DCM_E_RPMTOOHIGH                                0x81u
#define DCM_E_RPMTOOLOW                                 0x82u
#define DCM_E_ENGINEISRUNNING                           0x83u
#define DCM_E_ENGINEISNOTRUNNING                        0x84u
#define DCM_E_ENGINERUNTIMETOOLOW                       0x85u
#define DCM_E_TEMPERATURETOOHIGH                        0x86u
#define DCM_E_TEMPERATURETOOLOW                         0x87u
#define DCM_E_VEHICLESPEEDTOOHIGH                       0x88u
#define DCM_E_VEHICLESPEEDTOOLOW                        0x89u
#define DCM_E_THROTTLE_PEDALTOOHIGH                     0x8Au
#define DCM_E_THROTTLE_PEDALTOOLOW                      0x8Bu
#define DCM_E_TRANSMISSIONRANGENOTINNEUTRAL             0x8Cu
#define DCM_E_TRANSMISSIONRANGENOTINGEAR                0x8Du
#define DCM_E_BRAKESWITCH_NOTCLOSED                     0x8Fu
#define DCM_E_SHIFTERLEVERNOTINPARK                     0x90u
#define DCM_E_TORQUECONVERTERCLUTCHLOCKED               0x91u
#define DCM_E_VOLTAGETOOHIGH                            0x92u
#define DCM_E_VOLTAGETOOLOW                             0x93u

/* ------------------------------------------------------------------------- */
/* Message context handed to the service handlers                             */
/* ------------------------------------------------------------------------- */
typedef uint8            Dcm_MsgItemType;
typedef Dcm_MsgItemType* Dcm_MsgType;
typedef uint32           Dcm_MsgLenType;
typedef uint8            Dcm_IdContextType;

typedef struct {
    unsigned int reqType             : 1;   /* 0 = physical, 1 = functional request     */
    unsigned int suppressPosResponse : 1;   /* 1 = no positive response will be sent    */
} Dcm_MsgAddInfoType;

#define DCM_REQTYPE_PHYSICAL                    0u
#define DCM_REQTYPE_FUNCTIONAL                  1u

typedef struct {
    Dcm_MsgType        reqData;         /* request data behind the service identifier                    */
    Dcm_MsgLenType     reqDataLen;
    Dcm_MsgType        resData;         /* positive response data behind the response service identifier */
    Dcm_MsgLenType     resDataLen;
    Dcm_MsgAddInfoType msgAddInfo;
    Dcm_MsgLenType     resMaxDataLen;
    Dcm_IdContextType  idContext;
    PduIdType          dcmRxPduId;
} Dcm_MsgContextType;

#endif /* DCM_TYPES_H */
