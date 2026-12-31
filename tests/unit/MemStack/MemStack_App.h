/* Application side of the memory stack example: RAM blocks, default data and
 * the callbacks referenced by NvM_PBcfg.c.                                   */
#ifndef MEMSTACK_APP_H
#define MEMSTACK_APP_H

#include "NvM.h"

#define APP_CALIBRATION_LENGTH    24u
#define APP_DTC_MEMORY_LENGTH     100u
#define APP_CRASH_RECORD_LENGTH   6u
#define APP_PROFILE_LENGTH        8u
#define APP_VIN_LENGTH            17u

/* Permanent RAM blocks */
extern uint8 App_Odometer[4];
extern uint8 App_Calibration[APP_CALIBRATION_LENGTH];
extern uint8 App_DtcMemory[APP_DTC_MEMORY_LENGTH];
extern uint8 App_CrashRecord[APP_CRASH_RECORD_LENGTH];
extern uint8 App_Profile[APP_PROFILE_LENGTH];
extern uint8 App_Vin[APP_VIN_LENGTH];

/* ROM blocks */
extern const uint8 App_OdometerDefault[4];
extern const uint8 App_CalibrationDefault[APP_CALIBRATION_LENGTH];
extern const uint8 App_ProfileFactory[APP_PROFILE_LENGTH];

/* Callbacks (implemented by the test) */
Std_ReturnType App_InitDtcMemory(NvM_InitBlockRequestType InitBlockRequest);
Std_ReturnType App_MultiBlockJobEnd(NvM_MultiBlockRequestType MultiBlockRequest, NvM_RequestResultType JobResult);
void App_ProductionError(NvM_BlockIdType BlockId, NvM_ProductionErrorType Error);

#endif /* MEMSTACK_APP_H */
