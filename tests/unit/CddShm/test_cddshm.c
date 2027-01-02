/* Unit test of the shared-memory CDD with a mocked PduR; the test plays the peer core. */
#include "CddShm.h"
#include "PduR_CddShm.h"
#include "Det.h"
#include "utest.h"

static uint64 RegionStorage[64];
static uint8  RxScratch[32];
static int    notified;
static void notify(void) { notified++; }

static const CddShm_TxPduType TxPdus[] = { { 0x0100u, 7u, TRUE }, { 0x0101u, 8u, FALSE } };
static const CddShm_RxPduType RxPdus[] = { { 0x0200u, 3u }, { 0x0201u, 4u } };
static const CddShm_ConfigType Config = {
    RegionStorage, sizeof(RegionStorage), 0u, TRUE, TxPdus, 2u, RxPdus, 2u, RxScratch, sizeof(RxScratch), 2u, notify
};

static ShmChannel_Type Peer;

static PduIdType rx_id[8];
static uint8     rx_first[8];
static uint16    rx_len[8];
static int       n_rx;
static PduIdType conf_id[8];
static int       n_conf;

void PduR_CddShmRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    rx_id[n_rx] = RxPduId;
    rx_len[n_rx] = PduInfoPtr->SduLength;
    rx_first[n_rx] = (PduInfoPtr->SduLength > 0u) ? PduInfoPtr->SduDataPtr[0] : 0u;
    n_rx++;
}
void PduR_CddShmTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{ (void)result; conf_id[n_conf++] = TxPduId; }
Std_ReturnType PduR_CddShmTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{ (void)TxPduId; (void)PduInfoPtr; return E_NOT_OK; }

static void setup(void)
{
    Det_Init(NULL_PTR);
    n_rx = 0;
    n_conf = 0;
    notified = 0;
    CddShm_Init(&Config);
    UT_REQUIRE_EQ(ShmChannel_Attach(&Peer, RegionStorage, sizeof(RegionStorage), 1u), SHMCHANNEL_OK);
}

static void test_transmit_and_confirmation(void)
{
    uint8 data[6] = { 0xA1u, 0xA2u, 0xA3u, 0xA4u, 0xA5u, 0xA6u };
    PduInfoType info = { data, NULL_PTR, 6u };
    uint8  buf[32];
    uint16 id = 0u, len = 0u;

    setup();
    UT_CHECK_EQ(CddShm_Transmit(0u, &info), E_OK);
    UT_CHECK_EQ(CddShm_Transmit(1u, &info), E_OK);
    UT_CHECK_EQ(notified, 2);
    UT_CHECK_EQ(n_conf, 0);
    CddShm_MainFunction();
    UT_REQUIRE_EQ(n_conf, 1);                       /* only the first PDU wants a confirmation */
    UT_CHECK_EQ(conf_id[0], 7);
    CddShm_MainFunction();
    UT_CHECK_EQ(n_conf, 1);

    UT_CHECK_EQ(ShmChannel_Receive(&Peer, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 0x0100);
    UT_CHECK_EQ(len, 6);
    UT_CHECK_MEM(buf, data, 6);
    UT_CHECK_EQ(ShmChannel_Receive(&Peer, &id, buf, 32u, &len), SHMCHANNEL_OK);
    UT_CHECK_EQ(id, 0x0101);

    UT_CHECK_EQ(CddShm_Transmit(5u, &info), E_NOT_OK);
    UT_CHECK_EQ(CddShm_Transmit(0u, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_reception(void)
{
    const uint8 m[3] = { 0x42u, 0x43u, 0x44u };
    uint8 big[40];

    setup();
    memset(big, 0x11, sizeof(big));
    UT_CHECK_EQ(ShmChannel_Send(&Peer, 0x0201u, m, 3u), SHMCHANNEL_OK);
    UT_CHECK_EQ(ShmChannel_Send(&Peer, 0x0999u, m, 3u), SHMCHANNEL_OK);        /* unknown wire id */
    UT_CHECK_EQ(ShmChannel_Send(&Peer, 0x0200u, big, 40u), SHMCHANNEL_OK);     /* longer than the scratch buffer */
    UT_CHECK_EQ(ShmChannel_Send(&Peer, 0x0200u, m, 2u), SHMCHANNEL_OK);

    CddShm_MainFunction();                          /* budget: two frames per call */
    UT_REQUIRE_EQ(n_rx, 1);
    UT_CHECK_EQ(rx_id[0], 4);
    UT_CHECK_EQ(rx_len[0], 3);
    UT_CHECK_EQ(rx_first[0], 0x42);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    CddShm_RxNotification();                        /* interrupt entry handles the rest */
    UT_REQUIRE_EQ(n_rx, 2);
    UT_CHECK_EQ(rx_id[1], 3);
    UT_CHECK_EQ(rx_len[1], 2);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 2);
}

static void test_channel_full_and_uninit(void)
{
    uint8 data[32];
    PduInfoType info = { data, NULL_PTR, 32u };
    int accepted = 0;

    setup();
    memset(data, 0, sizeof(data));
    while ((accepted < 20) && (CddShm_Transmit(1u, &info) == E_OK)) { accepted++; }
    UT_CHECK_EQ(accepted, 6);                       /* 224 byte ring, 36 byte frames */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);

    CddShm_DeInit();
    UT_CHECK_EQ(CddShm_Transmit(0u, &info), E_NOT_OK);
    CddShm_MainFunction();
    CddShm_Init(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

int main(void)
{
    UT_RUN(test_transmit_and_confirmation);
    UT_RUN(test_reception);
    UT_RUN(test_channel_full_and_uninit);
    return UT_RESULT();
}
