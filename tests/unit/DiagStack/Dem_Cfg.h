/* Dem configuration of the diagnostic stack test. */
#ifndef DEM_CFG_H
#define DEM_CFG_H

#include "Dem_Types.h"

#define DEM_DEV_ERROR_DETECT                  STD_ON
#define DEM_NVM_SUPPORT                       STD_ON
#define DEM_TRIGGER_FIM_REPORTS               STD_ON

#define DEM_MAX_NUMBER_OF_EVENTS              4u
#define DEM_MAX_NUMBER_OF_DTCS                4u
#define DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY    2u
#define DEM_MAX_FF_RECORDS_PER_ENTRY          1u
#define DEM_MAX_FF_RECORD_SIZE                4u
#define DEM_MAX_ED_RECORDS_PER_ENTRY          1u
#define DEM_MAX_ED_RECORD_SIZE                2u
#define DEM_MAX_NUMBER_OF_CLIENTS             1u
#define DEM_BSW_ERROR_BUFFER_SIZE             2u

#define DemConf_DemEventParameter_Overvoltage 1u
#define DemConf_DemEventParameter_SensorOpen  2u
#define DemConf_DemOperationCycle_Power       0u
#define DemConf_DemClient_Dcm                 0u
#define DemConf_NvStatusBlock                 3u
#define DemConf_NvPrimaryBlock                4u

extern const Dem_ConfigType Dem_Config;

#endif /* DEM_CFG_H */
