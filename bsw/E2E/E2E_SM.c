/**
 * @file    E2E_SM.c
 * @brief   E2E state machine (PRS_E2EProtocol 6.19, R22-11).
 *
 * The status of every check cycle is stored in a ring buffer of
 * WindowSizeValid elements.  In each state the number of E2E_P_OK and
 * E2E_P_ERROR results within the window of that state decides about the
 * transitions:
 *
 *   NODATA  --first status that is neither ERROR nor NONEWDATA-->  INIT
 *   INIT    --few enough errors and enough OKs----------------->  VALID
 *   INIT    --too many errors (*)------------------------------>  INVALID
 *   VALID   --too many errors or too few OKs------------------->  INVALID
 *   INVALID --few enough errors and enough OKs----------------->  VALID
 *
 * (*) With transitToInvalidExtended, INIT is also left for INVALID as soon as
 * the required number of OKs cannot be reached any more within the window, and
 * NODATA is left for INVALID when a complete window passed without usable
 * data.
 */
#include "E2E_SM.h"

static boolean E2E_SM_ConfigValid(const E2E_SMConfigType* Config)
{
    return (boolean)((Config->WindowSizeValid > 0u) &&
                     (Config->WindowSizeInit > 0u) && (Config->WindowSizeInit <= Config->WindowSizeValid) &&
                     (Config->WindowSizeInvalid > 0u) && (Config->WindowSizeInvalid <= Config->WindowSizeValid));
}

/* Monitoring window of the current state. */
static uint8 E2E_SM_CurrentWindowSize(const E2E_SMConfigType* Config, E2E_SMStateType SMState)
{
    uint8 size;

    switch (SMState) {
    case E2E_SM_INIT:
        size = Config->WindowSizeInit;
        break;
    case E2E_SM_INVALID:
        size = Config->WindowSizeInvalid;
        break;
    default:
        size = Config->WindowSizeValid;
        break;
    }
    return size;
}

static void E2E_SM_ClearStatus(E2E_SMCheckStateType* State, const E2E_SMConfigType* Config)
{
    uint8 i;

    for (i = 0u; i < Config->WindowSizeValid; i++) {
        State->ProfileStatusWindow[i] = (uint8)E2E_P_NOTAVAILABLE;
    }
    State->OkCount        = 0u;
    State->ErrorCount     = 0u;
    State->WindowTopIndex = 0u;
}

/* Stores the status, re-counts OK and ERROR within the window of the current
 * state (not needed in NODATA) and advances the write index.                  */
static void E2E_SM_AddStatus(E2E_PCheckStatusType ProfileStatus, const E2E_SMConfigType* Config,
                             E2E_SMCheckStateType* State)
{
    State->ProfileStatusWindow[State->WindowTopIndex] = (uint8)ProfileStatus;

    if (State->SMState != E2E_SM_NODATA) {
        const uint8 windowSize = E2E_SM_CurrentWindowSize(Config, State->SMState);
        uint8       index      = State->WindowTopIndex;
        uint8       okCount    = 0u;
        uint8       errorCount = 0u;
        uint8       i;

        for (i = 0u; i < windowSize; i++) {
            if (State->ProfileStatusWindow[index] == (uint8)E2E_P_OK) {
                okCount++;
            } else if (State->ProfileStatusWindow[index] == (uint8)E2E_P_ERROR) {
                errorCount++;
            } else {
                /* counter related results count neither as OK nor as ERROR */
            }
            index = (index == 0u) ? (uint8)(Config->WindowSizeValid - 1u) : (uint8)(index - 1u);
        }
        State->OkCount    = okCount;
        State->ErrorCount = errorCount;
    }

    if (State->WindowTopIndex >= (uint8)(Config->WindowSizeValid - 1u)) {
        State->WindowTopIndex = 0u;
    } else {
        State->WindowTopIndex++;
    }
}

/* When the window grows with the transition to NextState, the entries older
 * than the window of the current state are invalidated so that they do not
 * influence the counts of the next state.                                     */
static void E2E_SM_ClearRemainingStatus(E2E_SMCheckStateType* State, const E2E_SMConfigType* Config,
                                        E2E_SMStateType NextState)
{
    const uint8 currentWindowSize = E2E_SM_CurrentWindowSize(Config, State->SMState);
    const uint8 nextWindowSize    = E2E_SM_CurrentWindowSize(Config, NextState);

    if (currentWindowSize < nextWindowSize) {
        /* The latest entry is the one written before the index was advanced. */
        uint8 index = (State->WindowTopIndex == 0u) ? (uint8)(Config->WindowSizeValid - 1u)
                                                    : (uint8)(State->WindowTopIndex - 1u);
        uint8 i;

        for (i = 0u; i < Config->WindowSizeValid; i++) {
            if (i >= currentWindowSize) {
                State->ProfileStatusWindow[index] = (uint8)E2E_P_NOTAVAILABLE;
            }
            index = (index == 0u) ? (uint8)(Config->WindowSizeValid - 1u) : (uint8)(index - 1u);
        }
    }
}

