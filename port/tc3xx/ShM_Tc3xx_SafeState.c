/**
 * @file    ShM_Tc3xx_SafeState.c
 * @brief   ECU reaction to a safe state request of ShM on AURIX TC3xx
 *          (see ShM_Tc3xx_SafeState.h).
 */
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Tc3xx_Hw.h"
#include "ShM_CfgTypes.h"
#include "ShM_Port.h"

/* Patterns with a Hamming distance of 32 (request) and 16 (monitor). */
#define SHM_SS_IDLE             (0x3C5AA5C3U)
#define SHM_SS_REQUESTED        (0xC3A55A3CU)
#define SHM_SS_ARMED            (0x69965AA5U)
#define SHM_SS_REACTING         (0x9669A55AU)

/* SMU_core command interface: SMU_CMD.CMD [3:0], SMU_CMD.ARG [7:4]; the SMU
 * mirrors both in SMU_STS and adds the result RES [8], 0 = accepted. */
#define SHM_SS_CMD_ACTIVATE_FSP (0x1U)
#define SHM_SS_CMD_ALARM        (0x6U)
#define SHM_SS_ARG_SHIFT        (4U)
#define SHM_SS_STS_MASK         (0x1FFU)

/* SMU_DBG.SSM [1:0]: state of the SMU_core state machine. A software alarm
 * can be raised by command in the RUN and in the FAULT state. */
#define SHM_SS_SSM_MASK         (0x3U)
#define SHM_SS_SSM_RUN          (0x1U)
#define SHM_SS_SSM_FAULT        (0x2U)

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static void ShM_Tc3xx_SafeState_Store(ShM_Tc3xx_SafeStateRequestType *request,
                                      ShM_PartitionIdType partition,
                                      ShM_ChannelIdType channel, ShM_EventType event)
{
    /* the first cause is kept */
    if (request->state == SHM_SS_IDLE)
    {
        request->cause = ((uint32_t)event << 24U) | ((uint32_t)partition << 16U)
                       | (uint32_t)channel;
    }
    request->state = SHM_SS_REQUESTED;
}

static void ShM_Tc3xx_SafeState_Clear(ShM_Tc3xx_SafeStateRequestType *request)
{
    request->cause = 0U;
    request->state = SHM_SS_IDLE;
}

/* Raises the software alarm and, if configured, commands the fault
 * signalling protocol. Supervisor mode only. Both commands may be repeated:
 * an alarm that is already set stays set. */
static bool ShM_Tc3xx_SafeState_Alarm(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;
    const uint32_t smuState = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_DBG) & SHM_SS_SSM_MASK;
    bool confirmed = false;

    if ((cfg->smuAlarm <= SHM_TC3XX_SAFESTATE_MAX_ALARM)
     && ((smuState == SHM_SS_SSM_RUN) || (smuState == SHM_SS_SSM_FAULT)))
    {
        const uint32_t command = SHM_SS_CMD_ALARM
                               | ((uint32_t)cfg->smuAlarm << SHM_SS_ARG_SHIFT);
        uint32_t result;
        uint32_t alarms;

        SHM_TC3XX_SMU_WRITE(SHM_TC3XX_SMU_CMD, command);
        result = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_STS) & SHM_SS_STS_MASK;
        alarms = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_AG10);

        /* accepted, and the alarm is visible in the alarm status */
        confirmed = (result == command) && (((alarms >> cfg->smuAlarm) & 1U) != 0U);

        if (cfg->activateFsp)
        {
            SHM_TC3XX_SMU_WRITE(SHM_TC3XX_SMU_CMD, SHM_SS_CMD_ACTIVATE_FSP);
            result = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_STS) & SHM_SS_STS_MASK;

            if (result != SHM_SS_CMD_ACTIVATE_FSP)
            {
                confirmed = false;
            }
        }
    }

    monitor->status &= ~(SHM_TC3XX_SAFESTATE_ALARM | SHM_TC3XX_SAFESTATE_ALARM_FAILED);
    monitor->status |= confirmed ? SHM_TC3XX_SAFESTATE_ALARM : SHM_TC3XX_SAFESTATE_ALARM_FAILED;
    return confirmed;
}

static bool ShM_Tc3xx_SafeState_Requests(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    bool pending = (cfg->monitor->request.state != SHM_SS_IDLE);
    uint32_t i;

    for (i = 0U; i < ShM_Config.numPartitions; i++)
    {
        const ShM_Tc3xx_SafeStatePartitionCfgType *pc = &cfg->partitions[i];

        if (pc->ecuReaction && (pc->request->state != SHM_SS_IDLE))
        {
            pending = true;
        }
    }
    return pending;
}

