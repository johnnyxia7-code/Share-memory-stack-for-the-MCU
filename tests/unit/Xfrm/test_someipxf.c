/* Unit test of the SOME/IP transformer. */
#include "SomeIpXf.h"
#include "Det.h"
#include "utest.h"

/* ---- data types ----------------------------------------------------------- */
typedef struct { uint8 count; uint16 values[4]; } DynU16;
typedef struct { uint32 a; float32 b[2]; } Inner;
typedef struct { uint8 id; Inner inner; DynU16 dyn; sint16 tail; boolean flag; } Outer;

static const SomeIpXf_TypeType FloatArr2 =
    SOMEIPXF_ARRAY_TYPE(float32[2], &SomeIpXf_Type_float32, 2u, 0u);
static const SomeIpXf_MemberType InnerMembers[] = {
    SOMEIPXF_MEMBER(Inner, a, &SomeIpXf_Type_uint32),
    SOMEIPXF_MEMBER(Inner, b, &FloatArr2)
};
static const SomeIpXf_TypeType InnerType    = SOMEIPXF_STRUCT_TYPE(Inner, InnerMembers, 0u);
static const SomeIpXf_TypeType InnerTypeLen = SOMEIPXF_STRUCT_TYPE(Inner, InnerMembers, 2u);
static const SomeIpXf_TypeType DynType =
    SOMEIPXF_DYNAMIC_ARRAY_TYPE(DynU16, count, values, &SomeIpXf_Type_uint16, 4u, 0u, 0u);
static const SomeIpXf_TypeType DynTypeAligned =
    SOMEIPXF_DYNAMIC_ARRAY_TYPE(DynU16, count, values, &SomeIpXf_Type_uint16, 4u, 1u, 4u);
static const SomeIpXf_MemberType OuterMembers[] = {
    SOMEIPXF_MEMBER(Outer, id, &SomeIpXf_Type_uint8),
    SOMEIPXF_MEMBER(Outer, inner, &InnerType),
    SOMEIPXF_MEMBER(Outer, dyn, &DynType),
    SOMEIPXF_MEMBER(Outer, tail, &SomeIpXf_Type_sint16),
    SOMEIPXF_MEMBER(Outer, flag, &SomeIpXf_Type_boolean)
};
static const SomeIpXf_TypeType OuterType = SOMEIPXF_STRUCT_TYPE(Outer, OuterMembers, 0u);
static const SomeIpXf_MemberType OuterMembersExt[] = {
    SOMEIPXF_MEMBER(Outer, id, &SomeIpXf_Type_uint8),
    SOMEIPXF_MEMBER(Outer, inner, &InnerTypeLen),
    SOMEIPXF_MEMBER(Outer, dyn, &DynTypeAligned),
    SOMEIPXF_MEMBER(Outer, tail, &SomeIpXf_Type_sint16),
    SOMEIPXF_MEMBER(Outer, flag, &SomeIpXf_Type_boolean)
};
static const SomeIpXf_TypeType OuterTypeExt = SOMEIPXF_STRUCT_TYPE(Outer, OuterMembersExt, 0u);

static uint16 Session;
static const SomeIpXf_SRConfigType CfgBe  = { &OuterType, SOMEIPXF_BIG_ENDIAN, 3u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, &Session, 64u };
static const SomeIpXf_SRConfigType CfgLe  = { &OuterType, SOMEIPXF_LITTLE_ENDIAN, 3u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, NULL_PTR, 64u };
static const SomeIpXf_SRConfigType CfgExt = { &OuterTypeExt, SOMEIPXF_BIG_ENDIAN, 3u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, NULL_PTR, 64u };
static const SomeIpXf_SRConfigType CfgSmall = { &OuterType, SOMEIPXF_BIG_ENDIAN, 3u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, NULL_PTR, 20u };
static const SomeIpXf_SRConfigType CfgTrigger = { NULL_PTR, SOMEIPXF_BIG_ENDIAN, 1u, SOMEIPXF_MESSAGE_TYPE_REQUEST_NO_RETURN, NULL_PTR, 8u };

static const SomeIpXf_SRConfigType* const SrList[] = { &CfgBe };
static const SomeIpXf_ConfigType ModuleCfg = { SrList, 1u };