/* Transition from NODATA or INIT to INVALID. */
static void E2E_SM_EnterInvalid(E2E_SMCheckStateType* State, const E2E_SMConfigType* Config)
{
    if (Config->ClearToInvalid != FALSE) {
        E2E_SM_ClearStatus(State, Config);
    } else {
        E2E_SM_ClearRemainingStatus(State, Config, E2E_SM_INVALID);
    }
    State->SMState = E2E_SM_INVALID;
}

/* TRUE when, in state INIT, MinOkStateInit cannot be reached any more within
 * WindowSizeInit checks.  WindowTopIndex == 0 means the window is full.       */
static boolean E2E_SM_InitTooFewOk(const E2E_SMCheckStateType* State, const E2E_SMConfigType* Config)
{
    uint8  done = Config->WindowSizeInit;           /* checks performed so far in state INIT */
    sint16 checks;

    if (State->WindowTopIndex != 0u) {
        const uint8 last = (uint8)(State->WindowTopIndex - 1u);

        done = (uint8)((uint8)(last % Config->WindowSizeInit) + 1u);
    }
    checks = (sint16)done;

    return (boolean)((checks - (sint16)State->OkCount) >
                     ((sint16)Config->WindowSizeInit - (sint16)Config->MinOkStateInit));
}

Std_ReturnType E2E_SMCheckInit(E2E_SMCheckStateType* StatePtr, const E2E_SMConfigType* ConfigPtr)
{
    Std_ReturnType retVal;

    if ((StatePtr == NULL_PTR) || (ConfigPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (StatePtr->ProfileStatusWindow == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        E2E_SM_ClearStatus(StatePtr, ConfigPtr);
        StatePtr->SMState = E2E_SM_NODATA;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_SMCheck(E2E_PCheckStatusType ProfileStatus, const E2E_SMConfigType* ConfigPtr,
                           E2E_SMCheckStateType* StatePtr)
{
    Std_ReturnType retVal;
    Std_ReturnType result = E2E_E_OK;

    if ((StatePtr == NULL_PTR) || (ConfigPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (StatePtr->SMState == E2E_SM_DEINIT) {
        retVal = E2E_E_WRONGSTATE;
    } else if (StatePtr->ProfileStatusWindow == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if ((E2E_SM_ConfigValid(ConfigPtr) == FALSE) || (StatePtr->WindowTopIndex >= ConfigPtr->WindowSizeValid)) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        switch (StatePtr->SMState) {
        case E2E_SM_NODATA:
            E2E_SM_AddStatus(ProfileStatus, ConfigPtr, StatePtr);
            if ((ConfigPtr->transitToInvalidExtended != FALSE) && (StatePtr->WindowTopIndex == 0u)) {
                /* a complete window without usable data */
                E2E_SM_EnterInvalid(StatePtr, ConfigPtr);
            } else if ((ProfileStatus != E2E_P_ERROR) && (ProfileStatus != E2E_P_NONEWDATA)) {
                E2E_SM_ClearStatus(StatePtr, ConfigPtr);
                StatePtr->SMState = E2E_SM_INIT;
            } else {
                /* keep waiting for the first data */
            }
            break;

        case E2E_SM_INIT:
            E2E_SM_AddStatus(ProfileStatus, ConfigPtr, StatePtr);
            if ((StatePtr->ErrorCount <= ConfigPtr->MaxErrorStateInit) &&
                (StatePtr->OkCount >= ConfigPtr->MinOkStateInit)) {
                E2E_SM_ClearRemainingStatus(StatePtr, ConfigPtr, E2E_SM_VALID);
                StatePtr->SMState = E2E_SM_VALID;
            } else if ((StatePtr->ErrorCount > ConfigPtr->MaxErrorStateInit) ||
                       ((ConfigPtr->transitToInvalidExtended != FALSE) &&
                        (E2E_SM_InitTooFewOk(StatePtr, ConfigPtr) != FALSE))) {
                E2E_SM_EnterInvalid(StatePtr, ConfigPtr);
            } else {
                /* stay in INIT */
            }
            break;

        case E2E_SM_VALID:
            E2E_SM_AddStatus(ProfileStatus, ConfigPtr, StatePtr);
            if ((StatePtr->ErrorCount > ConfigPtr->MaxErrorStateValid) ||
                (StatePtr->OkCount < ConfigPtr->MinOkStateValid)) {
                if (ConfigPtr->ClearToInvalid != FALSE) {
                    E2E_SM_ClearStatus(StatePtr, ConfigPtr);
                }
                StatePtr->SMState = E2E_SM_INVALID;
            }
            break;

        case E2E_SM_INVALID:
            E2E_SM_AddStatus(ProfileStatus, ConfigPtr, StatePtr);
            if ((StatePtr->ErrorCount <= ConfigPtr->MaxErrorStateInvalid) &&
                (StatePtr->OkCount >= ConfigPtr->MinOkStateInvalid)) {
                E2E_SM_ClearRemainingStatus(StatePtr, ConfigPtr, E2E_SM_VALID);
                StatePtr->SMState = E2E_SM_VALID;
            } else if (ProfileStatus == E2E_P_ERROR) {
                /* an error restarts the recovery window */
                E2E_SM_ClearStatus(StatePtr, ConfigPtr);
            } else {
                /* stay in INVALID */
            }
            break;

        default:
            /* corrupted state variable */
            result = E2E_E_WRONGSTATE;
            break;
        }
        retVal = result;
    }

    return retVal;
}
