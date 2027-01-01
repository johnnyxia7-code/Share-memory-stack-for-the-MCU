/**
 * @file    BswM.c
 * @brief   BSW Mode Manager implementation: mode request ports, rules, action lists.
 */
#include "BswM.h"
#include "BswM_Cfg.h"
#include "BswM_ComM.h"
#include "BswM_CanSM.h"
#include "BswM_Dcm.h"
#include "BswM_EcuM.h"
#include "BswM_NvM.h"
#include "BswM_Nm.h"
#include "SchM.h"

#if (BSWM_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define BSWM_DET_REPORT(api, err)   (void)Det_ReportError(BSWM_MODULE_ID, 0u, (api), (err))
#else
#define BSWM_DET_REPORT(api, err)
#endif

#define BSWM_ARRAY_SIZE(n)          (((n) > 0u) ? (n) : 1u)
#define BSWM_MAX_PASSES             16u     /* bound on chained evaluations caused by actions */

static const BswM_ConfigType* BswM_ConfigPtr = NULL_PTR;
static BswM_ModeType          BswM_PortValue[BSWM_ARRAY_SIZE(BSWM_MAX_PORTS)];
static boolean                BswM_PortPending[BSWM_ARRAY_SIZE(BSWM_MAX_PORTS)];  /* immediate, not yet evaluated */
static boolean                BswM_PortDeferred[BSWM_ARRAY_SIZE(BSWM_MAX_PORTS)]; /* waits for the main function  */
static BswM_RuleStateType     BswM_RuleState[BSWM_ARRAY_SIZE(BSWM_MAX_RULES)];
static boolean                BswM_Evaluating;

