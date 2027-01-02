/* Transformer chains as the RTE executes them:
 *   SOME/IP serializer -> E2E profile 4 (out-of-place)   for data sent through LdCom
 *   COM based serializer -> E2E profile 5 (in-place)     for a Com signal group array      */
#include "SomeIpXf.h"
#include "ComXf.h"
#include "E2EXf.h"
#include "Det.h"
#include "utest.h"

typedef struct { uint8 count; uint16 values[6]; } Samples;
typedef struct { uint32 timestamp; sint16 temperature; Samples samples; } Status;

static const SomeIpXf_TypeType SamplesType =
    SOMEIPXF_DYNAMIC_ARRAY_TYPE(Samples, count, values, &SomeIpXf_Type_uint16, 6u, 2u, 0u);
static const SomeIpXf_MemberType StatusMembers[] = {
    SOMEIPXF_MEMBER(Status, timestamp, &SomeIpXf_Type_uint32),
    SOMEIPXF_MEMBER(Status, temperature, &SomeIpXf_Type_sint16),
    SOMEIPXF_MEMBER(Status, samples, &SamplesType)
};
static const SomeIpXf_TypeType StatusDesc = SOMEIPXF_STRUCT_TYPE(Status, StatusMembers, 0u);
static uint16 StatusSession;
static const SomeIpXf_SRConfigType StatusSer = {
    &StatusDesc, SOMEIPXF_BIG_ENDIAN, 1u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, &StatusSession, 40u
};
static const SomeIpXf_SRConfigType* const SerList[] = { &StatusSer };
static const SomeIpXf_ConfigType SerCfg = { SerList, 1u };

static const E2E_P04ConfigType StatusP04 = { 0x00C0FFEEu, 64u, 160u, 1024u, 1u };
static E2E_P04ProtectStateType StatusTx;
static E2E_P04CheckStateType   StatusRx;
static const E2E_SMConfigType  Sm = { 4u, 1u, 1u, 2u, 1u, 2u, 1u, 2u, 4u, FALSE, TRUE };
static E2E_SMCheckStateType    StatusSm;
static uint8                   StatusWindow[4];
static const E2EXf_P04Type StatusE2E_Objects = { &StatusP04, &StatusTx, &StatusRx };
static const E2EXf_TransformerConfigType StatusE2E = {
    .profile = E2EXF_PROFILE_04, .p04 = &StatusE2E_Objects,
    .smConfig = &Sm, .smState = &StatusSm, .smWindow = StatusWindow,
    .inPlace = FALSE, .headerLength = 96u, .upperHeaderBitsToShift = 64u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

typedef struct { uint16 front; uint16 rear; uint8 quality; } Speeds;
/* array: [0..1] CRC, [2] counter (E2E profile 5), [3..4] front, [5..6] rear, [7] quality */
static const ComXf_SignalMappingType SpeedsMap[] = {
    COMXF_MAPPING(Speeds, front,   COMXF_UINT16, 24u, 16u, COMXF_LITTLE_ENDIAN),
    COMXF_MAPPING(Speeds, rear,    COMXF_UINT16, 40u, 16u, COMXF_LITTLE_ENDIAN),
    COMXF_MAPPING(Speeds, quality, COMXF_UINT8,  56u, 8u,  COMXF_LITTLE_ENDIAN)
};
static const ComXf_TransformerConfigType SpeedsSer = { SpeedsMap, 3u, 8u, 0xFFu };
static const E2E_P05ConfigType SpeedsP05 = { 0u, 64u, 0x0BB8u, 2u };
static E2E_P05ProtectStateType SpeedsTx;
static E2E_P05CheckStateType   SpeedsRx;
static E2E_SMCheckStateType    SpeedsSm;
static uint8                   SpeedsWindow[4];
static const E2EXf_P05Type SpeedsE2E_Objects = { &SpeedsP05, &SpeedsTx, &SpeedsRx };
static const E2EXf_TransformerConfigType SpeedsE2E = {
    .profile = E2EXF_PROFILE_05, .p05 = &SpeedsE2E_Objects,
    .smConfig = &Sm, .smState = &SpeedsSm, .smWindow = SpeedsWindow,
    .inPlace = TRUE, .headerLength = 0u, .upperHeaderBitsToShift = 0u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

static const E2EXf_TransformerConfigType* const E2EList[] = { &StatusE2E, &SpeedsE2E };
static const E2EXf_ConfigType E2ECfg = { E2EList, 2u };

static void setup(void)
{
    Det_Init(NULL_PTR);
    SomeIpXf_Init(&SerCfg);
    ComXf_Init(NULL_PTR);
    E2EXf_Init(&E2ECfg);
}

static void test_someip_e2e_chain(void)
{
    const Status sent = { 0x00012345u, -40, { 3u, { 100u, 200u, 300u, 0u, 0u, 0u } } };
    Status received;
    uint8  serialized[40];
    uint8  wire[52];
    uint8  unprotected[52];
    uint32 serializedLength = 0u;
    uint32 wireLength = 0u;
    uint32 unprotectedLength = 0u;
    uint8  rc;
    uint8  cycle;

    setup();
    for (cycle = 0u; cycle < 3u; cycle++) {
        /* sender: Rte_Write */
        UT_REQUIRE_EQ(SomeIpXf_SR_Serialize(&StatusSer, serialized, &serializedLength, &sent), E_OK);
        UT_REQUIRE_EQ(serializedLength, 8 + 4 + 2 + 2 + 6);
        UT_REQUIRE_EQ(E2EXf_Protect(&StatusE2E, wire, &wireLength, serialized, serializedLength), E_OK);
        UT_REQUIRE_EQ(wireLength, serializedLength + 12u);

        /* receiver: Rte_Read */
        memset(&received, 0, sizeof(received));
        rc = E2EXf_Check(&StatusE2E, unprotected, &unprotectedLength, wire, wireLength);
        UT_CHECK_EQ(rc, (cycle == 0u) ? E_SAFETY_INIT_OK : E_OK);
        UT_CHECK(XFRM_IS_HARD_ERROR(rc) == 0);
        UT_REQUIRE_EQ(SomeIpXf_SR_Deserialize(&StatusSer, unprotected, unprotectedLength, &received), E_OK);
        UT_CHECK_EQ(received.timestamp, 0x00012345);
        UT_CHECK_EQ(received.temperature, -40);
        UT_CHECK_EQ(received.samples.count, 3);
        UT_CHECK_EQ(received.samples.values[2], 300);
    }

    /* a bit flip on the bus is detected by E2E before the deserializer sees the data */
    UT_REQUIRE_EQ(SomeIpXf_SR_Serialize(&StatusSer, serialized, &serializedLength, &sent), E_OK);
    UT_REQUIRE_EQ(E2EXf_Protect(&StatusE2E, wire, &wireLength, serialized, serializedLength), E_OK);
    wire[wireLength - 1u] ^= 0x80u;
    rc = E2EXf_Check(&StatusE2E, unprotected, &unprotectedLength, wire, wireLength);
    UT_CHECK_EQ(rc, E_SAFETY_VALID_ERR);

    /* nothing received in this cycle: the chain reports it without touching the data */
    rc = E2EXf_Check(&StatusE2E, unprotected, &unprotectedLength, NULL_PTR, 0u);
    UT_CHECK_EQ(rc & 0x0Fu, 0x05);
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&StatusSer, NULL_PTR, 0u, &received), E_NO_DATA);
}

