/**
 * @file    ShM_Tc3xx_Cbk.c
 * @brief   Example event callout: maps the events of ShM to Dem events
 *          (safety, diagnostics) and IdsM security events (docs/05, ch. 3).
 *
 * Runs in ShM_Tc3xx_DispatchEvents(), i.e. in a QM context of the reporting
 * partition, never inside a safety function.
 *
 * Example safe state callout: hands the request to the ECU reaction
 * (ShM_Tc3xx_SafeState.h). It is called inside safety functions and in the
 * ProtectionHook, so it does nothing else.
 *
 * Example warm start callout: tells the ECU reaction whether the RAM with its
 * history kept its content since the previous run.
 *
 * Example callouts for the read of the history copy before the OS runs: one
 * step of the memory stack, and the wait before the read is repeated, timed
 * with a channel of the GPT driver.
 */
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Tc3xx_Diag.h"
#include "Dem.h"
#include "NvM.h"
#include "Fee.h"
#include "Fls_17_Dmu.h"
#include "Mcu.h"
#include "Gpt.h"
#include "IdsM.h"

/* ------------------------------------------------------------------------- */
/* Safe state                                                                */
/* ------------------------------------------------------------------------- */

/* The request is stored where the reporting context may write, and raises
 * the SMU alarm at once if that context is supervisor mode (ProtectionHook,
 * start-up code). The monitor ShM_Tc3xx_SafeState_MainFunction() does the
 * rest. */
void ShM_Tc3xx_Cbk_SafeState(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                             ShM_EventType event)
{
    ShM_Tc3xx_SafeState_Request(partition, channel, event);
}

/* The history of the ECU reaction is used after a reset by the watchdog, by
 * the SMU or by software. After a power-on reset, and when the MCU driver
 * cannot name the reason, the content of the RAM is not defined and the
 * history is discarded. A vendor MCU driver reports more reasons than the
 * four of the specification: every one of them has to be put on one side
 * here, together with the start-up code, which shall not initialise the
 * sections of the history after a warm reset. */
bool ShM_Tc3xx_Cbk_WarmStart(void)
{
    const Mcu_ResetType reason = Mcu_GetResetReason();

    return (reason == MCU_WATCHDOG_RESET) || (reason == MCU_SW_RESET);
}

/* One step of the memory stack, before the OS and its BSW schedule run: the
 * read job of the history. NvM, Fee and Fls are initialised and no other job
 * is pending (start-up sequence in docs/07, chapter 7). */
void ShM_Tc3xx_Cbk_NvMainFunction(void)
{
    NvM_MainFunction();
    Fee_MainFunction();
    Fls_17_Dmu_MainFunction();
}

/* Ticks per millisecond of the GPT channel ShM_StartupWait (1 MHz). */
#define SHM_CBK_WAIT_TICKS_PER_MS   (1000U)
/* Upper limit for the passes of the wait loop per millisecond: ends the wait
 * if the timer does not run. To be set above what the target reaches in one
 * millisecond; a smaller value shortens the wait. */
#define SHM_CBK_WAIT_POLLS_PER_MS   (10000U)

/* The wait before the read of the history is repeated: a one-shot timer of
 * the GPT driver, polled, because no interrupt and no OS runs yet. The
 * channel is used by nothing else and has no notification; Gpt_Init() was
 * called. The memory stack is run meanwhile: an NVRAM Manager that was busy
 * gets its steps, and a read job of the block that has not ended gets on.
 * Nothing is requested for the block here. The products cannot
 * overflow: the ECU reaction passes at most
 * SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT milliseconds. */
void ShM_Tc3xx_Cbk_NvRetryWait(uint32_t milliseconds)
{
    const Gpt_ValueType target = (Gpt_ValueType)(milliseconds * SHM_CBK_WAIT_TICKS_PER_MS);
    const uint32_t limit = milliseconds * SHM_CBK_WAIT_POLLS_PER_MS;
    uint32_t polls = 0U;

    Gpt_StartTimer(GptConf_GptChannelConfiguration_ShM_StartupWait, target);

    /* an expired one-shot channel returns its target time [SWS_Gpt_00299] */
    while ((Gpt_GetTimeElapsed(GptConf_GptChannelConfiguration_ShM_StartupWait) < target)
        && (polls < limit))
    {
        ShM_Tc3xx_Cbk_NvMainFunction();
        polls++;
    }

    Gpt_StopTimer(GptConf_GptChannelConfiguration_ShM_StartupWait);
}

