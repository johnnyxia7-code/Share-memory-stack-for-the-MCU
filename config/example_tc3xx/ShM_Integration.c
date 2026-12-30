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
#include "Dem.h"
#include "IdsM.h"

#define SHM_START_SEC_PRIVILEGED
#include "ShM_MemMap.h"
/* What the previous run left behind, for the event memory. */
static ShM_Tc3xx_SafeStateHistoryInfoType ShM_Integration_History;
static bool ShM_Integration_HistoryValid;
/* The failure to store the history is in the event memory. */
static bool ShM_Integration_NvReported;
static bool ShM_Integration_NvForgedReported;
static bool ShM_Integration_NvRetryReported;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

ShM_ReturnType ShM_Integration_InitPreOs(void)
{
    /* First: a failure of the steps below already asks for the safe state. */
    const ShM_ReturnType reaction = ShM_Tc3xx_SafeState_Init();
    ShM_ReturnType result = SHM_E_FAULT;

    ShM_Integration_HistoryValid = false;
    ShM_Integration_NvReported = false;
    ShM_Integration_NvForgedReported = false;
    ShM_Integration_NvRetryReported = false;

    if (reaction == SHM_E_FAULT)
    {
        /* Locked start: too many starts in a row ended in the reaction. The
         * fault is signalled again, the data exchange is not started and no
         * trip counter is spent. ShM_DeInit() stops every partition, also if
         * the RAM kept the state of the previous run. */
        (void)ShM_DeInit();
    }
    else
    {
        /* A new trip counter must be in the data flash before the first message
         * is written. The result is not evaluated here on purpose: without a
         * trip counter the port delivers no epoch, ShM_Init() fails and puts
         * every partition into the FAULT state, also after a restart in which
         * the RAM kept its content. */
        (void)ShM_FvM_Init();

        result = ShM_Init();
    }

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

/* Once after every start: the reaction of the previous run goes to the event
 * memory. Cause and count stay available as event related data. */
static void ShM_Integration_ReportHistory(void)
{
    ShM_Tc3xx_SafeStateHistoryInfoType info;

    if (ShM_Tc3xx_SafeState_TakeHistory(&info) == SHM_E_OK)
    {
        ShM_Integration_History = info;
        ShM_Integration_HistoryValid = true;
        (void)Dem_SetEventStatus(DemConf_DemEventParameter_ShM_SafeStateReset,
                                 DEM_EVENT_STATUS_FAILED);
        if (info.locked)
        {
            (void)Dem_SetEventStatus(DemConf_DemEventParameter_ShM_ResetLimit,
                                     DEM_EVENT_STATUS_FAILED);
        }
    }
}

/* The history could not be stored in the non-volatile memory: a lock would
 * not outlast the supply. Reported once per occurrence. */
static void ShM_Integration_ReportNv(void)
{
    const uint32_t status = ShM_Tc3xx_SafeState_GetNvStatus();
    const bool failed = ((status & SHM_TC3XX_SAFESTATE_NV_FAILED) != 0U);

    if (failed && (!ShM_Integration_NvReported))
    {
        (void)Dem_SetEventStatus(DemConf_DemEventParameter_ShM_HistoryStorage,
                                 DEM_EVENT_STATUS_FAILED);
    }

    ShM_Integration_NvReported = failed;

    /* A complete record with a wrong MAC was not written by this ECU: a
     * security event, once per start. */
    if (((status & SHM_TC3XX_SAFESTATE_NV_NOT_AUTHENTIC) != 0U)
     && (!ShM_Integration_NvForgedReported))
    {
        IdsM_SetSecurityEvent(IdsMConf_IdsMEvent_ShM_HistoryForged);
        ShM_Integration_NvForgedReported = true;
    }

    /* The read at the start worked only when it was repeated, or not at
     * all: the memory stack or the HSM needs attention before it fails for
     * good. Once per start. */
    if (((status & SHM_TC3XX_SAFESTATE_NV_RETRIED) != 0U)
     && (!ShM_Integration_NvRetryReported))
    {
        (void)Dem_SetEventStatus(DemConf_DemEventParameter_ShM_HistoryRead,
                                 DEM_EVENT_STATUS_FAILED);
        ShM_Integration_NvRetryReported = true;
    }
}

void ShM_Integration_Task_Bsw_10ms(void)
{
    ShM_Integration_ReportHistory();

    /* trusted OS-Application: empties the latch of the privileged callers */
    ShM_Tc3xx_DispatchEvents();
    (void)ShM_Tc3xx_CheckIsolation();

    /* The ECU reaction: SMU alarm and fault signalling protocol in the cycle
     * that sees a request, watchdog reset afterwards. Until then the affected
     * partition is silent and its readers use their substitute values.
     * After that the monitor brings the copy of the history in the
     * non-volatile memory up to date; NvM_MainFunction() and the main
     * functions below it run in the BSW schedule. */
    ShM_Tc3xx_SafeState_MainFunction();
    ShM_Integration_ReportNv();
}

bool ShM_Integration_SafeStateRequested(ShM_PartitionIdType partition)
{
    return ShM_Tc3xx_SafeState_IsRequested(partition);
}

bool ShM_Integration_EcuSafeStateRequested(void)
{
    return ShM_Tc3xx_SafeState_IsPending();
}

bool ShM_Integration_GetHistory(ShM_Tc3xx_SafeStateHistoryInfoType *info)
{
    const bool valid = ShM_Integration_HistoryValid && (info != NULL);

    if (valid)
    {
        *info = ShM_Integration_History;
    }
    return valid;
}