/* One cycle of the reaction. Its own checkpoint is not reported any more. */
static void ShM_Tc3xx_SafeState_React(bool intact)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;
    /* a monitor that lost its state does not wait */
    bool reset = !intact;

    if ((!intact) || (monitor->state == SHM_SS_ARMED))
    {
        monitor->cycles = 0U;
        monitor->stateInv = ~SHM_SS_REACTING;
        monitor->state = SHM_SS_REACTING;
    }
    monitor->status |= SHM_TC3XX_SAFESTATE_REACTING;

    if (!ShM_Tc3xx_SafeState_Alarm())
    {
        reset = true;
    }
    if ((cfg->resetDelay != SHM_TC3XX_SAFESTATE_NO_RESET) && (monitor->cycles >= cfg->resetDelay))
    {
        reset = true;
    }
    if (monitor->cycles < 0xFFFFFFFFU)
    {
        monitor->cycles++;
    }

    if (reset)
    {
        /* [SWS_WdgM_00232]: the trigger condition becomes 0, the watchdog
         * resets the ECU. Repeated every cycle on purpose. */
        monitor->status |= SHM_TC3XX_SAFESTATE_RESET;
        WdgM_PerformReset();
    }
}

/* ------------------------------------------------------------------------- */
/* Services                                                                  */
/* ------------------------------------------------------------------------- */

ShM_ReturnType ShM_Tc3xx_SafeState_Init(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_ReturnType result = SHM_E_OK;

    if (!ShM_Port_IsTrustedContext())
    {
        result = SHM_E_ACCESS;
    }
    else if (cfg->smuAlarm > SHM_TC3XX_SAFESTATE_MAX_ALARM)
    {
        result = SHM_E_CONFIG;
    }
    else
    {
        ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;
        uint32_t i;

        for (i = 0U; i < ShM_Config.numPartitions; i++)
        {
            ShM_Tc3xx_SafeStateRequestType *request = cfg->partitions[i].request;

            ShM_Tc3xx_SafeState_Clear(request);
        }
        ShM_Tc3xx_SafeState_Clear(&monitor->request);
        monitor->cycles = 0U;
        monitor->status = 0U;
        monitor->stateInv = ~SHM_SS_ARMED;
        monitor->state = SHM_SS_ARMED;
    }
    return result;
}

void ShM_Tc3xx_SafeState_Request(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                                 ShM_EventType event)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    const bool trusted = ShM_Port_IsTrustedContext();

    if ((uint32_t)partition < ShM_Config.numPartitions)
    {
        /* user mode: the private RAM of the caller */
        ShM_Tc3xx_SafeStateRequestType *request = cfg->partitions[partition].request;

        ShM_Tc3xx_SafeState_Store(request, partition, channel, event);

        if (trusted && cfg->partitions[partition].ecuReaction)
        {
            /* the result is evaluated by the monitor, which repeats the
             * command and requests the reset */
            (void)ShM_Tc3xx_SafeState_Alarm();
        }
    }
    else if (trusted)
    {
        ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;

        ShM_Tc3xx_SafeState_Store(&monitor->request, partition, channel, event);
        (void)ShM_Tc3xx_SafeState_Alarm();
    }
    else
    {
        /* user mode without a partition: nothing this caller may write */
    }
}

void ShM_Tc3xx_SafeState_Alive(void)
{
    const ShM_PartitionIdType partition = ShM_Port_GetCallerPartition();

    if ((uint32_t)partition < ShM_Config.numPartitions)
    {
        const ShM_Tc3xx_SafeStatePartitionCfgType *pc =
            &ShM_Tc3xx_SafeStateConfig.partitions[partition];

        if (pc->supervised && ((!pc->ecuReaction) || (pc->request->state == SHM_SS_IDLE)))
        {
            (void)WdgM_CheckpointReached(pc->entity, pc->checkpoint);
        }
    }
}

void ShM_Tc3xx_SafeState_MainFunction(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    const ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;

    if (ShM_Port_IsTrustedContext())
    {
        const bool intact = (monitor->state == ~monitor->stateInv)
                         && ((monitor->state == SHM_SS_ARMED)
                          || (monitor->state == SHM_SS_REACTING));

        if (intact && (monitor->state == SHM_SS_ARMED) && (!ShM_Tc3xx_SafeState_Requests()))
        {
            (void)WdgM_CheckpointReached(cfg->monitorEntity, cfg->monitorCheckpoint);
        }
        else
        {
            ShM_Tc3xx_SafeState_React(intact);
        }
    }
}

bool ShM_Tc3xx_SafeState_IsRequested(ShM_PartitionIdType partition)
{
    return (((uint32_t)partition >= ShM_Config.numPartitions)
         || (ShM_Tc3xx_SafeStateConfig.partitions[partition].request->state != SHM_SS_IDLE));
}

bool ShM_Tc3xx_SafeState_IsPending(void)
{
    const ShM_Tc3xx_SafeStateMonitorType *monitor = ShM_Tc3xx_SafeStateConfig.monitor;

    return ((monitor->state != SHM_SS_ARMED) || (monitor->stateInv != ~SHM_SS_ARMED)
         || ShM_Tc3xx_SafeState_Requests());
}

uint32_t ShM_Tc3xx_SafeState_GetStatus(void)
{
    return ShM_Tc3xx_SafeStateConfig.monitor->status;
}
