/**
 * @file    BswM.h
 * @brief   BSW Mode Manager (SWS_BSWModeManager).
 *
 * Mode arbitration: every mode indication or request (from ComM, CanSM, Dcm,
 * EcuM, NvM, Nm or a generic user) is stored in a mode request port.  Rules
 * combine port values with AND / OR; when a rule is evaluated its true or
 * false action list is executed.
 *
 * Mode control: an action is a function of the integration code.  It calls the
 * BSW service that performs the mode switch (Com_IpduGroupStart,
 * ComM_CommunicationAllowed, EcuM_GoDownHaltPoll, Rte_Switch, ...), which keeps
 * the BswM free of dependencies on the controlled modules.
 *
 * Ports with immediate processing evaluate their rules in the context of the
 * indication; deferred ports are evaluated by BswM_MainFunction.  Indications
 * that arrive while rules are being evaluated (typically caused by an action)
 * are processed after the current evaluation.
 */
#ifndef BSWM_H
#define BSWM_H

#include "Std_Types.h"

#define BSWM_VENDOR_ID                    STD_VENDOR_ID
#define BSWM_MODULE_ID                    42u
#define BSWM_SW_MAJOR_VERSION             1u
#define BSWM_SW_MINOR_VERSION             0u
#define BSWM_SW_PATCH_VERSION             0u

/* Service IDs */
#define BSWM_SID_INIT                     0x00u
#define BSWM_SID_GET_VERSION_INFO         0x01u
#define BSWM_SID_REQUEST_MODE             0x02u
#define BSWM_SID_MAIN_FUNCTION            0x03u
#define BSWM_SID_DEINIT                   0x04u
#define BSWM_SID_CANSM_CURRENT_STATE      0x05u
#define BSWM_SID_DCM_COM_MODE             0x06u
#define BSWM_SID_COMM_CURRENT_MODE        0x0Eu
#define BSWM_SID_ECUM_CURRENT_STATE       0x0Fu
#define BSWM_SID_ECUM_CURRENT_WAKEUP      0x10u
#define BSWM_SID_NVM_CURRENT_BLOCK_MODE   0x16u
#define BSWM_SID_NVM_CURRENT_JOB_MODE     0x17u

/* Development errors */
#define BSWM_E_NO_INIT                    0x01u
#define BSWM_E_NULL_POINTER               0x02u
#define BSWM_E_PARAM_INVALID              0x03u
#define BSWM_E_REQ_USER_OUT_OF_RANGE      0x04u
#define BSWM_E_REQ_MODE_OUT_OF_RANGE      0x05u
#define BSWM_E_PARAM_CONFIG               0x06u

typedef uint16 BswM_ModeType;
typedef uint16 BswM_UserType;

/** Origin of the values of a mode request port. */
typedef enum {
    BSWM_SOURCE_GENERIC = 0,        /**< BswM_RequestMode,                 id = requesting user     */
    BSWM_SOURCE_COMM,               /**< BswM_ComM_CurrentMode,            id = channel             */
    BSWM_SOURCE_CANSM,              /**< BswM_CanSM_CurrentState,          id = network             */
    BSWM_SOURCE_DCM_COM_MODE,       /**< BswM_Dcm_CommunicationMode_..,    id = network             */
    BSWM_SOURCE_DCM_APP_UPDATED,    /**< BswM_Dcm_ApplicationUpdated,      value 1 after the call   */
    BSWM_SOURCE_ECUM_STATE,         /**< BswM_EcuM_CurrentState                                     */
    BSWM_SOURCE_ECUM_WAKEUP,        /**< BswM_EcuM_CurrentWakeup,          id = wakeup source mask  */
    BSWM_SOURCE_ECUM_RUN_REQUEST,   /**< BswM_EcuM_RequestedState,         id = state               */
    BSWM_SOURCE_NVM_JOB,            /**< BswM_NvM_CurrentJobMode,          id = multi block request */
    BSWM_SOURCE_NVM_BLOCK,          /**< BswM_NvM_CurrentBlockMode,        id = block               */
    BSWM_SOURCE_NM_CAR_WAKEUP,      /**< BswM_Nm_CarWakeUpIndication,      id = network             */
    BSWM_SOURCE_COMM_RESET          /**< BswM_ComM_InitiateReset,          value 1 after the call   */
} BswM_SourceType;

typedef enum {
    BSWM_DEFERRED = 0,
    BSWM_IMMEDIATE
} BswM_ProcessingType;

typedef struct {
    BswM_SourceType     source;
    uint32              id;
    BswM_ModeType       initValue;
    BswM_ProcessingType processing;
} BswM_PortType;

typedef enum {
    BSWM_EQUALS = 0,
    BSWM_NOT_EQUALS
} BswM_CompareType;

typedef struct {
    uint16           port;          /**< index of the mode request port */
    BswM_CompareType compare;
    BswM_ModeType    value;
} BswM_ConditionType;

typedef enum {
    BSWM_AND = 0,
    BSWM_OR
} BswM_LogicType;

typedef enum {
    BSWM_ON_TRIGGER = 0,            /**< run only when the rule result changed to this list's value */
    BSWM_ON_CONDITION               /**< run on every evaluation with this result                   */
} BswM_ExecutionType;

typedef void (*BswM_ActionType)(void);

typedef struct {
    const BswM_ActionType* actions;
    uint8                  numActions;
    BswM_ExecutionType     execution;
} BswM_ActionListType;

typedef enum {
    BSWM_RULE_FALSE = 0,
    BSWM_RULE_TRUE,
    BSWM_RULE_UNDEFINED
} BswM_RuleStateType;

typedef struct {
    const BswM_ConditionType*  conditions;
    uint8                      numConditions;
    BswM_LogicType             logic;
    BswM_RuleStateType         initState;
    const BswM_ActionListType* trueList;    /**< NULL_PTR = none */
    const BswM_ActionListType* falseList;   /**< NULL_PTR = none */
} BswM_RuleType;

typedef struct BswM_ConfigType_s {
    const BswM_PortType* ports;
    uint16               numPorts;
    const BswM_RuleType* rules;
    uint16               numRules;
} BswM_ConfigType;

void BswM_Init(const BswM_ConfigType* ConfigPtr);
void BswM_Deinit(void);
void BswM_GetVersionInfo(Std_VersionInfoType* VersionInfo);
void BswM_RequestMode(BswM_UserType requesting_user, BswM_ModeType requested_mode);
void BswM_MainFunction(void);

/** Current value of a mode request port (for action functions and diagnostics). */
BswM_ModeType BswM_GetPortValue(uint16 port);

#endif /* BSWM_H */
