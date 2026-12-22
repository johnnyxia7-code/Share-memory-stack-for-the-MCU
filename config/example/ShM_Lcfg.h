/**
 * @file    ShM_Lcfg.h
 * @brief   Example link-time configuration: symbolic names.
 *
 * Scenario: 3-core domain controller MCU.
 *
 *   SAFETY  core 0, ASIL D   vehicle motion safety monitor
 *   CTRL    core 1, ASIL D   motion control application
 *   COM     core 2, QM       connectivity / diagnostics, lower trust level
 *
 * In a product this file and ShM_Lcfg.c are generated from the ECU
 * configuration (see docs/05_Safety_and_Security_Manual.md, chapter 4).
 */
#ifndef SHM_LCFG_H
#define SHM_LCFG_H

#include "ShM_CfgTypes.h"

/* Partitions */
#define SHM_PARTITION_SAFETY        ((ShM_PartitionIdType)0U)
#define SHM_PARTITION_CTRL          ((ShM_PartitionIdType)1U)
#define SHM_PARTITION_COM           ((ShM_PartitionIdType)2U)
#define SHM_NUM_PARTITIONS          (3U)

/* Channels */
/** SAFETY -> CTRL, COM. Vehicle state, last-is-best, CRC protected. */
#define SHM_CH_VEHICLE_STATE        ((ShM_ChannelIdType)0U)
/** CTRL -> SAFETY. Torque request, last-is-best, authenticated. */
#define SHM_CH_TORQUE_REQUEST       ((ShM_ChannelIdType)1U)
/** SAFETY -> COM. Diagnostic events, FIFO, CRC protected. */
#define SHM_CH_DIAG_EVENT           ((ShM_ChannelIdType)2U)
/** COM -> SAFETY. Commands from the untrusted domain, FIFO, authenticated. */
#define SHM_CH_COM_COMMAND          ((ShM_ChannelIdType)3U)
#define SHM_NUM_CHANNELS            (4U)

/* Payload capacities in bytes */
#define SHM_LEN_VEHICLE_STATE       (32U)
#define SHM_LEN_TORQUE_REQUEST      (16U)
#define SHM_LEN_DIAG_EVENT          (24U)
#define SHM_LEN_COM_COMMAND         (64U)

/* Queue depths */
#define SHM_DEPTH_DIAG_EVENT        (4U)
#define SHM_DEPTH_COM_COMMAND       (8U)

/* Key slots of the crypto service */
#define SHM_KEY_TORQUE_REQUEST      (1U)
#define SHM_KEY_COM_COMMAND         (2U)

#endif /* SHM_LCFG_H */
