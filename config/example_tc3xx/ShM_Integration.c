/**
 * @file    ShM_Integration.c
 * @brief   Example integration of ShM into an AUTOSAR Classic start-up and
 *          task schedule on AURIX TC3xx (see ShM_Integration.h).
 */
#include "ShM_Integration.h"
#include "ShM.h"
#include "ShM_Lcfg.h"
#include "ShM_Tc3xx.h"
#include "ShM_FvM.h"
#include "ShM_PduR.h"

ShM_ReturnType ShM_Integration_InitPreOs(void)
{
    ShM_Integration_ClearSafeStateRequests();

    /* A new trip counter must be in the data flash before the first message
     * is written. The result is not evaluated here on purpose: without a
     * trip counter the port delivers no epoch, ShM_Init() fails and puts
     * every partition into the FAULT state, also after a restart in which
     * the RAM kept its content. */
    (void)ShM_FvM_Init();

    return ShM_Init();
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

    if (ShM_Integration_EcuSafeStateRequested())
    {
        /* Project specific: bring the ECU to its safe state, e.g. report to
         * the safety manager, raise an SMU software alarm, stop serving the
         * external watchdog. Until then the affected partition is silent
         * and its readers use their substitute values. */
    }
}
