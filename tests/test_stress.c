/**
 * @file    test_stress.c
 * @brief   Concurrency stress test: real threads act as cores / partitions.
 *
 * Verified property (SSR-006, SSR-008, FR-001, FR-002): under arbitrary
 * interleavings a reader never obtains a torn, corrupted, repeated or
 * out-of-order message, a queue loses nothing, and nobody blocks.
 *
 * Seven endpoints run in parallel:
 *   state  VEHICLE_STATE  : 1 writer (SAFETY), 2 readers (CTRL, COM)
 *   queue  DIAG_EVENT     : SAFETY -> COM
 *   queue  COM_COMMAND    : COM -> SAFETY, authenticated
 */
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include "ShM.h"
#include "ShM_Lcfg.h"
#include "ShM_Port_Posix.h"
#include "test_util.h"

#define STATE_WRITES    (400000U)
#define QUEUE_MESSAGES  (200000U)
#define MACQ_MESSAGES   (20000U)

static volatile uint32_t g_stateDone;
static volatile uint32_t g_errors;

typedef struct
{
    ShM_PartitionIdType partition;
    uint32_t            ok;
    uint32_t            noNew;
    uint32_t            busy;
} ReaderStatsType;

static void fail(const char *what, ShM_ReturnType ret)
{
    (void)__atomic_add_fetch(&g_errors, 1U, __ATOMIC_SEQ_CST);
    printf("  FAIL %s (0x%08lX)\n", what, (unsigned long)ret);
}

/* Self-checking payload: 4 bytes sequence number, rest derived from it. */
static void make_payload(uint8_t *data, uint32_t length, uint32_t number)
{
    uint32_t i;

    (void)memcpy(data, &number, 4U);

    for (i = 4U; i < length; i++)
    {
        data[i] = (uint8_t)(number + (i * 13U));
    }
}

static bool check_payload(const uint8_t *data, uint32_t length, uint32_t *number)
{
    bool ok = true;
    uint32_t i;

    (void)memcpy(number, data, 4U);

    for (i = 4U; i < length; i++)
    {
        ok = ok && (data[i] == (uint8_t)(*number + (i * 13U)));
    }

    return ok;
}

static void *state_writer(void *arg)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint32_t n;

    (void)arg;
    ShM_PortPosix_SetCaller(SHM_PARTITION_SAFETY);

    for (n = 1U; n <= STATE_WRITES; n++)
    {
        ShM_ReturnType ret;

        make_payload(data, sizeof(data), n);
        ret = ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data));

        if (ret != SHM_E_OK)
        {
            fail("state write", ret);
        }
    }

    __atomic_store_n(&g_stateDone, 1U, __ATOMIC_SEQ_CST);

    return NULL;
}

static void *state_reader(void *arg)
{
    ReaderStatsType *stats = (ReaderStatsType *)arg;
    uint8_t buffer[SHM_LEN_VEHICLE_STATE];
    uint32_t length;
    uint32_t last = 0U;
    bool finished = false;

    ShM_PortPosix_SetCaller(stats->partition);

    while (!finished)
    {
        const bool writerDone = (__atomic_load_n(&g_stateDone, __ATOMIC_SEQ_CST) != 0U);
        const ShM_ReturnType ret = ShM_Read(SHM_CH_VEHICLE_STATE, buffer, sizeof(buffer), &length);

        if (ret == SHM_E_OK)
        {
            uint32_t number = 0U;

            stats->ok++;

            if ((length != sizeof(buffer)) || (!check_payload(buffer, length, &number)) ||
                (number <= last))
            {
                fail("state read: torn or out-of-order value", ret);
            }

            last = number;
        }
        else if (ret == SHM_E_NO_NEW_DATA)
        {
            stats->noNew++;
            finished = writerDone;
        }
        else if (ret == SHM_E_BUSY)
        {
            stats->busy++;
        }
        else
        {
            fail("state read", ret);
            finished = true;
        }
    }

    if (last != STATE_WRITES)
    {
        fail("state read: final value not seen", SHM_E_OK);
    }

    return NULL;
}

typedef struct
{
    ShM_PartitionIdType writer;
    ShM_PartitionIdType reader;
    ShM_ChannelIdType   channel;
    uint32_t            length;
    uint32_t            messages;
    uint32_t            full;
    uint32_t            empty;
} QueueJobType;

