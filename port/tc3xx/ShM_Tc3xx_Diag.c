/**
 * @file    ShM_Tc3xx_Diag.c
 * @brief   Diagnostic routine of the ECU reaction (see ShM_Tc3xx_Diag.h).
 */
#include "ShM_Tc3xx_Diag.h"
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Port.h"

/* Has the erased history reached the non-volatile memory? */
static Std_ReturnType ShM_Tc3xx_Diag_Progress(Dcm_NegativeResponseCodeType *ErrorCode)
{
    const uint32_t nv = ShM_Tc3xx_SafeState_GetNvStatus();
    Std_ReturnType result = E_OK;

    if ((nv & SHM_TC3XX_SAFESTATE_NV_FAILED) != 0U)
    {
        *ErrorCode = DCM_E_GENERALPROGRAMMINGFAILURE;
        result = E_NOT_OK;
    }
    else if ((nv & SHM_TC3XX_SAFESTATE_NV_PENDING) != 0U)
    {
        result = DCM_E_PENDING;
    }
    else
    {
        /* stored, or no non-volatile memory is configured */
    }

    return result;
}

Std_ReturnType ShM_Tc3xx_Diag_EraseHistory_Start(Dcm_OpStatusType OpStatus,
                                                 Dcm_NegativeResponseCodeType *ErrorCode)
{
    Std_ReturnType result = E_NOT_OK;

    if (ErrorCode != NULL_PTR)
    {
        *ErrorCode = DCM_POS_RESP;

        if (!ShM_Port_IsTrustedContext())
        {
            /* the history and its state are readable in supervisor mode only */
            *ErrorCode = DCM_E_CONDITIONSNOTCORRECT;
        }
        else if (OpStatus == DCM_INITIAL)
        {
            if ((ShM_Tc3xx_SafeState_GetStatus() & SHM_TC3XX_SAFESTATE_REACTING) != 0U)
            {
                *ErrorCode = DCM_E_CONDITIONSNOTCORRECT;
            }
            else
            {
                (void)ShM_Tc3xx_SafeState_ClearHistory();
                ShM_Tc3xx_Cbk_HistoryErased();
                result = ShM_Tc3xx_Diag_Progress(ErrorCode);
            }
        }
        else if ((OpStatus == DCM_PENDING) || (OpStatus == DCM_FORCE_RCRRP_OK))
        {
            result = ShM_Tc3xx_Diag_Progress(ErrorCode);
        }
        else if (OpStatus == DCM_CANCEL)
        {
            /* Nothing to undo: the history in RAM is erased, the monitor
             * goes on storing that. */
            result = E_OK;
        }
        else
        {
            *ErrorCode = DCM_E_GENERALREJECT;
        }
    }

    return result;
}