/* Client/server: Std_ReturnType Add(IN uint16 a, IN uint16 b, OUT uint32 sum) */
static const SomeIpXf_TypeType* const AddReq[] = { &SomeIpXf_Type_uint16, &SomeIpXf_Type_uint16 };
static const SomeIpXf_TypeType* const AddRsp[] = { &SomeIpXf_Type_uint32 };
static const SomeIpXf_CSConfigType CsCfg = { AddReq, 2u, AddRsp, 1u, SOMEIPXF_BIG_ENDIAN, 2u, TRUE, TRUE, 32u };

static const Outer Sample = { 0x11u, { 0x01020304u, { 1.0f, -2.0f } }, { 2u, { 0xAABBu, 0xCCDDu, 0u, 0u } }, -2, TRUE };

static void setup(void)
{
    Det_Init(NULL_PTR);
    SomeIpXf_Init(&ModuleCfg);
}

static void test_sender_receiver_big_endian(void)
{
    static const uint8 expected[32] = {
        0x00, 0x00, 0x00, 0x01, 0x01, 0x03, 0x02, 0x00,     /* request id (session 1), versions, NOTIFICATION, E_OK */
        0x11,
        0x01, 0x02, 0x03, 0x04,
        0x3F, 0x80, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00,     /* 1.0f, -2.0f */
        0x00, 0x00, 0x00, 0x04, 0xAA, 0xBB, 0xCC, 0xDD,     /* 32 bit length field in bytes, two elements */
        0xFF, 0xFE,
        0x01
    };
    uint8  buffer[64];
    uint32 length = 0u;
    Outer  out;

    setup();
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, buffer, &length, &Sample), E_OK);
    UT_REQUIRE_EQ(length, 32);
    UT_CHECK_MEM(buffer, expected, 32);

    memset(&out, 0, sizeof(out));
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, length, &out), E_OK);
    UT_CHECK_EQ(out.id, 0x11);
    UT_CHECK_EQ(out.inner.a, 0x01020304);
    UT_CHECK(out.inner.b[0] == 1.0f);
    UT_CHECK(out.inner.b[1] == -2.0f);
    UT_CHECK_EQ(out.dyn.count, 2);
    UT_CHECK_EQ(out.dyn.values[1], 0xCCDD);
    UT_CHECK_EQ(out.tail, -2);
    UT_CHECK_EQ(out.flag, TRUE);

    /* session handling: counter increments and wraps from 0xFFFF to 1 */
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, buffer, &length, &Sample), E_OK);
    UT_CHECK_EQ(buffer[3], 0x02);
    Session = 0xFFFFu;
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, buffer, &length, &Sample), E_OK);
    UT_CHECK_EQ(buffer[2], 0xFF);
    UT_CHECK_EQ(buffer[3], 0xFF);
    UT_CHECK_EQ(Session, 1);

    /* data appended by a newer sender is ignored */
    buffer[32] = 0x55u;
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, 33u, &out), E_OK);
}

static void test_sender_receiver_little_endian(void)
{
    uint8  buffer[64];
    uint32 length = 0u;
    Outer  out;

    setup();
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgLe, buffer, &length, &Sample), E_OK);
    UT_REQUIRE_EQ(length, 32);
    UT_CHECK_EQ(buffer[2], 0x00);       /* no session handling: request id 0 */
    UT_CHECK_EQ(buffer[3], 0x00);
    UT_CHECK_EQ(buffer[9], 0x04);       /* uint32 little endian */
    UT_CHECK_EQ(buffer[12], 0x01);
    UT_CHECK_EQ(buffer[21], 0x04);      /* length field little endian */
    UT_CHECK_EQ(buffer[25], 0xBB);
    UT_CHECK_EQ(buffer[29], 0xFE);
    memset(&out, 0, sizeof(out));
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgLe, buffer, length, &out), E_OK);
    UT_CHECK_EQ(memcmp(&out.inner, &Sample.inner, sizeof(Inner)), 0);
    UT_CHECK_EQ(out.dyn.values[0], 0xAABB);
    UT_CHECK_EQ(out.tail, -2);
}