static void *queue_writer(void *arg)
{
    QueueJobType *job = (QueueJobType *)arg;
    uint8_t data[SHM_LEN_COM_COMMAND];
    uint32_t n = 1U;

    ShM_PortPosix_SetCaller(job->writer);

    while (n <= job->messages)
    {
        ShM_ReturnType ret;

        make_payload(data, job->length, n);
        ret = ShM_Write(job->channel, data, job->length);

        if (ret == SHM_E_OK)
        {
            n++;
        }
        else if (ret == SHM_E_FULL)
        {
            job->full++;
            (void)sched_yield();
        }
        else
        {
            fail("queue write", ret);
            n = job->messages + 1U;
        }
    }

    return NULL;
}

static void *queue_reader(void *arg)
{
    QueueJobType *job = (QueueJobType *)arg;
    uint8_t buffer[SHM_LEN_COM_COMMAND];
    uint32_t length;
    uint32_t expected = 1U;

    ShM_PortPosix_SetCaller(job->reader);

    while (expected <= job->messages)
    {
        const ShM_ReturnType ret = ShM_Read(job->channel, buffer, sizeof(buffer), &length);

        if (ret == SHM_E_OK)
        {
            uint32_t number = 0U;

            if ((length != job->length) || (!check_payload(buffer, length, &number)) ||
                (number != expected))
            {
                fail("queue read: wrong, lost or reordered message", ret);
                expected = job->messages;
            }

            expected++;
        }
        else if (ret == SHM_E_NO_NEW_DATA)
        {
            job->empty++;
            (void)sched_yield();
        }
        else
        {
            fail("queue read", ret);
            expected = job->messages + 1U;
        }
    }

    return NULL;
}

static void test_concurrency(void)
{
    static const uint8_t key[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    ReaderStatsType readerCtrl = { SHM_PARTITION_CTRL, 0U, 0U, 0U };
    ReaderStatsType readerCom = { SHM_PARTITION_COM, 0U, 0U, 0U };
    QueueJobType diag = { SHM_PARTITION_SAFETY, SHM_PARTITION_COM, SHM_CH_DIAG_EVENT,
                          SHM_LEN_DIAG_EVENT, QUEUE_MESSAGES, 0U, 0U };
    QueueJobType command = { SHM_PARTITION_COM, SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND,
                             SHM_LEN_COM_COMMAND, MACQ_MESSAGES, 0U, 0U };
    pthread_t threads[7];
    uint32_t i;

    ShM_PortPosix_Reset();
    ShM_PortPosix_SetKey(SHM_KEY_COM_COMMAND, key, SHM_PARTITION_COM);
    ShM_PortPosix_SetTrusted(true);
    CHECK_EQ(ShM_Init(), SHM_E_OK);
    ShM_PortPosix_SetTrusted(false);

    CHECK_EQ(pthread_create(&threads[0], NULL, state_reader, &readerCtrl), 0);
    CHECK_EQ(pthread_create(&threads[1], NULL, state_reader, &readerCom), 0);
    CHECK_EQ(pthread_create(&threads[2], NULL, queue_reader, &diag), 0);
    CHECK_EQ(pthread_create(&threads[3], NULL, queue_reader, &command), 0);
    CHECK_EQ(pthread_create(&threads[4], NULL, state_writer, NULL), 0);
    CHECK_EQ(pthread_create(&threads[5], NULL, queue_writer, &diag), 0);
    CHECK_EQ(pthread_create(&threads[6], NULL, queue_writer, &command), 0);

    for (i = 0U; i < 7U; i++)
    {
        CHECK_EQ(pthread_join(threads[i], NULL), 0);
    }

    printf("state  : %u writes | CTRL ok %u, no-new %u, busy %u | COM ok %u, no-new %u, busy %u\n",
           STATE_WRITES, readerCtrl.ok, readerCtrl.noNew, readerCtrl.busy,
           readerCom.ok, readerCom.noNew, readerCom.busy);
    printf("queue  : %u messages, writer saw full %u times, reader saw empty %u times\n",
           diag.messages, diag.full, diag.empty);
    printf("macq   : %u messages, writer saw full %u times, reader saw empty %u times\n",
           command.messages, command.full, command.empty);

    CHECK_EQ(__atomic_load_n(&g_errors, __ATOMIC_SEQ_CST), 0U);
    CHECK(readerCtrl.ok > 0U);
    CHECK(readerCom.ok > 0U);
    /* no safety or security event may be raised by plain concurrency */
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

int main(void)
{
    RUN("TC-23", "FR-001 FR-002 FR-004 SSR-006 SSR-008", test_concurrency);
    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
