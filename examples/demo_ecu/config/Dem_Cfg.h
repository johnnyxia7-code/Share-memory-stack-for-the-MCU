#ifndef DEM_CFG_H
#define DEM_CFG_H

#include "Dem.h"

#define DEM_DEV_ERROR_DETECT                            STD_ON
#define DEM_NVM_SUPPORT                                 STD_ON
#define DEM_TRIGGER_FIM_REPORTS                         STD_ON
#define DEM_MAX_NUMBER_OF_EVENTS                        4u
#define DEM_MAX_NUMBER_OF_DTCS                          4u
#define DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY              4u
#define DEM_MAX_FF_RECORDS_PER_ENTRY                    1u
#define DEM_MAX_FF_RECORD_SIZE                          8u
#define DEM_MAX_ED_RECORDS_PER_ENTRY                    1u
#define DEM_MAX_ED_RECORD_SIZE                          2u
#define DEM_MAX_NUMBER_OF_CLIENTS                       1u
#define DEM_BSW_ERROR_BUFFER_SIZE                       4u

/* Events (ID = table index + 1) */
#define DemConf_DemEventParameter_WheelSpeedImplausible 1u
#define DemConf_DemEventParameter_TorqueRequestE2E      2u
#define DemConf_DemEventParameter_TorqueRequestTimeout  3u
#define DemConf_DemEventParameter_CanBusOff             4u

/* UDS DTC numbers */
#define DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE                 0x500164u
#define DEM_DTC_TORQUE_REQUEST_E2E                      0xC10083u
#define DEM_DTC_TORQUE_REQUEST_TIMEOUT                  0xC10087u
#define DEM_DTC_CAN_BUS_OFF                             0xC07388u

#define DemConf_DemOperationCycle_Power                 0u
#define DemConf_DemClient_Dcm                           0u

extern const Dem_ConfigType Dem_Config;

#endif /* DEM_CFG_H */
