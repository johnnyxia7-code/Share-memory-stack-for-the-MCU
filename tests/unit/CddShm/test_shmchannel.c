/* Unit test of the shared memory channel (single threaded). */
#include "ShmChannel.h"
#include "PduR_CddShm.h"
#include "utest.h"

/* CddShm.c is part of the module directory and needs its upper layer at link time. */
void PduR_CddShmRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr) { (void)RxPduId; (void)PduInfoPtr; }
void PduR_CddShmTxConfirmation(PduIdType TxPduId, Std_ReturnType result) { (void)TxPduId; (void)result; }
Std_ReturnType PduR_CddShmTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{ (void)TxPduId; (void)PduInfoPtr; return E_NOT_OK; }

static uint64 RegionStorage[64];        /* 512 bytes, 8-byte aligned */
#define REGION      ((void*)RegionStorage)
#define REGION_SIZE ((uint32)sizeof(RegionStorage))

static ShmChannel_Type A, B;

static void setup(void)
{
    memset(RegionStorage, 0xA5, sizeof(RegionStorage));
    UT_REQUIRE_EQ(ShmChannel_Format(REGION, REGION_SIZE), SHMCHANNEL_OK);
    UT_REQUIRE_EQ(ShmChannel_Attach(&A, REGION, REGION_SIZE, 0u), SHMCHANNEL_OK);
    UT_REQUIRE_EQ(ShmChannel_Attach(&B, REGION, REGION_SIZE, 1u), SHMCHANNEL_OK);
}

static void test_format_and_attach(void)
{
    ShmChannel_Type c;

    memset(RegionStorage, 0, sizeof(RegionStorage));
    UT_CHECK_EQ(ShmChannel_Attach(&c, REGION, REGION_SIZE, 0u), SHMCHANNEL_E_LAYOUT);   /* not formatted */
    UT_CHECK_EQ(ShmChannel_Format(NULL_PTR, REGION_SIZE), SHMCHANNEL_E_PARAM);
    UT_CHECK_EQ(ShmChannel_Format(REGION, 64u), SHMCHANNEL_E_PARAM);
    UT_CHECK_EQ(ShmChannel_Format(REGION, REGION_SIZE), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_Attach(&c, REGION, REGION_SIZE, 2u), SHMCHANNEL_E_PARAM);
    UT_CHECK_EQ(ShmChannel_Attach(&c, REGION, REGION_SIZE - 64u, 0u), SHMCHANNEL_E_LAYOUT); /* other geometry */
    UT_CHECK_EQ(ShmChannel_Attach(&c, REGION, REGION_SIZE, 0u), SHMCHANNEL_OK);
    UT_CHECK_EQ(c.tx->capacity, 256u - 32u);
    UT_CHECK_EQ(ShmChannel_RxAvailable(&c), FALSE);
}

static void test_both_directions(void)
{
    const uint8 m1[5] = { 1u, 2u, 3u, 4u, 5u };
    const uint8 m2[3] = { 9u, 8u, 7u };
    uint8  buf[32];
    uint16 id = 0u, len = 0u;

    setup();
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_EMPTY);
    UT_CHECK_EQ(ShmChannel_Send(&A, 0x0101u, m1, 5u), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_Send(&A, 0x0102u, NULL_PTR, 0u), SHMCHANNEL_OK);    /* empty frame */
    UT_CHECK_EQ(ShmChannel_Send(&B, 0x0201u, m2, 3u), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_RxAvailable(&B), TRUE);

    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 0x0101);
    UT_CHECK_EQ(len, 5);
    UT_CHECK_MEM(buf, m1, 5);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 0x0102);
    UT_CHECK_EQ(len, 0);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_EMPTY);

    UT_CHECK_EQ(ShmChannel_Receive(&A, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 0x0201);
    UT_CHECK_MEM(buf, m2, 3);
}

static void test_full_too_long_and_small_buffer(void)
{
    uint8  big[240];
    uint8  buf[64];
    uint16 id = 0u, len = 0u;
    int    sent = 0;

    setup();
    memset(big, 0x5A, sizeof(big));
    UT_CHECK_EQ(ShmChannel_Send(&A, 1u, big, 240u), SHMCHANNEL_E_TOO_LONG);    /* larger than the ring */
    UT_CHECK_EQ(ShmChannel_TxFree(&A), 224u - 4u - 4u);
    while (ShmChannel_Send(&A, (uint16)sent, big, 28u) == SHMCHANNEL_OK) { sent++; }
    UT_CHECK_EQ(sent, 6);                                                       /* 6 * 32 = 192 of 220 usable */
    UT_CHECK_EQ(ShmChannel_Send(&A, 99u, big, 28u), SHMCHANNEL_E_FULL);
    UT_CHECK_EQ(ShmChannel_Send(&A, 99u, big, 20u), SHMCHANNEL_OK);             /* a smaller one still fits */

    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 16u, &len), SHMCHANNEL_E_TOO_LONG);   /* dropped */
    UT_CHECK_EQ(len, 28);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 64u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 1);
    UT_CHECK_EQ(ShmChannel_Send(&A, 100u, big, 28u), SHMCHANNEL_OK);            /* space was released */
}

