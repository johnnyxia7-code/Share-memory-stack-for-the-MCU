/* Dem configuration of the Dem unit test. */
#ifndef DEM_CFG_H
#define DEM_CFG_H

#include "Dem_Types.h"

#define DEM_DEV_ERROR_DETECT                  STD_ON
#define DEM_NVM_SUPPORT                       STD_ON
#define DEM_TRIGGER_FIM_REPORTS               STD_ON

#define DEM_MAX_NUMBER_OF_EVENTS              12u
#define DEM_MAX_NUMBER_OF_DTCS                10u
#define DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY    3u
#define DEM_MAX_FF_RECORDS_PER_ENTRY          2u
#define DEM_MAX_FF_RECORD_SIZE                8u
#define DEM_MAX_ED_RECORDS_PER_ENTRY          2u
#define DEM_MAX_ED_RECORD_SIZE                4u
#define DEM_MAX_NUMBER_OF_CLIENTS             2u
#define DEM_BSW_ERROR_BUFFER_SIZE             4u

/* Event IDs */
#define DemConf_DemEventParameter_EV_A        1u   /* counter debounce, freeze frame, extended data */
#define DemConf_DemEventParameter_EV_B        2u   /* confirmation after 2 cycles, indicator, aging */
#define DemConf_DemEventParameter_EV_C1       3u   /* combined DTC */
#define DemConf_DemEventParameter_EV_C2       4u   /* combined DTC */
#define DemConf_DemEventParameter_EV_D        5u   /* enable + storage condition */
#define DemConf_DemEventParameter_EV_E        6u
#define DemConf_DemEventParameter_EV_F        7u   /* highest priority, immediate NV storage */
#define DemConf_DemEventParameter_EV_G        8u   /* no DTC, operation cycle 1 */
#define DemConf_DemEventParameter_EV_H        9u   /* counter debounce with reset behaviour */

#define DemConf_DemOperationCycle_POWER       0u
#define DemConf_DemOperationCycle_DRIVING     1u
#define DemConf_DemEnableCondition_EC0        0u
#define DemConf_DemEnableCondition_EC1        1u
#define DemConf_DemStorageCondition_SC0       0u
#define DemConf_DemIndicator_MIL              0u
#define DemConf_DemClient_DCM                 0u
#define DemConf_DemClient_OTHER               1u

#define DemConf_NvStatusBlock                 11u
#define DemConf_NvPrimaryBlock                12u

extern const Dem_ConfigType Dem_Config;

#endif /* DEM_CFG_H */
