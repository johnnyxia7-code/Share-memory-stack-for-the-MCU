/**
 * @file    WdgM.h
 * @brief   TEST STUB of the Watchdog Manager interface used by the safe
 *          state reaction (AUTOSAR R22-11: [SWS_WdgM_00263] and
 *          [SWS_WdgM_00264]).
 */
#ifndef WDGM_H
#define WDGM_H

#include "Std_Types.h"

typedef uint16 WdgM_SupervisedEntityIdType;
typedef uint16 WdgM_CheckpointIdType;

Std_ReturnType WdgM_CheckpointReached(WdgM_SupervisedEntityIdType SEID,
                                      WdgM_CheckpointIdType CheckpointID);
void WdgM_PerformReset(void);

/* --- generated identifiers of the example system --------------------------- */
#define WdgMConf_WdgMSupervisedEntity_ShM_Safety    ((WdgM_SupervisedEntityIdType)1U)
#define WdgMConf_WdgMSupervisedEntity_ShM_Ctrl      ((WdgM_SupervisedEntityIdType)2U)
#define WdgMConf_WdgMSupervisedEntity_ShM_Com       ((WdgM_SupervisedEntityIdType)3U)
#define WdgMConf_WdgMSupervisedEntity_ShM_Monitor   ((WdgM_SupervisedEntityIdType)4U)

#define WdgMConf_WdgMCheckpoint_ShM_Safety_Alive    ((WdgM_CheckpointIdType)0U)
#define WdgMConf_WdgMCheckpoint_ShM_Ctrl_Alive      ((WdgM_CheckpointIdType)0U)
#define WdgMConf_WdgMCheckpoint_ShM_Com_Alive       ((WdgM_CheckpointIdType)0U)
#define WdgMConf_WdgMCheckpoint_ShM_Monitor_Alive   ((WdgM_CheckpointIdType)0U)

#endif /* WDGM_H */
