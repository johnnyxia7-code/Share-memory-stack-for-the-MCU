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
 */
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_SafeState.h"
#include "Dem.h"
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