static void test_length_fields_and_alignment(void)
{
    static const uint8 expected[] = {
        0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x02, 0x00,
        0x11,
        0x00, 0x0C,                                         /* struct length field (16 bit) */
        0x01, 0x02, 0x03, 0x04, 0x3F, 0x80, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00,
        0x04,                                               /* array length field (8 bit) */
        0xAA, 0xBB, 0xCC, 0xDD,
        /* position 28 is already a multiple of 4: no padding */
        0xFF, 0xFE,
        0x01
    };
    /* the same message from a newer sender: struct grown by two bytes, array holds 5 elements */
    static const uint8 extended[] = {
        0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x02, 0x00,
        0x11,
        0x00, 0x0E,
        0x01, 0x02, 0x03, 0x04, 0x3F, 0x80, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00, 0x99, 0x98,
        0x0A,
        0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04, 0x00, 0x05,
        0x12, 0x34,                                         /* offset 36 is aligned: no padding */
        0x00
    };
    uint8  buffer[64];
    uint32 length = 0u;
    Outer  out;

    setup();
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgExt, buffer, &length, &Sample), E_OK);
    UT_REQUIRE_EQ(length, sizeof(expected));
    UT_CHECK_MEM(buffer, expected, sizeof(expected));
    memset(&out, 0, sizeof(out));
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgExt, buffer, length, &out), E_OK);
    UT_CHECK_EQ(out.dyn.count, 2);
    UT_CHECK_EQ(out.tail, -2);

    memset(&out, 0, sizeof(out));
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgExt, extended, sizeof(extended), &out), E_OK);
    UT_CHECK_EQ(out.inner.a, 0x01020304);           /* unknown struct tail skipped */
    UT_CHECK_EQ(out.dyn.count, 4);                  /* capacity is 4: fifth element skipped */
    UT_CHECK_EQ(out.dyn.values[3], 4);
    UT_CHECK_EQ(out.tail, 0x1234);
    UT_CHECK_EQ(out.flag, FALSE);

    /* odd number of elements: padding is inserted before the following member */
    {
        Outer odd = Sample;
        odd.dyn.count = 1u;
        UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgExt, buffer, &length, &odd), E_OK);
        UT_REQUIRE_EQ(length, 31);                  /* ... 0x02 AA BB | 2 bytes padding | FF FE | 01 */
        UT_CHECK_EQ(buffer[23], 0x02);
        UT_CHECK_EQ(buffer[26], 0x00);
        UT_CHECK_EQ(buffer[27], 0x00);
        UT_CHECK_EQ(buffer[28], 0xFF);
        memset(&out, 0, sizeof(out));
        UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgExt, buffer, length, &out), E_OK);
        UT_CHECK_EQ(out.dyn.count, 1);
        UT_CHECK_EQ(out.tail, -2);
        UT_CHECK_EQ(out.flag, TRUE);
    }
}

static void test_sender_receiver_errors(void)
{
    uint8  buffer[64];
    uint32 length = 0u;
    Outer  out;
    Outer  bad = Sample;

    setup();
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, NULL_PTR, 0u, &out), E_NO_DATA);
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgSmall, buffer, &length, &Sample), E_SER_GENERIC_ERROR);  /* buffer too small */
    bad.dyn.count = 5u;                                                                             /* exceeds capacity */
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, buffer, &length, &bad), E_SER_GENERIC_ERROR);

    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, buffer, &length, &Sample), E_OK);
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, 7u, &out), E_SER_MALFORMED_MESSAGE);
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, length - 1u, &out), E_SER_MALFORMED_MESSAGE);
    buffer[4] = 0x02u;
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, length, &out), E_SER_WRONG_PROTOCOL_VERSION);
    buffer[4] = 0x01u;
    buffer[5] = 0x04u;
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, length, &out), E_SER_WRONG_INTERFACE_VERSION);
    buffer[5] = 0x03u;
    buffer[6] = SOMEIPXF_MESSAGE_TYPE_REQUEST;
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, length, &out), E_SER_WRONG_MESSAGE_TYPE);
    buffer[6] = SOMEIPXF_MESSAGE_TYPE_NOTIFICATION;
    buffer[24] = 0x40u;                                         /* array length beyond the message */
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgBe, buffer, length, &out), E_SER_MALFORMED_MESSAGE);

    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, NULL_PTR, &length, &Sample), E_SER_GENERIC_ERROR);
    SomeIpXf_DeInit();
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgBe, buffer, &length, &Sample), E_SER_GENERIC_ERROR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