static boolean BswM_RuleUsesPort(const BswM_RuleType* rule, uint16 port)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < rule->numConditions); i++) {
        if (rule->conditions[i].port == port) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

static boolean BswM_EvaluateRule(const BswM_RuleType* rule)
{
    boolean result = (boolean)(rule->logic == BSWM_AND);
    uint8   i;

    for (i = 0u; i < rule->numConditions; i++) {
        const BswM_ConditionType* c    = &rule->conditions[i];
        boolean                   met  = (boolean)(BswM_PortValue[c->port] == c->value);

        if (c->compare == BSWM_NOT_EQUALS) {
            met = (boolean)(met == FALSE);
        }
        if (rule->logic == BSWM_AND) {
            result = (boolean)((result == TRUE) && (met == TRUE));
        } else {
            result = (boolean)((result == TRUE) || (met == TRUE));
        }
    }
    return result;
}

static void BswM_RunActionList(const BswM_ActionListType* list, boolean changed)
{
    uint8 i;

    if ((list == NULL_PTR) || ((list->execution == BSWM_ON_TRIGGER) && (changed == FALSE))) {
        /* nothing to do */
    } else {
        for (i = 0u; i < list->numActions; i++) {
            if (list->actions[i] != NULL_PTR) {
                list->actions[i]();
            }
        }
    }
}

/* Evaluates all rules that depend on a port.  An action may shut the module
 * down (BswM_Deinit during the shutdown sequence): evaluation then stops.     */
static void BswM_EvaluatePort(uint16 port)
{
    const BswM_ConfigType* config = BswM_ConfigPtr;
    uint16                 r;

    for (r = 0u; (config != NULL_PTR) && (config == BswM_ConfigPtr) && (r < config->numRules); r++) {
        const BswM_RuleType* rule = &config->rules[r];

        if (BswM_RuleUsesPort(rule, port) == TRUE) {
            BswM_RuleStateType state   = (BswM_EvaluateRule(rule) == TRUE) ? BSWM_RULE_TRUE : BSWM_RULE_FALSE;
            boolean            changed = (boolean)(state != BswM_RuleState[r]);

            BswM_RuleState[r] = state;
            BswM_RunActionList((state == BSWM_RULE_TRUE) ? rule->trueList : rule->falseList, changed);
        }
    }
}

/* Processes the ports flagged in `flags`, including those flagged by the actions executed here. */
static void BswM_Process(boolean* flags)
{
    const BswM_ConfigType* config = BswM_ConfigPtr;
    boolean                again  = TRUE;
    uint8                  pass   = 0u;
    uint16                 p;

    SchM_EnterCritical();
    if ((BswM_Evaluating == TRUE) || (config == NULL_PTR)) {
        SchM_ExitCritical();
        /* the running evaluation picks the flag up */
    } else {
        BswM_Evaluating = TRUE;
        SchM_ExitCritical();

        while ((again == TRUE) && (pass < BSWM_MAX_PASSES)) {
            again = FALSE;
            pass++;
            for (p = 0u; (config == BswM_ConfigPtr) && (p < config->numPorts); p++) {
                boolean pending;

                SchM_EnterCritical();
                pending = (boolean)((flags[p] == TRUE) || (BswM_PortPending[p] == TRUE));
                flags[p]            = FALSE;
                BswM_PortPending[p] = FALSE;
                SchM_ExitCritical();
                if (pending == TRUE) {
                    BswM_EvaluatePort(p);
                    again = TRUE;
                }
            }
            if (config != BswM_ConfigPtr) {
                again = FALSE;          /* de-initialised by an action */
            }
        }
        BswM_Evaluating = FALSE;
    }
}

/* Stores a new value in every port fed by (source, id). */
static void BswM_SetPorts(BswM_SourceType source, uint32 id, boolean idIsMask, BswM_ModeType value, uint8 apiId)
{
    boolean immediate = FALSE;
    uint16  p;

    if (BswM_ConfigPtr == NULL_PTR) {
        BSWM_DET_REPORT(apiId, BSWM_E_NO_INIT);
        (void)apiId;
    } else {
        for (p = 0u; p < BswM_ConfigPtr->numPorts; p++) {
            const BswM_PortType* port = &BswM_ConfigPtr->ports[p];

            if ((port->source == source) &&
                (((idIsMask == TRUE) && ((port->id & id) != 0u)) || ((idIsMask == FALSE) && (port->id == id)))) {
                SchM_EnterCritical();
                BswM_PortValue[p] = value;
                if (port->processing == BSWM_IMMEDIATE) {
                    BswM_PortPending[p] = TRUE;
                    immediate = TRUE;
                } else {
                    BswM_PortDeferred[p] = TRUE;
                }
                SchM_ExitCritical();
            }
        }
        if (immediate == TRUE) {
            BswM_Process(BswM_PortPending);
        }
    }
}

/* ---- module API ------------------------------------------------------------ */

void BswM_Init(const BswM_ConfigType* ConfigPtr)
{
    boolean retDone = FALSE;
    uint16 i;

    BswM_ConfigPtr = NULL_PTR;
    if ((ConfigPtr == NULL_PTR) || (ConfigPtr->numPorts > BSWM_MAX_PORTS) || (ConfigPtr->numRules > BSWM_MAX_RULES) ||
        ((ConfigPtr->numPorts > 0u) && (ConfigPtr->ports == NULL_PTR)) ||
        ((ConfigPtr->numRules > 0u) && (ConfigPtr->rules == NULL_PTR))) {
        BSWM_DET_REPORT(BSWM_SID_INIT, BSWM_E_PARAM_CONFIG);
    } else {
        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->numRules); i++) {
            uint8 c;

            for (c = 0u; (retDone == FALSE) && (c < ConfigPtr->rules[i].numConditions); c++) {
                if (ConfigPtr->rules[i].conditions[c].port >= ConfigPtr->numPorts) {
                    BSWM_DET_REPORT(BSWM_SID_INIT, BSWM_E_PARAM_CONFIG);
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                BswM_RuleState[i] = ConfigPtr->rules[i].initState;
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; i < ConfigPtr->numPorts; i++) {
                BswM_PortValue[i]    = ConfigPtr->ports[i].initValue;
                BswM_PortPending[i]  = FALSE;
                BswM_PortDeferred[i] = FALSE;
            }
            BswM_Evaluating = FALSE;
            BswM_ConfigPtr  = ConfigPtr;
        }
    }
}

void BswM_Deinit(void)
{
    BswM_ConfigPtr = NULL_PTR;
}

void BswM_GetVersionInfo(Std_VersionInfoType* VersionInfo)
{
    if (VersionInfo == NULL_PTR) {
        BSWM_DET_REPORT(BSWM_SID_GET_VERSION_INFO, BSWM_E_NULL_POINTER);
    } else {
        VersionInfo->vendorID         = BSWM_VENDOR_ID;
        VersionInfo->moduleID         = BSWM_MODULE_ID;
        VersionInfo->sw_major_version = BSWM_SW_MAJOR_VERSION;
        VersionInfo->sw_minor_version = BSWM_SW_MINOR_VERSION;
        VersionInfo->sw_patch_version = BSWM_SW_PATCH_VERSION;
    }
}

