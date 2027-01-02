/**
 * @file    Rte_SwcDiag.h
 * @brief   Application header of the diagnostic software component SwcDiag.
 *
 * The server runnables below are the data, routine and security services the
 * Dcm and the Dem call; they are mapped by direct function call.
 */
#ifndef RTE_SWCDIAG_H
#define RTE_SWCDIAG_H

#include "Rte_Type.h"
#include "Dcm_Types.h"
#include "NvM.h"

/* ---- runnables ---- */
void SwcDiag_Init(void);

/* DataServices (Dcm DIDs) */
Std_ReturnType SwcDiag_ReadVehicleSpeed(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_ReadTorqueLimit(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_WriteTorqueLimit(const uint8* Data, uint16 DataLength, Dcm_OpStatusType OpStatus,
                                        Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_ReadActiveSession(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_ReadVin(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_WriteVin(const uint8* Data, uint16 DataLength, Dcm_OpStatusType OpStatus,
                                Dcm_NegativeResponseCodeType* ErrorCode);

/* SecurityAccess (Dcm security level "service") */
Std_ReturnType SwcDiag_GetSeed(const uint8* SecurityAccessDataRecord, Dcm_OpStatusType OpStatus, uint8* Seed,
                               Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_CompareKey(const uint8* Key, Dcm_OpStatusType OpStatus, Dcm_NegativeResponseCodeType* ErrorCode);

/* RoutineServices (Dcm routine 0x0203) */
Std_ReturnType SwcDiag_SelfTestStart(Dcm_OpStatusType OpStatus, uint8* dataInOut, uint16* currentDataLength,
                                     Dcm_NegativeResponseCodeType* ErrorCode);
Std_ReturnType SwcDiag_SelfTestResults(Dcm_OpStatusType OpStatus, uint8* dataInOut, uint16* currentDataLength,
                                       Dcm_NegativeResponseCodeType* ErrorCode);

/* Data element of the Dem freeze frame (DID 0x0100) */
Std_ReturnType SwcDiag_DemReadVehicleSpeed(uint8* Buffer);

/* ---- receiver and client ports ---- */
Std_ReturnType Rte_Read_SwcDiag_VehicleSpeed_Value(uint16* data);
Std_ReturnType Rte_Call_SwcDiag_Calibration_SetTorqueLimit(uint16 limit, uint16* applied);
Std_ReturnType Rte_Call_SwcDiag_Calibration_GetTorqueLimit(uint16* limit);
Std_ReturnType Rte_Call_SwcDiag_VinNv_WriteBlock(void);
Std_ReturnType Rte_Call_SwcDiag_VinNv_GetErrorStatus(NvM_RequestResultType* result);
Std_ReturnType Rte_Call_SwcDiag_Entropy_Read(uint32* value);
uint8* Rte_Pim_SwcDiag_Vin(void);                       /* NvM RAM block, 17 bytes */

/* Port API as seen by the component (the RTE core uses the full names). */
#ifndef RTE_CORE
#define Rte_Read_VehicleSpeed_Value             Rte_Read_SwcDiag_VehicleSpeed_Value
#define Rte_Call_Calibration_SetTorqueLimit     Rte_Call_SwcDiag_Calibration_SetTorqueLimit
#define Rte_Call_Calibration_GetTorqueLimit     Rte_Call_SwcDiag_Calibration_GetTorqueLimit
#define Rte_Call_VinNv_WriteBlock               Rte_Call_SwcDiag_VinNv_WriteBlock
#define Rte_Call_VinNv_GetErrorStatus           Rte_Call_SwcDiag_VinNv_GetErrorStatus
#define Rte_Call_Entropy_Read                   Rte_Call_SwcDiag_Entropy_Read
#define Rte_Pim_Vin                             Rte_Pim_SwcDiag_Vin
#endif /* RTE_CORE */

#endif /* RTE_SWCDIAG_H */