/* Data types are walked with a stack of fixed size: eight levels of structures
 * or arrays around a basic type are accepted, a ninth level is rejected.      */
static const SomeIpXf_TypeType Nest[9] = {
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[1], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[2], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[3], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[4], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[5], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[6], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[7], 1u, 0u),
    SOMEIPXF_ARRAY_TYPE(uint8, &Nest[8], 1u, 1u),       /* with a length field */
    SOMEIPXF_ARRAY_TYPE(uint8, &SomeIpXf_Type_uint8, 1u, 0u)
};
static const SomeIpXf_SRConfigType CfgNest8 = { &Nest[1], SOMEIPXF_BIG_ENDIAN, 3u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, NULL_PTR, 16u };
static const SomeIpXf_SRConfigType CfgNest9 = { &Nest[0], SOMEIPXF_BIG_ENDIAN, 3u, SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, NULL_PTR, 16u };

static void test_nesting_limit(void)
{
    static const uint8 expected[10] = { 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x02, 0x00, 0x01, 0x5A };
    uint8  buffer[16];
    uint32 length = 0u;
    uint8  value  = 0x5Au;
    uint8  out    = 0u;

    setup();
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgNest8, buffer, &length, &value), E_OK);
    UT_CHECK_EQ(length, 10);
    UT_CHECK_MEM(buffer, expected, 10u);
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgNest8, buffer, length, &out), E_OK);
    UT_CHECK_EQ(out, 0x5A);

    out = 0u;
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgNest9, buffer, &length, &value), E_SER_GENERIC_ERROR);
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgNest9, expected, 10u, &out), E_SER_MALFORMED_MESSAGE);
    UT_CHECK_EQ(out, 0);
}

static void test_external_trigger(void)
{
    uint8  buffer[8];
    uint32 length = 0u;

    setup();
    UT_CHECK_EQ(SomeIpXf_SR_Serialize(&CfgTrigger, buffer, &length, NULL_PTR), E_OK);
    UT_CHECK_EQ(length, 8);
    UT_CHECK_EQ(buffer[6], SOMEIPXF_MESSAGE_TYPE_REQUEST_NO_RETURN);
    UT_CHECK_EQ(SomeIpXf_SR_Deserialize(&CfgTrigger, buffer, length, NULL_PTR), E_OK);
}

