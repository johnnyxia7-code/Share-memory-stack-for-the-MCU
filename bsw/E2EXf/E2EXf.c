/**
 * @file    E2EXf.c
 * @brief   E2E Transformer implementation on top of the E2E library.
 */
#include <string.h>

#include "E2EXf.h"
#include "E2EXf_Cfg.h"

#if (E2EXF_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define E2EXF_DET_REPORT(api, err)  (void)Det_ReportError(E2EXF_MODULE_ID, 0u, (api), (err))
#else
#define E2EXF_DET_REPORT(api, err)
#endif

static boolean E2EXf_Initialized = FALSE;

/* ------------------------------------------------------------------------- */
/* Profile dispatch                                                           */
/* ------------------------------------------------------------------------- */

static boolean E2EXf_IsLegacyProfile(E2EXf_ProfileType profile)
{
    return (boolean)((profile == E2EXF_PROFILE_01) || (profile == E2EXF_PROFILE_02));
}

#define E2EXF_OBJECT_CONFIG           0u
#define E2EXF_OBJECT_PROTECT_STATE    1u
#define E2EXF_OBJECT_CHECK_STATE      2u

static boolean E2EXf_Pick(boolean hasConfig, boolean hasProtectState, boolean hasCheckState, uint8 object)
{
    boolean has = hasConfig;

    if (object == E2EXF_OBJECT_PROTECT_STATE) {
        has = (boolean)((hasConfig == TRUE) && (hasProtectState == TRUE));
    } else if (object == E2EXF_OBJECT_CHECK_STATE) {
        has = (boolean)((hasConfig == TRUE) && (hasCheckState == TRUE));
    } else {
        /* the profile configuration alone */
    }
    return has;
}

/* TRUE if the objects of the transformer's profile are configured: its profile
 * configuration and, when asked for, the protect or the check state.          */