static void test_com_based_e2e_chain(void)
{
    const Speeds sent = { 1200u, 1195u, 3u };
    Speeds received;
    uint8  array[8];
    uint32 length = 0u;
    uint32 checkedLength = 0u;
    uint8  rc;

    setup();
    /* sender: the array is what Com_SendSignalGroupArray gets */
    UT_REQUIRE_EQ(ComXf_Serialize(&SpeedsSer, array, &length, &sent), E_OK);
    UT_REQUIRE_EQ(E2EXf_Protect(&SpeedsE2E, array, &length, NULL_PTR, length), E_OK);
    UT_REQUIRE_EQ(length, 8);
    UT_CHECK_EQ(array[2], 0x00);                    /* counter */
    UT_CHECK_EQ(array[3], 0xB0);                    /* 1200 = 0x04B0 */
    UT_CHECK_EQ(array[4], 0x04);

    /* receiver: the array comes from Com_ReceiveSignalGroupArray */
    rc = E2EXf_Check(&SpeedsE2E, array, &checkedLength, NULL_PTR, length);
    UT_CHECK_EQ(rc, E_SAFETY_INIT_OK);
    memset(&received, 0, sizeof(received));
    UT_REQUIRE_EQ(ComXf_Deserialize(&SpeedsSer, array, checkedLength, &received), E_OK);
    UT_CHECK_EQ(received.front, 1200);
    UT_CHECK_EQ(received.rear, 1195);
    UT_CHECK_EQ(received.quality, 3);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

int main(void)
{
    UT_RUN(test_someip_e2e_chain);
    UT_RUN(test_com_based_e2e_chain);
    return UT_RESULT();
}
