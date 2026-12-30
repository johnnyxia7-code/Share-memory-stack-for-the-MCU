/**
 * @file    ShM_Tc3xx_Diag.h
 * @brief   Diagnostic routine of the ECU reaction for the AUTOSAR Diagnostic
 *          Communication Manager: erases the history of the reaction, and
 *          with it a lock of the start (docs/07, chapter 3.9).
 *
 * UDS service RoutineControl (0x31), sub-function startRoutine. The routine
 * identifier, the session, the security level or authentication state and
 * the mode rules under which the Dcm offers the routine are configured in
 * the Dcm (DcmDspRoutine with DcmDspStartRoutineFnc set to the function
 * below, no routine signals).
 */
#ifndef SHM_TC3XX_DIAG_H
#define SHM_TC3XX_DIAG_H

#include "Std_Types.h"
#include "Dcm.h"

/**
 * @brief  Callout, provided by the integration: the history was erased by
 *         the diagnostic routine. For the security event log.
 *
 * Called once per accepted start of the routine, in supervisor mode, after
 * the history in RAM was erased.
 */
void ShM_Tc3xx_Cbk_HistoryErased(void);

/**
 * @brief  Start operation of the routine [SWS_Dcm_01203]: erases the history
 *         in RAM and reports the end of the routine when the non-volatile
 *         memory holds the erased history as well.
 *
 * A lock of the running start stays until the next start: the tester resets
 * the ECU after the positive response.
 *
 * The routine is refused while the monitor reacts and is about to reset the
 * ECU: the running reaction would enter the history again at once.
 *
 * @pre    Supervisor mode: called by a Dcm of a trusted OS-Application, or
 *         through a trusted function.
 * @param  OpStatus   DCM_INITIAL: erase. DCM_PENDING, DCM_FORCE_RCRRP_OK:
 *                    report the progress. DCM_CANCEL: nothing is undone.
 * @param  ErrorCode  DCM_POS_RESP, or the negative response code for
 *                    E_NOT_OK: conditionsNotCorrect (0x22) if refused or not
 *                    called in supervisor mode, generalProgrammingFailure
 *                    (0x72) if the non-volatile memory could not be written,
 *                    generalReject (0x10) for an unknown @p OpStatus.
 * @return E_OK: finished. DCM_E_PENDING: the non-volatile memory is being
 *         written, call again. E_NOT_OK: see @p ErrorCode; also for a null
 *         pointer.
 */
Std_ReturnType ShM_Tc3xx_Diag_EraseHistory_Start(Dcm_OpStatusType OpStatus,
                                                 Dcm_NegativeResponseCodeType *ErrorCode);

#endif /* SHM_TC3XX_DIAG_H */
