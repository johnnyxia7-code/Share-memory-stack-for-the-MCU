/**
 * @file    E2EXf.h
 * @brief   E2E Transformer (SWS_E2ETransformer).
 *
 * Protects serialized data with an E2E profile on the sender side and checks
 * it on the receiver side, including the E2E state machine.  The functions
 * E2EXf_<transformerId> / E2EXf_Inv_<transformerId> of the ECU configuration
 * are one-line wrappers around E2EXf_Protect / E2EXf_Check.
 *
 * Buffer handling (lengths in bits as in the system description):
 *  - headerLength: size of the E2E header this transformer inserts.  It is 0
 *    when the header space is already part of the data, which is the case
 *    behind the COM based transformer (signal group array).
 *  - upperHeaderBitsToShift: size of the header of the preceding transformer
 *    that has to stay in front of the E2E header (64 for SOME/IP).
 *  - in-place, protect: the data is expected at buffer + headerLength/8; the
 *    upper header is moved to the front and the gap becomes the E2E header.
 *  - in-place, check: the upper header is moved back; the result starts at
 *    buffer + headerLength/8 and is *bufferLength bytes long.
 *
 * Supported profiles: 1, 2, 4, 5, 6, 7, 11, 22.  Not supported: the method
 * aware profiles (4m, 7m, 8m, 44m) and the forward functions.
 */
#ifndef E2EXF_H
#define E2EXF_H

#include "TransformerTypes.h"
#include "E2E.h"

#define E2EXF_VENDOR_ID                   STD_VENDOR_ID
#define E2EXF_MODULE_ID                   176u
#define E2EXF_SW_MAJOR_VERSION            1u
#define E2EXF_SW_MINOR_VERSION            0u
#define E2EXF_SW_PATCH_VERSION            0u

/* Service IDs */
#define E2EXF_SID_GET_VERSION_INFO        0x00u
#define E2EXF_SID_INIT                    0x01u
#define E2EXF_SID_DEINIT                  0x02u
#define E2EXF_SID_TRANSFORMER             0x03u
#define E2EXF_SID_INV_TRANSFORMER         0x04u

/* Development errors */
#define E2EXF_E_UNINIT                    0x01u
#define E2EXF_E_INIT_FAILED               0x02u
#define E2EXF_E_PARAM                     0x03u
#define E2EXF_E_PARAM_POINTER             0x04u

typedef enum {
    E2EXF_PROFILE_01 = 0,
    E2EXF_PROFILE_02,
    E2EXF_PROFILE_04,
    E2EXF_PROFILE_05,
    E2EXF_PROFILE_06,
    E2EXF_PROFILE_07,
    E2EXF_PROFILE_11,
    E2EXF_PROFILE_22
} E2EXf_ProfileType;

/** One E2E protected data element (sender side, receiver side or both). */
/* Configuration and state objects of one profile instance.  A transformer
 * refers to exactly one of these, through the member that belongs to its
 * profile, so every object is reached with its own type.                     */
typedef struct {
    const E2E_P01ConfigType* config;
    E2E_P01ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P01CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P01Type;

typedef struct {
    const E2E_P02ConfigType* config;
    E2E_P02ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P02CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P02Type;

typedef struct {
    const E2E_P04ConfigType* config;
    E2E_P04ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P04CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P04Type;

typedef struct {
    const E2E_P05ConfigType* config;
    E2E_P05ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P05CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P05Type;

typedef struct {
    const E2E_P06ConfigType* config;
    E2E_P06ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P06CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P06Type;

typedef struct {
    const E2E_P07ConfigType* config;
    E2E_P07ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P07CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P07Type;

typedef struct {
    const E2E_P11ConfigType* config;
    E2E_P11ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P11CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P11Type;

typedef struct {
    const E2E_P22ConfigType* config;
    E2E_P22ProtectStateType* protectState;     /**< NULL_PTR on a receiver */
    E2E_P22CheckStateType*   checkState;       /**< NULL_PTR on a sender   */
} E2EXf_P22Type;

typedef struct {
    E2EXf_ProfileType       profile;
    const E2EXf_P01Type*    p01;                /**< profile 1, else NULL_PTR */
    const E2EXf_P02Type*    p02;                /**< profile 2, else NULL_PTR */
    const E2EXf_P04Type*    p04;                /**< profile 4, else NULL_PTR */
    const E2EXf_P05Type*    p05;                /**< profile 5, else NULL_PTR */
    const E2EXf_P06Type*    p06;                /**< profile 6, else NULL_PTR */
    const E2EXf_P07Type*    p07;                /**< profile 7, else NULL_PTR */
    const E2EXf_P11Type*    p11;                /**< profile 11, else NULL_PTR */
    const E2EXf_P22Type*    p22;                /**< profile 22, else NULL_PTR */
    const E2E_SMConfigType* smConfig;           /**< NULL_PTR: disableEndToEndStateMachine             */
    E2E_SMCheckStateType*   smState;
    uint8*                  smWindow;           /**< smConfig->WindowSizeValid bytes                   */
    boolean                 inPlace;
    uint16                  headerLength;           /**< [bits], multiple of 8                         */
    uint16                  upperHeaderBitsToShift; /**< [bits], multiple of 8                         */
    boolean                 profileBehaviorR4_2;    /**< profiles 1 and 2: TRUE = R4_2, FALSE = PRE_R4_2 */
    boolean                 disableEndToEndCheck;   /**< only do the buffer handling                   */
} E2EXf_TransformerConfigType;

typedef struct E2EXf_ConfigType_s {
    const E2EXf_TransformerConfigType* const* transformers;
    uint16                                    numTransformers;
} E2EXf_ConfigType;

void E2EXf_Init(const E2EXf_ConfigType* config);
void E2EXf_DeInit(void);
void E2EXf_GetVersionInfo(Std_VersionInfoType* versionInfo);

/**
 * Protect function behind E2EXf_<transformerId>.
 * @param inputBuffer  out-of-place: data to protect; in-place: ignored.
 */
uint8 E2EXf_Protect(const E2EXf_TransformerConfigType* config, uint8* buffer, uint32* bufferLength,
                    const uint8* inputBuffer, uint32 inputBufferLength);

/**
 * Check function behind E2EXf_Inv_<transformerId>.  A call with no data
 * (NULL_PTR and inputBufferLength 0) reports "no new data" to the profile and
 * to the state machine, which is how timeouts are detected.
 * @return E_OK, an E_SAFETY_* code (high nibble: state machine state, low
 *         nibble: check status) or E_SAFETY_HARD_RUNTIMEERROR.
 */
uint8 E2EXf_Check(const E2EXf_TransformerConfigType* config, uint8* buffer, uint32* bufferLength,
                  const uint8* inputBuffer, uint32 inputBufferLength);

#endif /* E2EXF_H */