static void test_client_server(void)
{
    static const uint8 expectedRequest[]  = { 0x12, 0x34, 0x00, 0x07, 0x01, 0x02, 0x00, 0x00, 0x00, 0x05, 0x00, 0x06 };
    static const uint8 expectedResponse[] = { 0x12, 0x34, 0x00, 0x07, 0x01, 0x02, 0x80, 0x00, 0x00, 0x00, 0x00, 0x0B };
    const Rte_Cs_TransactionHandleType handle = { 0x1234u, 0x0007u };
    Rte_Cs_TransactionHandleType rxHandle = { 0u, 0u };
    uint16 a = 5u, b = 6u, ra = 0u, rb = 0u;
    uint32 sum = 11u, rsum = 0u;
    const void* reqArgs[2];
    void* reqOut[2];
    const void* rspArgs[1];
    void* rspOut[1];
    uint8  buffer[32];
    uint32 length = 0u;
    Std_ReturnType rv = 0xEEu;
    Std_MessageTypeType mt = 0xFFu;
    Std_MessageResultType mr = 0xFFu;

    reqArgs[0] = &a; reqArgs[1] = &b;
    reqOut[0] = &ra; reqOut[1] = &rb;
    rspArgs[0] = &sum;
    rspOut[0] = &rsum;

    setup();
    /* client -> server */
    UT_CHECK_EQ(SomeIpXf_CS_SerializeRequest(&CsCfg, &handle, buffer, &length, reqArgs), E_OK);
    UT_REQUIRE_EQ(length, sizeof(expectedRequest));
    UT_CHECK_MEM(buffer, expectedRequest, sizeof(expectedRequest));
    UT_CHECK_EQ(SomeIpXf_ExtractProtocolHeaderFields(buffer, length, &mt, &mr), E_OK);
    UT_CHECK_EQ(mt, STD_MESSAGETYPE_REQUEST);
    UT_CHECK_EQ(mr, STD_MESSAGERESULT_OK);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeRequest(&CsCfg, &rxHandle, buffer, length, reqOut), E_OK);
    UT_CHECK_EQ(rxHandle.clientId, 0x1234);
    UT_CHECK_EQ(rxHandle.sequenceCounter, 7);
    UT_CHECK_EQ(ra, 5);
    UT_CHECK_EQ(rb, 6);

    /* server -> client, success */
    UT_CHECK_EQ(SomeIpXf_CS_SerializeResponse(&CsCfg, &rxHandle, buffer, &length, E_OK, rspArgs), E_OK);
    UT_REQUIRE_EQ(length, sizeof(expectedResponse));
    UT_CHECK_MEM(buffer, expectedResponse, sizeof(expectedResponse));
    rxHandle.clientId = 0u;
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeResponse(&CsCfg, &rxHandle, buffer, length, &rv, rspOut), E_OK);
    UT_CHECK_EQ(rv, E_OK);
    UT_CHECK_EQ(rsum, 11);
    UT_CHECK_EQ(rxHandle.clientId, 0x1234);

    /* application error 2 travels as 0x21 */
    UT_CHECK_EQ(SomeIpXf_CS_SerializeResponse(&CsCfg, &handle, buffer, &length, 2u, rspArgs), E_OK);
    UT_CHECK_EQ(buffer[7], 0x21);
    UT_CHECK_EQ(SomeIpXf_ExtractProtocolHeaderFields(buffer, length, &mt, &mr), E_OK);
    UT_CHECK_EQ(mt, STD_MESSAGETYPE_RESPONSE);
    UT_CHECK_EQ(mr, STD_MESSAGERESULT_ERROR);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeResponse(&CsCfg, &rxHandle, buffer, length, &rv, rspOut), E_OK);
    UT_CHECK_EQ(rv, 2);

    /* autonomous error response: header only, error code - 0x80 */
    UT_CHECK_EQ(SomeIpXf_CS_SerializeResponse(&CsCfg, &handle, buffer, &length, E_SER_MALFORMED_MESSAGE, rspArgs), E_OK);
    UT_CHECK_EQ(length, 8);
    UT_CHECK_EQ(buffer[7], SOMEIPXF_E_MALFORMED_MESSAGE);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeResponse(&CsCfg, &rxHandle, buffer, length, &rv, rspOut),
                E_SER_MALFORMED_MESSAGE);
    UT_CHECK_EQ(rv, E_SER_MALFORMED_MESSAGE);

    /* error paths */
    UT_CHECK_EQ(SomeIpXf_CS_SerializeResponse(&CsCfg, &handle, buffer, &length, 0x45u, rspArgs), E_SER_GENERIC_ERROR);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeRequest(&CsCfg, &rxHandle, buffer, 8u, reqOut), E_SER_WRONG_MESSAGE_TYPE);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeRequest(&CsCfg, &rxHandle, expectedRequest, 10u, reqOut), E_SER_MALFORMED_MESSAGE);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeResponse(&CsCfg, &rxHandle, expectedRequest, 12u, &rv, rspOut),
                E_SER_WRONG_MESSAGE_TYPE);
    UT_CHECK_EQ(SomeIpXf_CS_DeserializeResponse(&CsCfg, &rxHandle, NULL_PTR, 0u, &rv, rspOut), E_NO_DATA);
    UT_CHECK_EQ(SomeIpXf_ExtractProtocolHeaderFields(buffer, 7u, &mt, &mr), E_NOT_OK);
}

int main(void)
{
    UT_RUN(test_sender_receiver_big_endian);
    UT_RUN(test_sender_receiver_little_endian);
    UT_RUN(test_length_fields_and_alignment);
    UT_RUN(test_sender_receiver_errors);
    UT_RUN(test_nesting_limit);
    UT_RUN(test_external_trigger);
    UT_RUN(test_client_server);
    return UT_RESULT();
}
