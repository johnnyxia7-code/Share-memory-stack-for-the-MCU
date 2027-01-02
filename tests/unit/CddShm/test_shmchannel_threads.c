/* Concurrency test of the shared memory channel: one producer thread and one
 * consumer thread per direction exchange numbered frames and verify them.    */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <sched.h>

#include "ShmChannel.h"
#include "PduR_CddShm.h"
#include "utest.h"

void PduR_CddShmRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr) { (void)RxPduId; (void)PduInfoPtr; }
void PduR_CddShmTxConfirmation(PduIdType TxPduId, Std_ReturnType result) { (void)TxPduId; (void)result; }
Std_ReturnType PduR_CddShmTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{ (void)TxPduId; (void)PduInfoPtr; return E_NOT_OK; }

#define MESSAGES 200000u

static uint64 RegionStorage[128];       /* 1 KiB */
static ShmChannel_Type Side[2];
static uint32 Errors[2];
static uint32 Received[2];

/* Each side sends MESSAGES frames and receives MESSAGES frames from the peer. */
static void* worker(void* arg)
{
    uint8  side = (uint8)(*(const int*)arg);
    uint32 sent = 0u;
    uint32 received = 0u;
    uint8  out[48];
    uint8  in[48];

    while ((sent < MESSAGES) || (received < MESSAGES)) {
        boolean progress = FALSE;

        if (sent < MESSAGES) {
            uint16 length = (uint16)(4u + (sent % 41u));
            uint16 i;

            out[0] = (uint8)sent; out[1] = (uint8)(sent >> 8); out[2] = (uint8)(sent >> 16); out[3] = side;
            for (i = 4u; i < length; i++) { out[i] = (uint8)(sent + i); }
            if (ShmChannel_Send(&Side[side], (uint16)(sent & 0xFFFFu), out, length) == SHMCHANNEL_OK) {
                sent++;
                progress = TRUE;
            }
        }
        if (received < MESSAGES) {
            uint16 id = 0u, length = 0u;
            ShmChannel_ResultType result = ShmChannel_Receive(&Side[side], &id, in, sizeof(in), &length);

            if (result == SHMCHANNEL_OK) {
                uint32 number = (uint32)in[0] | ((uint32)in[1] << 8) | ((uint32)in[2] << 16);
                uint16 i;

                if ((number != received) || (id != (uint16)(received & 0xFFFFu)) ||
                    (length != (uint16)(4u + (received % 41u))) || (in[3] != (uint8)(1u - side))) {
                    Errors[side]++;
                }
                for (i = 4u; i < length; i++) {
                    if (in[i] != (uint8)(received + i)) { Errors[side]++; break; }
                }
                received++;
                progress = TRUE;
            } else if (result != SHMCHANNEL_E_EMPTY) {
                Errors[side]++;
                break;
            } else {
                /* nothing yet */
            }
        }
        if (progress == FALSE) {
            (void)sched_yield();
        }
    }
    Received[side] = received;
    return NULL;
}

static void test_two_threads_full_duplex(void)
{
    pthread_t threads[2];
    int       ids[2] = { 0, 1 };

    UT_REQUIRE_EQ(ShmChannel_Format(RegionStorage, sizeof(RegionStorage)), SHMCHANNEL_OK);
    UT_REQUIRE_EQ(ShmChannel_Attach(&Side[0], RegionStorage, sizeof(RegionStorage), 0u), SHMCHANNEL_OK);
    UT_REQUIRE_EQ(ShmChannel_Attach(&Side[1], RegionStorage, sizeof(RegionStorage), 1u), SHMCHANNEL_OK);
    UT_REQUIRE_EQ(pthread_create(&threads[0], NULL, worker, &ids[0]), 0);
    UT_REQUIRE_EQ(pthread_create(&threads[1], NULL, worker, &ids[1]), 0);
    (void)pthread_join(threads[0], NULL);
    (void)pthread_join(threads[1], NULL);
    UT_CHECK_EQ(Errors[0], 0);
    UT_CHECK_EQ(Errors[1], 0);
    UT_CHECK_EQ(Received[0], MESSAGES);
    UT_CHECK_EQ(Received[1], MESSAGES);
}

int main(void)
{
    UT_RUN(test_two_threads_full_duplex);
    return UT_RESULT();
}
