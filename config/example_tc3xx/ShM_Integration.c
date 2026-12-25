/**
 * @file    ShM_Integration.c
 * @brief   Example integration of ShM into an AUTOSAR Classic start-up and
 *          task schedule on AURIX TC3xx (see ShM_Integration.h).
 */
#include "ShM_Integration.h"
#include "ShM.h"
#include "ShM_Lcfg.h"
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_FvM.h"
#include "ShM_PduR.h"

ShM_ReturnType ShM_Integration_InitPreOs(void)
{
    /* First: a failure of the steps below already asks for the safe state. */
    const ShM_ReturnType reaction = ShM_Tc3xx_SafeState_Init();
    ShM_ReturnType result;

    /* A new trip counter must be in the data flash before the first message
     * is written. The result is not evaluated here on purpose: without a
     * trip counter the port delivers no epoch, ShM_Init() fails and puts
     * every partition into the FAULT state, also after a restart in which
     * the RAM kept its content. */
    (void)ShM_FvM_Init();

    result = ShM_Init();

    /* Without an armed reaction the ECU does not start either. */
    return (reaction == SHM_E_OK) ? result : reaction;
}

ShM_ReturnType ShM_Integration_CheckAfterStartOs(void)
{
    return ShM_Tc3xx_CheckIsolation();
}

void ShM_Integration_Task_Safety_1ms(void)
{
    /* the application reads TORQUE_REQUEST and COM_COMMAND and writes
     * VEHICLE_STATE and DIAG_EVENT here, in this task (AoU-04) */
    ShM_MainFunction();
    /* alive indication, withheld once this partition asked for the safe state */
    ShM_Tc3xx_SafeState_Alive();
}

void ShM_Integration_Task_Safety_Background(void)
{
    /* The MPU as this partition sees it: its registers, and that it
     * traps. A failure is latched and forwarded below, the partition
     * becomes silent if configured, and the safe state is requested. */
    (void)ShM_Tc3xx_CheckMpu();
    (void)ShM_Tc3xx_MpuTrapTest();
    ShM_Tc3xx_DispatchEvents();
}

void ShM_Integration_Task_Ctrl_1ms(void)
{
    ShM_MainFunction();
    ShM_Tc3xx_SafeState_Alive();
}

void ShM_Integration_Task_Ctrl_Background(void)
{
    /* The MPU as this partition sees it: its registers, and that it
     * traps. A failure is latched and forwarded below, the partition
     * becomes silent if configured, and the safe state is requested. */
    (void)ShM_Tc3xx_CheckMpu();
    (void)ShM_Tc3xx_MpuTrapTest();
    ShM_Tc3xx_DispatchEvents();
}

void ShM_Integration_Task_Com_5ms(void)
{
    ShM_PduR_MainFunctionRx();
    ShM_MainFunction();
    ShM_PduR_MainFunctionTx();
    ShM_Tc3xx_SafeState_Alive();
}

void ShM_Integration_Task_Com_Background(void)
{
    /* The MPU as this partition sees it: its registers, and that it
     * traps. A failure is latched and forwarded below, the partition
     * becomes silent if configured, and the safe state is requested. */
    (void)ShM_Tc3xx_CheckMpu();
    (void)ShM_Tc3xx_MpuTrapTest();
    ShM_Tc3xx_DispatchEvents();
}

void ShM_Integration_Task_MpuProbe(void)
{
    ShM_Tc3xx_MpuTrapProbe();
    /* reached only if no test was requested, or if the MPU did not trap */
}

/* The ProtectionHook of the OS [SWS_Os_00538]. A project that treats timing
 * or stack errors in its own way does that before this call. */
ProtectionReturnType ProtectionHook(StatusType Fatalerror)
{
    return ShM_Tc3xx_ProtectionHook(Fatalerror);
}

void ShM_Integration_Task_Bsw_10ms(void)
{
    /* trusted OS-Application: empties the latch of the privileged callers */
    ShM_Tc3xx_DispatchEvents();
    (void)ShM_Tc3xx_CheckIsolation();

    /* The ECU reaction: SMU alarm and fault signalling protocol in the cycle
     * that sees a request, watchdog reset afterwards. Until then the affected
     * partition is silent and its readers use their substitute values. */
    ShM_Tc3xx_SafeState_MainFunction();
}

bool ShM_Integration_SafeStateRequested(ShM_PartitionIdType partition)
{
    return ShM_Tc3xx_SafeState_IsRequested(partition);
}

bool ShM_Integration_EcuSafeStateRequested(void)
{
    return ShM_Tc3xx_SafeState_IsPending();
}
