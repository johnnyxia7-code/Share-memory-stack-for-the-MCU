/**
 * @file    SwcDiag.c
 * @brief   Diagnostic application component: the data, routine and security
 *          services behind the UDS requests handled by the Dcm.
 */
#include <string.h>

#include "Rte_SwcDiag.h"
#include "Dcm.h"

#define SWCDIAG_VIN_LENGTH          17u
#define SWCDIAG_KEY_MASK            0xA5C3F00Fu
#define SWCDIAG_SELFTEST_NOT_RUN    0x00u
#define SWCDIAG_SELFTEST_PASSED     0x01u

static uint32 SwcDiag_Seed;
static uint32 SwcDiag_SeedGenerator;
static uint8  SwcDiag_SelfTestResult;

void SwcDiag_Init(void)
{
    SwcDiag_Seed            = 0u;
    SwcDiag_SeedGenerator   = 0x1F2E3D4Cu;
    SwcDiag_SelfTestResult  = SWCDIAG_SELFTEST_NOT_RUN;
}

/* ---- DID 0x0100: vehicle speed ---- */
Std_ReturnType SwcDiag_ReadVehicleSpeed(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode)
{
    (void)OpStatus;
    (void)ErrorCode;
    return SwcDiag_DemReadVehicleSpeed(Data);
}

Std_ReturnType SwcDiag_DemReadVehicleSpeed(uint8* Buffer)
{
    uint16 speed = 0u;

    (void)Rte_Read_VehicleSpeed_Value(&speed);
    Buffer[0] = (uint8)(speed >> 8);
    Buffer[1] = (uint8)speed;
    return E_OK;
}

/* ---- DID 0x0101: torque limit (calibration) ---- */
Std_ReturnType SwcDiag_ReadTorqueLimit(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode)
{
    uint16 limit = 0u;

    (void)OpStatus;
    (void)ErrorCode;
    (void)Rte_Call_Calibration_GetTorqueLimit(&limit);
    Data[0] = (uint8)(limit >> 8);
    Data[1] = (uint8)limit;
    return E_OK;
}

Std_ReturnType SwcDiag_WriteTorqueLimit(const uint8* Data, uint16 DataLength, Dcm_OpStatusType OpStatus,
                                        Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    uint16 applied = 0u;

    (void)DataLength;
    (void)OpStatus;
    if (Rte_Call_Calibration_SetTorqueLimit((uint16)(((uint16)Data[0] << 8) | Data[1]), &applied) != RTE_E_OK) {
        *ErrorCode = DCM_E_REQUESTOUTOFRANGE;
        retVal = E_NOT_OK;
    } else {
        retVal = E_OK;
    }

    return retVal;
}

/* ---- DID 0xF186: active diagnostic session ---- */
Std_ReturnType SwcDiag_ReadActiveSession(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode)
{
    Dcm_SesCtrlType session = DCM_DEFAULT_SESSION;

    (void)OpStatus;
    (void)ErrorCode;
    (void)Dcm_GetSesCtrlType(&session);
    Data[0] = session;
    return E_OK;
}

/* ---- DID 0xF190: VIN, kept in a non-volatile block ---- */
Std_ReturnType SwcDiag_ReadVin(Dcm_OpStatusType OpStatus, uint8* Data, Dcm_NegativeResponseCodeType* ErrorCode)
{
    (void)OpStatus;
    (void)ErrorCode;
    (void)memcpy(Data, Rte_Pim_Vin(), SWCDIAG_VIN_LENGTH);
    return E_OK;
}