void BswM_MainFunction(void)
{
    if (BswM_ConfigPtr != NULL_PTR) {
        BswM_Process(BswM_PortDeferred);
    }
}

BswM_ModeType BswM_GetPortValue(uint16 port)
{
    BswM_ModeType retVal;

    if ((BswM_ConfigPtr == NULL_PTR) || (port >= BswM_ConfigPtr->numPorts)) {
        retVal = 0u;
    } else {
        retVal = BswM_PortValue[port];
    }

    return retVal;
}

/* ---- mode requests and indications ------------------------------------------ */

void BswM_RequestMode(BswM_UserType requesting_user, BswM_ModeType requested_mode)
{
    BswM_SetPorts(BSWM_SOURCE_GENERIC, requesting_user, FALSE, requested_mode, BSWM_SID_REQUEST_MODE);
}

void BswM_ComM_CurrentMode(NetworkHandleType Network, ComM_ModeType RequestedMode)
{
    BswM_SetPorts(BSWM_SOURCE_COMM, Network, FALSE, RequestedMode, BSWM_SID_COMM_CURRENT_MODE);
}

void BswM_ComM_InitiateReset(void)
{
    BswM_SetPorts(BSWM_SOURCE_COMM_RESET, 0u, FALSE, 1u, BSWM_SID_COMM_CURRENT_MODE);
}

void BswM_CanSM_CurrentState(NetworkHandleType Network, CanSM_BswMCurrentStateType CurrentState)
{
    BswM_SetPorts(BSWM_SOURCE_CANSM, Network, FALSE, (BswM_ModeType)CurrentState, BSWM_SID_CANSM_CURRENT_STATE);
}

void BswM_Dcm_CommunicationMode_CurrentState(NetworkHandleType Network, Dcm_CommunicationModeType RequestedMode)
{
    BswM_SetPorts(BSWM_SOURCE_DCM_COM_MODE, Network, FALSE, RequestedMode, BSWM_SID_DCM_COM_MODE);
}

void BswM_Dcm_ApplicationUpdated(void)
{
    BswM_SetPorts(BSWM_SOURCE_DCM_APP_UPDATED, 0u, FALSE, 1u, BSWM_SID_DCM_COM_MODE);
}

void BswM_EcuM_CurrentState(EcuM_StateType CurrentState)
{
    BswM_SetPorts(BSWM_SOURCE_ECUM_STATE, 0u, FALSE, CurrentState, BSWM_SID_ECUM_CURRENT_STATE);
}

void BswM_EcuM_CurrentWakeup(EcuM_WakeupSourceType source, EcuM_WakeupStatusType state)
{
    BswM_SetPorts(BSWM_SOURCE_ECUM_WAKEUP, source, TRUE, state, BSWM_SID_ECUM_CURRENT_WAKEUP);
}

void BswM_EcuM_RequestedState(EcuM_StateType State, EcuM_RunStatusType CurrentState)
{
    BswM_SetPorts(BSWM_SOURCE_ECUM_RUN_REQUEST, State, FALSE, CurrentState, BSWM_SID_ECUM_CURRENT_STATE);
}

void BswM_NvM_CurrentBlockMode(NvM_BlockIdType Block, NvM_RequestResultType CurrentBlockMode)
{
    BswM_SetPorts(BSWM_SOURCE_NVM_BLOCK, Block, FALSE, CurrentBlockMode, BSWM_SID_NVM_CURRENT_BLOCK_MODE);
}

void BswM_NvM_CurrentJobMode(NvM_MultiBlockRequestType MultiBlockRequest, NvM_RequestResultType CurrentJobMode)
{
    BswM_SetPorts(BSWM_SOURCE_NVM_JOB, MultiBlockRequest, FALSE, CurrentJobMode, BSWM_SID_NVM_CURRENT_JOB_MODE);
}

void BswM_Nm_CarWakeUpIndication(NetworkHandleType Network)
{
    BswM_SetPorts(BSWM_SOURCE_NM_CAR_WAKEUP, Network, FALSE, 1u, BSWM_SID_REQUEST_MODE);
}
