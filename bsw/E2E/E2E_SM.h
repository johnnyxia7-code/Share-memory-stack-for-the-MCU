/**
 * @file    E2E_SM.h
 * @brief   E2E state machine: qualifies the communication channel from the
 *          history of per-cycle check results (PRS_E2EProtocol 6.19).
 */
#ifndef E2E_SM_H
#define E2E_SM_H

#include "E2E_Types.h"

/** State of the communication channel. */
typedef enum {
    E2E_SM_VALID   = 0x00,   /* communication functioning properly, data can be used            */
    E2E_SM_DEINIT  = 0x01,   /* state before E2E_SMCheckInit() is invoked, data cannot be used   */
    E2E_SM_NODATA  = 0x02,   /* no data received since the initialisation, data cannot be used   */
    E2E_SM_INIT    = 0x03,   /* some data received, not yet enough to use it                     */
    E2E_SM_INVALID = 0x04    /* communication not functioning properly, data cannot be used      */
} E2E_SMStateType;

typedef struct {
    uint8   WindowSizeValid;          /* monitoring window in state VALID; also the size of
                                         the ProfileStatusWindow array                         */
    uint8   MinOkStateInit;           /* minimal number of OK checks to leave INIT for VALID   */
    uint8   MaxErrorStateInit;        /* maximal number of ERROR checks tolerated in INIT      */
    uint8   MinOkStateValid;          /* minimal number of OK checks to stay in VALID          */
    uint8   MaxErrorStateValid;       /* maximal number of ERROR checks tolerated in VALID     */
    uint8   MinOkStateInvalid;        /* minimal number of OK checks to leave INVALID          */
    uint8   MaxErrorStateInvalid;     /* maximal number of ERROR checks tolerated in INVALID   */
    uint8   WindowSizeInit;           /* monitoring window in state INIT (<= WindowSizeValid)  */
    uint8   WindowSizeInvalid;        /* monitoring window in state INVALID (<= WindowSizeValid) */
    boolean ClearToInvalid;           /* clear the window on a transition to INVALID           */
    boolean transitToInvalidExtended; /* TRUE: NODATA and INIT also enter INVALID when no new
                                         data arrives or counter faults persist                */
} E2E_SMConfigType;

typedef struct {
    uint8*          ProfileStatusWindow;  /* caller-provided array of WindowSizeValid elements
                                             holding the last E2E_PCheckStatusType values      */
    uint8           WindowTopIndex;       /* index at which the next status is written         */
    uint8           OkCount;              /* number of E2E_P_OK within the current window      */
    uint8           ErrorCount;           /* number of E2E_P_ERROR within the current window   */
    E2E_SMStateType SMState;              /* current state of the state machine                */
} E2E_SMCheckStateType;

/**
 * Initialises the state machine: clears the window and enters E2E_SM_NODATA.
 * StatePtr->ProfileStatusWindow has to point to an array of
 * ConfigPtr->WindowSizeValid elements before the call.
 */
Std_ReturnType E2E_SMCheckInit(E2E_SMCheckStateType* StatePtr, const E2E_SMConfigType* ConfigPtr);

/**
 * Processes the profile-independent check status of one cycle and updates
 * StatePtr->SMState.
 * @return E2E_E_OK, E2E_E_INPUTERR_NULL, E2E_E_INPUTERR_WRONG (inconsistent
 *         configuration or state) or E2E_E_WRONGSTATE (state machine not
 *         initialised).
 */
Std_ReturnType E2E_SMCheck(E2E_PCheckStatusType ProfileStatus, const E2E_SMConfigType* ConfigPtr,
                           E2E_SMCheckStateType* StatePtr);

#endif /* E2E_SM_H */
