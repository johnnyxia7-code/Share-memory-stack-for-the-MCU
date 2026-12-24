/**
 * @file    ShM_Tc3xx_Cbk.c
 * @brief   Example event callout: maps the events of ShM to Dem events
 *          (safety, diagnostics) and IdsM security events (docs/05, ch. 3).
 *
 * Runs in ShM_Tc3xx_DispatchEvents(), i.e. in a QM context of the reporting
 * partition, never inside a safety function.
 *
 * Example safe state callout: stores the request in a word the reporting
 * context may write. It is called inside safety functions and in the
 * ProtectionHook, so it does nothing else.
 */
#include "ShM_Tc3xx.h"
#include "ShM_Integration.h"
#include "ShM_Lcfg.h"
#include "Dem.h"
#include "IdsM.h"

/* ------------------------------------------------------------------------- */
/* Safe state requests: one word per partition in its private RAM, one for   */
/* requests from supervisor mode without a partition                         */
/* ------------------------------------------------------------------------- */
#define SHM_CBK_SAFE_STATE_REQUESTED    (0xD1C3A5E7U)

#define SHM_START_SEC_PRIVATE_SAFETY
#include "ShM_MemMap.h"
static volatile uint32_t ShM_Cbk_SafeState_Safety;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVATE_CTRL
#include "ShM_MemMap.h"
static volatile uint32_t ShM_Cbk_SafeState_Ctrl;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVATE_COM
#include "ShM_MemMap.h"
static volatile uint32_t ShM_Cbk_SafeState_Com;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVILEGED
#include "ShM_MemMap.h"
static volatile uint32_t ShM_Cbk_SafeState_Privileged;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

static volatile uint32_t *const ShM_Cbk_SafeState[SHM_NUM_PARTITIONS] =
{
    &ShM_Cbk_SafeState_Safety, &ShM_Cbk_SafeState_Ctrl, &ShM_Cbk_SafeState_Com
};

/* A request without a partition comes from supervisor mode (start-up code,
 * a trusted task, the ProtectionHook), which may write the privileged word. */
void ShM_Tc3xx_Cbk_SafeState(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                             ShM_EventType event)
{
    (void)channel;
    (void)event;

    if ((uint32_t)partition < SHM_NUM_PARTITIONS)
    {
        *ShM_Cbk_SafeState[partition] = SHM_CBK_SAFE_STATE_REQUESTED;
    }
    else
    {
        ShM_Cbk_SafeState_Privileged = SHM_CBK_SAFE_STATE_REQUESTED;
    }
}

/* Anything but "never written" counts as a request. */
bool ShM_Integration_SafeStateRequested(ShM_PartitionIdType partition)
{
    return (((uint32_t)partition >= SHM_NUM_PARTITIONS) || (*ShM_Cbk_SafeState[partition] != 0U));
}

bool ShM_Integration_EcuSafeStateRequested(void)
{
    bool requested = (ShM_Cbk_SafeState_Privileged != 0U);
    uint32_t i;

    for (i = 0U; i < SHM_NUM_PARTITIONS; i++)
    {
        if (*ShM_Cbk_SafeState[i] != 0U)
        {
            requested = true;
        }
    }

    return requested;
}

void ShM_Integration_ClearSafeStateRequests(void)
{
    uint32_t i;

    for (i = 0U; i < SHM_NUM_PARTITIONS; i++)
    {
        *ShM_Cbk_SafeState[i] = 0U;
    }

    ShM_Cbk_SafeState_Privileged = 0U;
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