static void test_wrap_around(void)
{
    boolean retDone = FALSE;
    uint8  out[64], in[64];
    uint16 id = 0u, len = 0u;
    uint32 seed = 12345u;
    int    i, j;

    setup();
    for (i = 0; (retDone == FALSE) && (i < 2000); i++) {
        uint16 length;
        seed = (seed * 1103515245u) + 12345u;
        length = (uint16)((seed >> 16) % 61u);
        for (j = 0; j < (int)length; j++) { out[j] = (uint8)(i + j); }
        UT_REQUIRE_EQ(ShmChannel_Send(&A, (uint16)i, out, length), SHMCHANNEL_OK);
        if ((i % 3) == 2) {
            /* let the ring fill a little before draining */
            int k;
            for (k = 0; (retDone == FALSE) && (k < 3); k++) {
                int n = i - 2 + k;
                UT_REQUIRE_EQ(ShmChannel_Receive(&B, &id, in, 64u, &len), SHMCHANNEL_OK);
                UT_REQUIRE_EQ(id, (uint16)n);
                for (j = 0; (retDone == FALSE) && (j < (int)len); j++) {
                    if (in[j] != (uint8)(n + j)) {
                        UT_CHECK(0);
                        retDone = TRUE;
                    }
                }
            }
        }
    }
    if (retDone == FALSE) {
        UT_CHECK_EQ(ShmChannel_RxAvailable(&B), TRUE);
    }
}

static void test_corrupted_indices_are_contained(void)
{
    const uint8 m[4] = { 1u, 2u, 3u, 4u };
    uint8  buf[32];
    uint16 id = 0u, len = 0u;

    setup();
    /* the peer (side A) writes a head beyond the ring */
    UT_CHECK_EQ(ShmChannel_Send(&A, 1u, m, 4u), SHMCHANNEL_OK);
    A.tx->head = 0x7FFFFFF0u;
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_CORRUPT);
    A.tx->head = 0u;
    B.rx->tail = 0u;

    /* a frame header that claims more data than the ring holds */
    setup();
    UT_CHECK_EQ(ShmChannel_Send(&A, 1u, m, 4u), SHMCHANNEL_OK);
    A.txData[2] = 0xFFu;
    A.txData[3] = 0x7Fu;
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_CORRUPT);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_EMPTY);     /* resynchronised */
    UT_CHECK_EQ(ShmChannel_Send(&A, 2u, m, 4u), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 2);

    /* the peer corrupts the tail of our transmit ring: sending is refused, nothing is overwritten */
    setup();
    A.tx->tail = 0x00000401u;
    UT_CHECK_EQ(ShmChannel_Send(&A, 3u, m, 4u), SHMCHANNEL_E_CORRUPT);
    UT_CHECK_EQ(ShmChannel_TxFree(&A), 0);
}

/* The ring size written in the shared region is not trusted after the attach. */
static void test_forged_capacity_is_ignored(void)
{
    const uint8 m[4] = { 1u, 2u, 3u, 4u };
    uint8  buf[32];
    uint16 id = 0u, len = 0u;
    uint32 capacity;

    setup();
    capacity = A.tx->capacity;
    UT_CHECK_EQ(A.capacity, capacity);
    UT_CHECK_EQ(B.capacity, capacity);

    /* receive side: a head that is only valid for the forged size */
    A.tx->capacity = 0x00100000u;
    A.tx->head     = 0x00080000u;
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_CORRUPT);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_E_CORRUPT);    /* as long as the head is invalid */
    A.tx->head = 0u;                                /* the peer is sane again: the channel works */
    UT_CHECK_EQ(ShmChannel_Send(&A, 7u, m, 4u), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 7);

    /* transmit side: the forged size must not enlarge the ring */
    setup();
    B.rx->capacity = 0x00100000u;
    B.rx->tail     = 0x00080000u;
    UT_CHECK_EQ(ShmChannel_Send(&A, 1u, m, 4u), SHMCHANNEL_E_CORRUPT);
    UT_CHECK_EQ(ShmChannel_TxFree(&A), 0);
    B.rx->tail     = 0u;
    B.rx->capacity = 0u;                            /* a size of zero does not stop the channel either */
    UT_CHECK_EQ(ShmChannel_TxFree(&A), capacity - 8u);
    UT_CHECK_EQ(ShmChannel_Send(&A, 2u, m, 4u), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_Receive(&B, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 2);
    UT_CHECK_MEM(buf, m, 4u);
}

int main(void)
{
    UT_RUN(test_format_and_attach);
    UT_RUN(test_both_directions);
    UT_RUN(test_full_too_long_and_small_buffer);
    UT_RUN(test_wrap_around);
    UT_RUN(test_corrupted_indices_are_contained);
    UT_RUN(test_forged_capacity_is_ignored);
    return UT_RESULT();
}