Std_ReturnType SwcDiag_WriteVin(const uint8* Data, uint16 DataLength, Dcm_OpStatusType OpStatus,
                                Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    NvM_RequestResultType result = NVM_REQ_NOT_OK;

    if (OpStatus == DCM_CANCEL) {
        retVal = E_OK;
    } else if (OpStatus == DCM_INITIAL) {
        if (DataLength != SWCDIAG_VIN_LENGTH) {
            *ErrorCode = DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT;
            retVal = E_NOT_OK;
        } else {
            (void)memcpy(Rte_Pim_Vin(), Data, SWCDIAG_VIN_LENGTH);
            if (Rte_Call_VinNv_WriteBlock() != E_OK) {
                *ErrorCode = DCM_E_GENERALPROGRAMMINGFAILURE;
                retVal = E_NOT_OK;
            } else {
                retVal = DCM_E_PENDING;                       /* the Dcm calls again until the NvM is done */
            }
        }
    } else {
        (void)Rte_Call_VinNv_GetErrorStatus(&result);
        if (result == NVM_REQ_PENDING) {
            retVal = DCM_E_PENDING;
        } else if (result != NVM_REQ_OK) {
            *ErrorCode = DCM_E_GENERALPROGRAMMINGFAILURE;
            retVal = E_NOT_OK;
        } else {
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ---- security access: seed and key ---- */
Std_ReturnType SwcDiag_GetSeed(const uint8* SecurityAccessDataRecord, Dcm_OpStatusType OpStatus, uint8* Seed,
                               Dcm_NegativeResponseCodeType* ErrorCode)
{
    uint32 entropy = 0u;

    (void)SecurityAccessDataRecord;
    (void)OpStatus;
    (void)ErrorCode;
    /* PLACEHOLDER of the example, not a secure algorithm.  The generator is
     * stirred with the entropy the platform provides, so the seeds do not
     * repeat from start to start; a production ECU takes the seed from the
     * random number generator of its crypto stack and uses a cryptographic
     * key derivation instead of the XOR in SwcDiag_CompareKey.              */
    (void)Rte_Call_Entropy_Read(&entropy);
    SwcDiag_SeedGenerator ^= entropy;
    if (SwcDiag_SeedGenerator == 0u) {
        SwcDiag_SeedGenerator = 0x1F2E3D4Cu;        /* xorshift32 must not start from zero */
    }
    /* xorshift32: never zero (a seed of zero means "already unlocked"). */
    SwcDiag_SeedGenerator ^= SwcDiag_SeedGenerator << 13;
    SwcDiag_SeedGenerator ^= SwcDiag_SeedGenerator >> 17;
    SwcDiag_SeedGenerator ^= SwcDiag_SeedGenerator << 5;
    SwcDiag_Seed = SwcDiag_SeedGenerator;
    Seed[0] = (uint8)(SwcDiag_Seed >> 24);
    Seed[1] = (uint8)(SwcDiag_Seed >> 16);
    Seed[2] = (uint8)(SwcDiag_Seed >> 8);
    Seed[3] = (uint8)SwcDiag_Seed;
    return E_OK;
}

Std_ReturnType SwcDiag_CompareKey(const uint8* Key, Dcm_OpStatusType OpStatus, Dcm_NegativeResponseCodeType* ErrorCode)
{
    uint32 key = ((uint32)Key[0] << 24) | ((uint32)Key[1] << 16) | ((uint32)Key[2] << 8) | Key[3];

    (void)OpStatus;
    (void)ErrorCode;
    /* Placeholder algorithm of the example; replace it by the OEM specific one. */
    return (key == (SwcDiag_Seed ^ SWCDIAG_KEY_MASK)) ? (Std_ReturnType)E_OK : (Std_ReturnType)DCM_E_COMPARE_KEY_FAILED;
}

/* ---- routine 0x0203: self test ---- */
Std_ReturnType SwcDiag_SelfTestStart(Dcm_OpStatusType OpStatus, uint8* dataInOut, uint16* currentDataLength,
                                     Dcm_NegativeResponseCodeType* ErrorCode)
{
    (void)OpStatus;
    (void)dataInOut;
    (void)ErrorCode;
    SwcDiag_SelfTestResult = SWCDIAG_SELFTEST_PASSED;
    *currentDataLength = 0u;
    return E_OK;
}

Std_ReturnType SwcDiag_SelfTestResults(Dcm_OpStatusType OpStatus, uint8* dataInOut, uint16* currentDataLength,
                                       Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    (void)OpStatus;
    if (SwcDiag_SelfTestResult == SWCDIAG_SELFTEST_NOT_RUN) {
        *ErrorCode = DCM_E_REQUESTSEQUENCEERROR;
        retVal = E_NOT_OK;
    } else {
        dataInOut[0]       = SwcDiag_SelfTestResult;
        *currentDataLength = 1u;
        retVal = E_OK;
    }

    return retVal;
}