/* The diagnostic routine erased the history, and with it a lock: on record
 * for the intrusion detection, whoever the tester was. */
void ShM_Tc3xx_Cbk_HistoryErased(void)
{
    IdsM_SetSecurityEvent(IdsMConf_IdsMEvent_ShM_HistoryErased);
}

#define SHM_CBK_NO_DEM      ((Dem_EventIdType)0U)
#define SHM_CBK_NO_IDSM     ((IdsM_SecurityEventIdType)0xFFFFU)

typedef struct
{
    Dem_EventIdType          dem;
    IdsM_SecurityEventIdType idsm;
} ShM_Cbk_MapType;

void ShM_Tc3xx_Cbk_Event(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                         ShM_EventType event)
{
    static const ShM_Cbk_MapType ShM_Cbk_Map[SHM_EVT_COUNT] =
    {
        /* 0 (unused)             */ { SHM_CBK_NO_DEM, SHM_CBK_NO_IDSM },
        /* ACCESS_VIOLATION       */ { SHM_CBK_NO_DEM, IdsMConf_IdsMEvent_ShM_AccessViolation },
        /* INTEGRITY              */ { DemConf_DemEventParameter_ShM_DataIntegrity,
                                       IdsMConf_IdsMEvent_ShM_Manipulation },
        /* AUTH_FAIL              */ { DemConf_DemEventParameter_ShM_DataIntegrity,
                                       IdsMConf_IdsMEvent_ShM_AuthenticationFailed },
        /* REPLAY                 */ { DemConf_DemEventParameter_ShM_Communication,
                                       IdsMConf_IdsMEvent_ShM_Replay },
        /* SEQUENCE               */ { DemConf_DemEventParameter_ShM_Communication,
                                       IdsMConf_IdsMEvent_ShM_Replay },
        /* TIMEOUT                */ { DemConf_DemEventParameter_ShM_Communication,
                                       SHM_CBK_NO_IDSM },
        /* PROTOCOL               */ { DemConf_DemEventParameter_ShM_DataIntegrity,
                                       IdsMConf_IdsMEvent_ShM_Manipulation },
        /* GUARD                  */ { DemConf_DemEventParameter_ShM_MemoryProtection,
                                       IdsMConf_IdsMEvent_ShM_Isolation },
        /* CTRL_SCRUB             */ { DemConf_DemEventParameter_ShM_MemoryProtection,
                                       IdsMConf_IdsMEvent_ShM_Isolation },
        /* MEMPROT                */ { DemConf_DemEventParameter_ShM_MemoryProtection,
                                       IdsMConf_IdsMEvent_ShM_Isolation },
        /* CRYPTO                 */ { DemConf_DemEventParameter_ShM_Crypto, SHM_CBK_NO_IDSM },
        /* INTERNAL_FAULT         */ { DemConf_DemEventParameter_ShM_InternalFault,
                                       IdsMConf_IdsMEvent_ShM_Manipulation }
    };

    if ((uint32_t)event < SHM_EVT_COUNT)
    {
        const ShM_Cbk_MapType *map = &ShM_Cbk_Map[event];

        if (map->dem != SHM_CBK_NO_DEM)
        {
            (void)Dem_SetEventStatus(map->dem, DEM_EVENT_STATUS_FAILED);
        }

        if (map->idsm != SHM_CBK_NO_IDSM)
        {
            /* context data: event, partition, channel (big endian) */
            const uint8 context[4] =
            {
                (uint8)event,
                (uint8)partition,
                (uint8)(((uint32_t)channel >> 8U) & 0xFFU),
                (uint8)((uint32_t)channel & 0xFFU)
            };

            IdsM_SetSecurityEventWithContextData(map->idsm, context, (uint16)sizeof(context));
        }
    }
}