static boolean E2EXf_Has(const E2EXf_TransformerConfigType* config, uint8 object)
{
    boolean has = FALSE;

    switch (config->profile) {
        case E2EXF_PROFILE_01:
            if (config->p01 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p01->config != NULL_PTR),
                                 (boolean)(config->p01->protectState != NULL_PTR),
                                 (boolean)(config->p01->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_02:
            if (config->p02 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p02->config != NULL_PTR),
                                 (boolean)(config->p02->protectState != NULL_PTR),
                                 (boolean)(config->p02->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_04:
            if (config->p04 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p04->config != NULL_PTR),
                                 (boolean)(config->p04->protectState != NULL_PTR),
                                 (boolean)(config->p04->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_05:
            if (config->p05 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p05->config != NULL_PTR),
                                 (boolean)(config->p05->protectState != NULL_PTR),
                                 (boolean)(config->p05->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_06:
            if (config->p06 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p06->config != NULL_PTR),
                                 (boolean)(config->p06->protectState != NULL_PTR),
                                 (boolean)(config->p06->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_07:
            if (config->p07 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p07->config != NULL_PTR),
                                 (boolean)(config->p07->protectState != NULL_PTR),
                                 (boolean)(config->p07->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_11:
            if (config->p11 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p11->config != NULL_PTR),
                                 (boolean)(config->p11->protectState != NULL_PTR),
                                 (boolean)(config->p11->checkState != NULL_PTR), object);
            }
            break;
        case E2EXF_PROFILE_22:
            if (config->p22 != NULL_PTR) {
                has = E2EXf_Pick((boolean)(config->p22->config != NULL_PTR),
                                 (boolean)(config->p22->protectState != NULL_PTR),
                                 (boolean)(config->p22->checkState != NULL_PTR), object);
            }
            break;
        default:
            /* unknown profile: nothing configured */
            break;
    }
    return has;
}

/* Data length in bytes that profiles without a length parameter are configured for. */
static uint32 E2EXf_LegacyDataLength(const E2EXf_TransformerConfigType* config)
{
    uint32 retVal;

    if (config->profile == E2EXF_PROFILE_01) {
        retVal = (uint32)(config->p01->config)->DataLength / 8u;
    } else {
        retVal = (uint32)(config->p02->config)->DataLength / 8u;
    }

    return retVal;
}

static Std_ReturnType E2EXf_ProfileInit(const E2EXf_TransformerConfigType* config)
{
    Std_ReturnType result = E2E_E_OK;

    if (E2EXf_Has(config, E2EXF_OBJECT_PROTECT_STATE) == TRUE) {
        switch (config->profile) {
            case E2EXF_PROFILE_01: result = E2E_P01ProtectInit(config->p01->protectState); break;
            case E2EXF_PROFILE_02: result = E2E_P02ProtectInit(config->p02->protectState); break;
            case E2EXF_PROFILE_04: result = E2E_P04ProtectInit(config->p04->protectState); break;
            case E2EXF_PROFILE_05: result = E2E_P05ProtectInit(config->p05->protectState); break;
            case E2EXF_PROFILE_06: result = E2E_P06ProtectInit(config->p06->protectState); break;
            case E2EXF_PROFILE_07: result = E2E_P07ProtectInit(config->p07->protectState); break;
            case E2EXF_PROFILE_11: result = E2E_P11ProtectInit(config->p11->protectState); break;
            case E2EXF_PROFILE_22: result = E2E_P22ProtectInit(config->p22->protectState); break;
            default:               result = E2E_E_INPUTERR_WRONG;                                               break;
        }
    }
    if ((result == E2E_E_OK) && (E2EXf_Has(config, E2EXF_OBJECT_CHECK_STATE) == TRUE)) {
        switch (config->profile) {
            case E2EXF_PROFILE_01: result = E2E_P01CheckInit(config->p01->checkState); break;
            case E2EXF_PROFILE_02: result = E2E_P02CheckInit(config->p02->checkState); break;
            case E2EXF_PROFILE_04: result = E2E_P04CheckInit(config->p04->checkState); break;
            case E2EXF_PROFILE_05: result = E2E_P05CheckInit(config->p05->checkState); break;
            case E2EXF_PROFILE_06: result = E2E_P06CheckInit(config->p06->checkState); break;
            case E2EXF_PROFILE_07: result = E2E_P07CheckInit(config->p07->checkState); break;
            case E2EXF_PROFILE_11: result = E2E_P11CheckInit(config->p11->checkState); break;
            case E2EXF_PROFILE_22: result = E2E_P22CheckInit(config->p22->checkState); break;
            default:               result = E2E_E_INPUTERR_WRONG;                                         break;
        }
    }
    if ((result == E2E_E_OK) && (config->smConfig != NULL_PTR) && (E2EXf_Has(config, E2EXF_OBJECT_CHECK_STATE) == TRUE)) {
        if ((config->smState == NULL_PTR) || (config->smWindow == NULL_PTR)) {
            result = E2E_E_INPUTERR_NULL;
        } else {
            config->smState->ProfileStatusWindow = config->smWindow;
            result = E2E_SMCheckInit(config->smState, config->smConfig);
        }
    }
    return result;
}

static Std_ReturnType E2EXf_ProfileProtect(const E2EXf_TransformerConfigType* config, uint8* data, uint32 length)
{
    Std_ReturnType result;

    switch (config->profile) {
        case E2EXF_PROFILE_01:
            result = E2E_P01Protect(config->p01->config,
                                    config->p01->protectState, data);
            break;
        case E2EXF_PROFILE_02:
            result = E2E_P02Protect(config->p02->config,
                                    config->p02->protectState, data);
            break;
        case E2EXF_PROFILE_04:
            result = E2E_P04Protect(config->p04->config,
                                    config->p04->protectState, data, (uint16)length);
            break;
        case E2EXF_PROFILE_05:
            result = E2E_P05Protect(config->p05->config,
                                    config->p05->protectState, data, (uint16)length);
            break;
        case E2EXF_PROFILE_06:
            result = E2E_P06Protect(config->p06->config,
                                    config->p06->protectState, data, (uint16)length);
            break;
        case E2EXF_PROFILE_07:
            result = E2E_P07Protect(config->p07->config,
                                    config->p07->protectState, data, length);
            break;
        case E2EXF_PROFILE_11:
            result = E2E_P11Protect(config->p11->config,
                                    config->p11->protectState, data, (uint16)length);
            break;
        case E2EXF_PROFILE_22:
            result = E2E_P22Protect(config->p22->config,
                                    config->p22->protectState, data, (uint16)length);
            break;
        default:
            result = E2E_E_INPUTERR_WRONG;
            break;
    }
    return result;
}

/* Runs the profile check and returns the profile independent status. */
static E2E_PCheckStatusType E2EXf_ProfileCheck(const E2EXf_TransformerConfigType* config, const uint8* data,
                                               uint32 length)
{
    static const uint8   dummy = 0u;    /* profiles 1 and 2 need a valid pointer even without data */
    E2E_PCheckStatusType status;
    Std_ReturnType       result;

    switch (config->profile) {
        case E2EXF_PROFILE_01: {
            const E2E_P01ConfigType* cfg   = config->p01->config;
            E2E_P01CheckStateType*   state = config->p01->checkState;

            state->NewDataAvailable = (boolean)(data != NULL_PTR);
            result = E2E_P01Check(cfg, state, (data != NULL_PTR) ? data : &dummy);
            if (config->profileBehaviorR4_2 == FALSE) {
                state->MaxDeltaCounter = cfg->MaxDeltaCounterInit;          /* SWS_E2EXf_00142 */
            }
            status = E2E_P01MapStatusToSM(result, state->Status, config->profileBehaviorR4_2);
            break;
        }
        case E2EXF_PROFILE_02: {
            const E2E_P02ConfigType* cfg   = config->p02->config;
            E2E_P02CheckStateType*   state = config->p02->checkState;

            state->NewDataAvailable = (boolean)(data != NULL_PTR);
            result = E2E_P02Check(cfg, state, (data != NULL_PTR) ? data : &dummy);
            if (config->profileBehaviorR4_2 == FALSE) {
                state->MaxDeltaCounter = cfg->MaxDeltaCounterInit;
            }
            status = E2E_P02MapStatusToSM(result, state->Status, config->profileBehaviorR4_2);
            break;
        }
        case E2EXF_PROFILE_04: {
            E2E_P04CheckStateType* state = config->p04->checkState;

            result = E2E_P04Check(config->p04->config, state, data, (uint16)length);
            status = E2E_P04MapStatusToSM(result, state->Status);
            break;
        }
        case E2EXF_PROFILE_05: {
            E2E_P05CheckStateType* state = config->p05->checkState;

            result = E2E_P05Check(config->p05->config, state, data, (uint16)length);
            status = E2E_P05MapStatusToSM(result, state->Status);
            break;
        }
        case E2EXF_PROFILE_06: {
            E2E_P06CheckStateType* state = config->p06->checkState;

            result = E2E_P06Check(config->p06->config, state, data, (uint16)length);
            status = E2E_P06MapStatusToSM(result, state->Status);
            break;
        }
        case E2EXF_PROFILE_07: {
            E2E_P07CheckStateType* state = config->p07->checkState;

            result = E2E_P07Check(config->p07->config, state, data, length);
            status = E2E_P07MapStatusToSM(result, state->Status);
            break;
        }
        case E2EXF_PROFILE_11: {
            E2E_P11CheckStateType* state = config->p11->checkState;

            result = E2E_P11Check(config->p11->config, state, data, (uint16)length);
            status = E2E_P11MapStatusToSM(result, state->Status);
            break;
        }
        case E2EXF_PROFILE_22: {
            E2E_P22CheckStateType* state = config->p22->checkState;

            result = E2E_P22Check(config->p22->config, state, data, (uint16)length);
            status = E2E_P22MapStatusToSM(result, state->Status);
            break;
        }
        default:
            status = E2E_P_ERROR;
            break;
    }
    return status;
}

/* SWS_E2EXf_00155: with a 16 bit header behind a serializing transformer the
 * unused high nibble of the byte following the CRC is filled with 0xF.       */
static void E2EXf_FillUnusedNibble(const E2EXf_TransformerConfigType* config, uint8* data, uint32 length)
{
    uint32  byte  = 0u;
    boolean apply = FALSE;

    if (config->headerLength != 16u) {
        /* nothing to do */
    } else {
        switch (config->profile) {
            case E2EXF_PROFILE_01: {
                const E2E_P01ConfigType* cfg = config->p01->config;
                apply = (boolean)(cfg->DataIDMode != E2E_P01_DATAID_NIBBLE);
                byte  = ((uint32)cfg->CRCOffset / 8u) + 1u;
                break;
            }
            case E2EXF_PROFILE_11: {
                const E2E_P11ConfigType* cfg = config->p11->config;
                apply = (boolean)(cfg->DataIDMode != E2E_P11_DATAID_NIBBLE);
                byte  = ((uint32)cfg->CRCOffset / 8u) + 1u;
                break;
            }
            case E2EXF_PROFILE_02:
                apply = TRUE;
                byte  = ((uint32)(config->p02->config)->Offset / 8u) + 1u;
                break;
            case E2EXF_PROFILE_22:
                apply = TRUE;
                byte  = ((uint32)(config->p22->config)->Offset / 8u) + 1u;
                break;
            default:
                break;
        }
        if ((apply == TRUE) && (byte < length)) {
            data[byte] = (uint8)(data[byte] | 0xF0u);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Module API                                                                 */
/* ------------------------------------------------------------------------- */

void E2EXf_Init(const E2EXf_ConfigType* config)
{
    boolean retDone = FALSE;
    uint16 i;

    E2EXf_Initialized = FALSE;
    if ((config == NULL_PTR) || ((config->numTransformers > 0u) && (config->transformers == NULL_PTR))) {
        E2EXF_DET_REPORT(E2EXF_SID_INIT, E2EXF_E_INIT_FAILED);
    } else {
        for (i = 0u; (retDone == FALSE) && (i < config->numTransformers); i++) {
            const E2EXf_TransformerConfigType* xf = config->transformers[i];

            if ((xf == NULL_PTR) || (E2EXf_Has(xf, E2EXF_OBJECT_CONFIG) == FALSE) ||
                ((xf->headerLength % 8u) != 0u) || ((xf->upperHeaderBitsToShift % 8u) != 0u) ||
                (E2EXf_ProfileInit(xf) != E2E_E_OK)) {
                E2EXF_DET_REPORT(E2EXF_SID_INIT, E2EXF_E_INIT_FAILED);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            E2EXf_Initialized = TRUE;
        }
    }
}

void E2EXf_DeInit(void)
{
    E2EXf_Initialized = FALSE;                          /* SWS_E2EXf_00148 */
}

void E2EXf_GetVersionInfo(Std_VersionInfoType* versionInfo)
{
    if (versionInfo == NULL_PTR) {
        E2EXF_DET_REPORT(E2EXF_SID_GET_VERSION_INFO, E2EXF_E_PARAM_POINTER);
    } else {
        versionInfo->vendorID         = E2EXF_VENDOR_ID;
        versionInfo->moduleID         = E2EXF_MODULE_ID;
        versionInfo->sw_major_version = E2EXF_SW_MAJOR_VERSION;
        versionInfo->sw_minor_version = E2EXF_SW_MINOR_VERSION;
        versionInfo->sw_patch_version = E2EXF_SW_PATCH_VERSION;
    }
}

uint8 E2EXf_Protect(const E2EXf_TransformerConfigType* config, uint8* buffer, uint32* bufferLength,
                    const uint8* inputBuffer, uint32 inputBufferLength)
{
    uint8 retVal;
    uint32 headerBytes;
    uint32 upperBytes;

    if ((E2EXf_Initialized == FALSE) || (config == NULL_PTR)) {
        E2EXF_DET_REPORT(E2EXF_SID_TRANSFORMER, E2EXF_E_UNINIT);
        retVal = E_SAFETY_HARD_RUNTIMEERROR;              /* SWS_E2EXf_00133 */
    } else {
        headerBytes = (uint32)config->headerLength / 8u;
        upperBytes  = (uint32)config->upperHeaderBitsToShift / 8u;

        /* SWS_E2EXf_00102 / SWS_E2EXf_00106 */
        if ((buffer == NULL_PTR) || (bufferLength == NULL_PTR) || (inputBufferLength < upperBytes) ||
            ((config->inPlace == FALSE) && (inputBuffer == NULL_PTR)) || (E2EXf_Has(config, E2EXF_OBJECT_PROTECT_STATE) == FALSE)) {
            E2EXF_DET_REPORT(E2EXF_SID_TRANSFORMER, E2EXF_E_PARAM_POINTER);
            retVal = E_SAFETY_HARD_RUNTIMEERROR;
        } else {
            if (config->inPlace == TRUE) {
                /* The data sits behind the reserved header space: pull the upper header to the front. */
                if ((upperBytes > 0u) && (headerBytes > 0u)) {
                    (void)memmove(buffer, &buffer[headerBytes], (size_t)upperBytes);       /* SWS_E2EXf_00108 */
                }
            } else {
                if (upperBytes > 0u) {
                    (void)memcpy(buffer, inputBuffer, (size_t)upperBytes);                 /* SWS_E2EXf_00109 */
                }
                (void)memcpy(&buffer[upperBytes + headerBytes], &inputBuffer[upperBytes],
                             (size_t)(inputBufferLength - upperBytes));                    /* SWS_E2EXf_00115 */
            }
            *bufferLength = inputBufferLength + headerBytes;                               /* SWS_E2EXf_00111 */

            if (config->disableEndToEndCheck == TRUE) {
                retVal = E_OK;                                                               /* SWS_E2EXf_00154 */
            } else if ((E2EXf_IsLegacyProfile(config->profile) == TRUE) &&
                (*bufferLength != E2EXf_LegacyDataLength(config))) {
                retVal = E_SAFETY_HARD_RUNTIMEERROR;                                         /* SWS_E2EXf_00139 */
            } else if ((config->profile != E2EXF_PROFILE_07) && (*bufferLength > 0xFFFFu)) {
                retVal = E_SAFETY_HARD_RUNTIMEERROR;
            } else {
                E2EXf_FillUnusedNibble(config, buffer, *bufferLength);

                retVal = (E2EXf_ProfileProtect(config, buffer, *bufferLength) == E2E_E_OK)
                           ? (uint8)E_OK : (uint8)E_SAFETY_HARD_RUNTIMEERROR;                  /* SWS_E2EXf_00018 */
            }
        }
    }

    return retVal;
}

uint8 E2EXf_Check(const E2EXf_TransformerConfigType* config, uint8* buffer, uint32* bufferLength,
                  const uint8* inputBuffer, uint32 inputBufferLength)
{
    uint8 retVal;
    boolean retDone = FALSE;
    const uint8*         data;
    uint32               headerBytes;
    uint32               upperBytes;
    E2E_PCheckStatusType status;
    uint8                result;

    if ((E2EXf_Initialized == FALSE) || (config == NULL_PTR)) {
        E2EXF_DET_REPORT(E2EXF_SID_INV_TRANSFORMER, E2EXF_E_UNINIT);
        retVal = E_SAFETY_HARD_RUNTIMEERROR;
    } else {
        headerBytes = (uint32)config->headerLength / 8u;
        upperBytes  = (uint32)config->upperHeaderBitsToShift / 8u;
        data        = (config->inPlace == TRUE) ? buffer : inputBuffer;

        /* SWS_E2EXf_00105 / SWS_E2EXf_00103 */
        if ((bufferLength == NULL_PTR) || (E2EXf_Has(config, E2EXF_OBJECT_CHECK_STATE) == FALSE) ||
            ((config->inPlace == FALSE) && (buffer == NULL_PTR)) ||
            ((data == NULL_PTR) && (inputBufferLength != 0u)) ||
            ((data != NULL_PTR) && (inputBufferLength < (headerBytes + upperBytes)))) {
            E2EXF_DET_REPORT(E2EXF_SID_INV_TRANSFORMER, E2EXF_E_PARAM_POINTER);
            retVal = E_SAFETY_HARD_RUNTIMEERROR;
        } else {
            if ((data != NULL_PTR) && (inputBufferLength == 0u)) {
                data = NULL_PTR;                                /* an empty buffer is "no new data" as well */
            }

            if (config->disableEndToEndCheck == TRUE) {
                result = E_OK;                                                             /* SWS_E2EXf_00154 */
            } else if ((data != NULL_PTR) && (E2EXf_IsLegacyProfile(config->profile) == TRUE) &&
                (inputBufferLength != E2EXf_LegacyDataLength(config))) {
                retVal = E_SAFETY_HARD_RUNTIMEERROR;                                     /* SWS_E2EXf_00140/141 */
                retDone = TRUE;
            } else if ((config->profile != E2EXF_PROFILE_07) && (inputBufferLength > 0xFFFFu)) {
                retVal = E_SAFETY_HARD_RUNTIMEERROR;
                retDone = TRUE;
            } else {
                status = E2EXf_ProfileCheck(config, data, (data != NULL_PTR) ? inputBufferLength : 0u);

                if (config->smConfig == NULL_PTR) {
                    result = (uint8)(0x60u | ((uint8)status & 0x0Fu));                     /* SWS_E2EXf_00169 */
                } else if (E2E_SMCheck(status, config->smConfig, config->smState) != E2E_E_OK) {
                    result = E_SAFETY_SOFT_RUNTIMEERROR;                                   /* SWS_E2EXf_00027 */
                } else {
                    result = (uint8)((((uint8)config->smState->SMState & 0x0Fu) << 4) | ((uint8)status & 0x0Fu));
                }
            }
            if (retDone == FALSE) {
                /* Remove the E2E header from the data handed on to the next transformer. */
                if (data == NULL_PTR) {
                    *bufferLength = 0u;                                                        /* SWS_E2EXf_00114 */
                } else {
                    if (config->inPlace == TRUE) {
                        if ((upperBytes > 0u) && (headerBytes > 0u)) {
                            (void)memmove(&buffer[headerBytes], buffer, (size_t)upperBytes);   /* SWS_E2EXf_00112 */
                        }
                    } else {
                        if (upperBytes > 0u) {
                            (void)memcpy(buffer, inputBuffer, (size_t)upperBytes);             /* SWS_E2EXf_00113 */
                        }
                        (void)memcpy(&buffer[upperBytes], &inputBuffer[upperBytes + headerBytes],
                                     (size_t)(inputBufferLength - upperBytes - headerBytes));  /* SWS_E2EXf_00116 */
                    }
                    *bufferLength = inputBufferLength - headerBytes;
                }
                retVal = result;
            }
        }
    }

    return retVal;
}
