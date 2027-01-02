/*
 * Unit test of the CAN driver against the simulated controller port.
 * The CAN Interface callbacks are replaced by recording stubs.
 */
#include "Can.h"
#include "Can_Hw_Sim.h"
#include "CanIf_Cbk.h"
#include "Det.h"
#include "utest.h"

/* ------------------------------------------------------------------------- */
/* Configuration: controller 0 is polled, controller 1 is interrupt driven    */
/* ------------------------------------------------------------------------- */

#define CH_POLLED       0u
#define CH_IRQ          2u

#define HRH_STD         0u
#define HRH_EXT         1u
#define HTH_A           2u
#define HTH_B           3u
#define HRH_IRQ         4u
#define HTH_IRQ         5u

static const Can_BaudrateConfigType baudrates[] = {
    { 0u, 500u, 0u,    6u, 7u, 2u, 1u },
    { 1u, 250u, 0u,    6u, 7u, 2u, 1u },
    { 2u, 500u, 2000u, 6u, 7u, 2u, 1u }
};

static const Can_ControllerConfigType controllers[] = {
    { CH_POLLED, baudrates, 3u, 0u, CAN_PROCESSING_POLLING,   CAN_PROCESSING_POLLING,   CAN_PROCESSING_POLLING },
    { CH_IRQ,    baudrates, 3u, 2u, CAN_PROCESSING_INTERRUPT, CAN_PROCESSING_INTERRUPT, CAN_PROCESSING_INTERRUPT }
};

static const Can_HardwareObjectConfigType objects[] = {
    /* standard ids 0x100..0x10F */
    { CAN_OBJECT_TYPE_RECEIVE,  0u, 0u, 0x100u, CAN_ID_EXTENDED_FLAG | 0x7F0u, 0u, FALSE },
    /* every extended id */
    { CAN_OBJECT_TYPE_RECEIVE,  0u, 1u, CAN_ID_EXTENDED_FLAG, CAN_ID_EXTENDED_FLAG, 0u, FALSE },
    { CAN_OBJECT_TYPE_TRANSMIT, 0u, 0u, 0u, 0u, 0x00u, FALSE },
    { CAN_OBJECT_TYPE_TRANSMIT, 0u, 1u, 0u, 0u, 0xAAu, TRUE },
    /* everything */
    { CAN_OBJECT_TYPE_RECEIVE,  1u, 0u, 0u, 0u, 0u, FALSE },
    { CAN_OBJECT_TYPE_TRANSMIT, 1u, 0u, 0u, 0u, 0x55u, FALSE }
};

static const Can_ConfigType config = { controllers, 2u, objects, 6u };

/* ------------------------------------------------------------------------- */
/* CAN Interface stubs                                                        */
/* ------------------------------------------------------------------------- */

static int       txconf_count;
static PduIdType txconf_last;
static int       rx_count;
static Can_HwType rx_mailbox;
static uint8     rx_data[64];
static uint16    rx_length;
static int       busoff_count;
static uint8     busoff_controller;
static int       mode_count;
static uint8     mode_controller;
static Can_ControllerStateType mode_last;
static int       trigger_count;
static Std_ReturnType trigger_result;
static int       write_in_txconf;       /* re-enter Can_Write from the confirmation */
static Std_ReturnType write_in_txconf_result;

void CanIf_TxConfirmation(PduIdType CanTxPduId)
{
    txconf_count++;
    txconf_last = CanTxPduId;
    if (write_in_txconf != 0) {
        static const uint8 payload[2] = { 0xDEu, 0xADu };
        Can_PduType pdu;

        write_in_txconf = 0;
        pdu.swPduHandle = 77u;
        pdu.length      = 2u;
        pdu.id          = 0x321u;
        pdu.sdu         = payload;
        write_in_txconf_result = Can_Write(HTH_IRQ, &pdu);
    }
}

void CanIf_RxIndication(const Can_HwType* Mailbox, const PduInfoType* PduInfoPtr)
{
    rx_count++;
    rx_mailbox = *Mailbox;
    rx_length  = PduInfoPtr->SduLength;
    memcpy(rx_data, PduInfoPtr->SduDataPtr, PduInfoPtr->SduLength);
}

void CanIf_ControllerBusOff(uint8 ControllerId)
{
    busoff_count++;
    busoff_controller = ControllerId;
}

void CanIf_ControllerModeIndication(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    mode_count++;
    mode_controller = ControllerId;
    mode_last       = ControllerMode;
}

Std_ReturnType CanIf_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    (void)TxPduId;
    trigger_count++;
    if (trigger_result == E_OK) {
        PduInfoPtr->SduDataPtr[0] = 0x11u;
        PduInfoPtr->SduDataPtr[1] = 0x22u;
        PduInfoPtr->SduDataPtr[2] = 0x33u;
        PduInfoPtr->SduLength     = 3u;
    }
    return trigger_result;
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static int       tester_frames;
static uint8     tester_channel;
static Can_HwFrameType tester_last;

static void tester_callback(uint8 HwChannel, const Can_HwFrameType* Frame)
{
    tester_frames++;
    tester_channel = HwChannel;
    tester_last    = *Frame;
}

static void reset_stubs(void)
{
    txconf_count = 0; txconf_last = 0xFFFFu; rx_count = 0; rx_length = 0u;
    busoff_count = 0; busoff_controller = 0xFFu; mode_count = 0; mode_controller = 0xFFu;
    mode_last = CAN_CS_UNINIT; trigger_count = 0; trigger_result = E_OK;
    write_in_txconf = 0; write_in_txconf_result = E_NOT_OK;
    tester_frames = 0;
    memset(rx_data, 0, sizeof(rx_data));
    memset(&tester_last, 0, sizeof(tester_last));
}

/* Fresh simulation, fresh driver, both controllers started. */
static void setup(boolean start)
{
    Can_ControllerStateType mode;

    Det_SetCallout(DET_KIND_DEVELOPMENT, NULL_PTR);
    if (Can_GetControllerMode(0u, &mode) == E_OK) {     /* still initialised from the previous test */
        CanSim_SetModeTransitionDelay(CH_POLLED, 0u);
        CanSim_SetModeTransitionDelay(CH_IRQ, 0u);
        (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
        (void)Can_SetControllerMode(1u, CAN_CS_STOPPED);
        Can_DeInit();
    }
    CanSim_Reset();
    Det_Init(NULL_PTR);
    reset_stubs();
    CanSim_SetTxCallback(tester_callback);
    Can_Init(&config);
    if (start != FALSE) {
        (void)Can_SetControllerMode(0u, CAN_CS_STARTED);
        (void)Can_SetControllerMode(1u, CAN_CS_STARTED);
        reset_stubs();
    }
}

static Std_ReturnType write_frame(Can_HwHandleType hth, PduIdType handle, Can_IdType id, const uint8* data, uint8 length)
{
    Can_PduType pdu;

    pdu.swPduHandle = handle;
    pdu.length      = length;
    pdu.id          = id;
    pdu.sdu         = data;
    return Can_Write(hth, &pdu);
}

static uint8 last_det_error(void)
{
    Det_LogEntryType entry;

    return (Det_GetLastEntry(&entry) == E_OK) ? entry.ErrorId : 0u;
}

static uint8 last_det_api(void)
{
    Det_LogEntryType entry;

    return (Det_GetLastEntry(&entry) == E_OK) ? entry.ApiId : 0xFFu;
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void test_uninitialised_services_report_det(void)
{
    static const uint8 data[1] = { 0u };
    Can_ControllerStateType mode;
    Can_ErrorStateType      error;

    setup(FALSE);
    (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
    Can_DeInit();
    Det_Init(NULL_PTR);

    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 1u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_UNINIT);
    UT_CHECK_EQ(last_det_api(), CAN_SID_WRITE);
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STARTED), E_NOT_OK);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_NOT_OK);
    UT_CHECK_EQ(Can_GetControllerErrorState(0u, &error), E_NOT_OK);
    UT_CHECK_EQ(Can_SetBaudrate(0u, 0u), E_NOT_OK);
    Can_DisableControllerInterrupts(0u);
    Can_EnableControllerInterrupts(0u);
    Can_DeInit();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 8);

    /* Main functions and interrupt entries are harmless without initialisation. */
    Can_MainFunction_Write();
    Can_MainFunction_Read();
    Can_MainFunction_BusOff();
    Can_MainFunction_Wakeup();
    Can_MainFunction_Mode();
    Can_Isr_Rx(CH_IRQ);
    Can_Isr_Tx(CH_IRQ);
    Can_Isr_BusOff(CH_IRQ);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 8);
}

static void test_init_rejects_bad_configuration(void)
{
    static const Can_ConfigType too_many = { controllers, 3u, objects, 6u };
    Can_ControllerStateType mode;

    setup(FALSE);
    (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
    Can_DeInit();
    Det_Init(NULL_PTR);

    Can_Init(NULL_PTR);
    UT_CHECK_EQ(last_det_error(), CAN_E_INIT_FAILED);
    Can_Init(&too_many);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_NOT_OK);

    Can_Init(&config);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_OK);
    UT_CHECK_EQ(mode, CAN_CS_STOPPED);
    UT_CHECK_EQ(CanSim_GetBaudrate(CH_POLLED)->BaudRateKbps, 500);
    UT_CHECK_EQ(CanSim_GetBaudrate(CH_IRQ)->FdBaudRateKbps, 2000);
    /* Only the interrupt driven controller has its sources unmasked. */
    UT_CHECK_EQ(CanSim_GetEnabledInterrupts(CH_POLLED), 0);
    UT_CHECK_EQ(CanSim_GetEnabledInterrupts(CH_IRQ), CAN_HW_EVENT_RX | CAN_HW_EVENT_TX | CAN_HW_EVENT_BUSOFF);

    /* A second initialisation without DeInit is refused. */
    Can_Init(&config);
    UT_CHECK_EQ(last_det_error(), CAN_E_TRANSITION);
}

static void test_mode_transitions(void)
{
    Can_ControllerStateType mode = CAN_CS_UNINIT;

    setup(FALSE);

    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STARTED), E_OK);
    UT_CHECK_EQ(mode_count, 1);
    UT_CHECK_EQ(mode_controller, 0);
    UT_CHECK_EQ(mode_last, CAN_CS_STARTED);
    UT_CHECK_EQ(CanSim_GetControllerMode(CH_POLLED), CAN_CS_STARTED);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_OK);
    UT_CHECK_EQ(mode, CAN_CS_STARTED);

    /* STARTED -> STARTED and STARTED -> SLEEP are invalid. */
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STARTED), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_TRANSITION);
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_SLEEP), E_NOT_OK);
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_UNINIT), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
    UT_CHECK_EQ(mode_count, 1);

    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STOPPED), E_OK);
    UT_CHECK_EQ(mode_last, CAN_CS_STOPPED);
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STOPPED), E_OK);      /* repeated stop is allowed */
    UT_CHECK_EQ(mode_count, 3);

    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_SLEEP), E_OK);
    UT_CHECK_EQ(mode_last, CAN_CS_SLEEP);
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STARTED), E_NOT_OK);  /* must wake up first */
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STOPPED), E_OK);      /* wake-up */
    UT_CHECK_EQ(mode_last, CAN_CS_STOPPED);

    UT_CHECK_EQ(Can_SetControllerMode(7u, CAN_CS_STARTED), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_CONTROLLER);
    UT_CHECK_EQ(Can_GetControllerMode(0u, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_POINTER);
    UT_CHECK_EQ(Can_GetControllerMode(2u, &mode), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_CONTROLLER);
}

static void test_slow_mode_transition_is_completed_by_main_function(void)
{
    Can_ControllerStateType mode = CAN_CS_UNINIT;
    static const uint8 data[1] = { 1u };

    setup(FALSE);
    CanSim_SetModeTransitionDelay(CH_POLLED, 3u);

    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STARTED), E_OK);
    UT_CHECK_EQ(mode_count, 0);                         /* not reached yet */
    (void)Can_GetControllerMode(0u, &mode);
    UT_CHECK_EQ(mode, CAN_CS_STOPPED);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 1u), E_NOT_OK);

    Can_MainFunction_Mode();
    UT_CHECK_EQ(mode_count, 0);
    Can_MainFunction_Mode();
    UT_CHECK_EQ(mode_count, 1);
    UT_CHECK_EQ(mode_last, CAN_CS_STARTED);
    (void)Can_GetControllerMode(0u, &mode);
    UT_CHECK_EQ(mode, CAN_CS_STARTED);
    Can_MainFunction_Mode();
    UT_CHECK_EQ(mode_count, 1);                         /* indicated once */
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 1u), E_OK);
}

static void test_write_polling(void)
{
    static const uint8 data[8] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };
    Can_HwFrameType frame;
    uint8 channel = 0xFFu;

    setup(TRUE);

    UT_CHECK_EQ(write_frame(HTH_A, 42u, 0x123u, data, 8u), E_OK);
    UT_CHECK_EQ(tester_frames, 1);
    UT_CHECK_EQ(tester_channel, CH_POLLED);
    UT_CHECK_EQ(tester_last.id, 0x123);
    UT_CHECK_EQ(tester_last.length, 8);
    UT_CHECK_MEM(tester_last.data, data, 8);
    UT_CHECK_EQ(CanSim_GetCapturedCount(), 1);
    UT_CHECK_EQ(CanSim_GetTxFrameCount(CH_POLLED), 1);

    /* Not confirmed before the main function ran; the mailbox stays busy until then. */
    UT_CHECK_EQ(txconf_count, 0);
    UT_CHECK_EQ(write_frame(HTH_A, 43u, 0x124u, data, 2u), CAN_BUSY);
    UT_CHECK_EQ(write_frame(HTH_B, 44u, 0x125u, data, 2u), E_OK);     /* other mailbox is free */
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_count, 2);
    UT_CHECK_EQ(txconf_last, 44);
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_count, 2);
    UT_CHECK_EQ(write_frame(HTH_A, 43u, 0x124u, data, 0u), E_OK);     /* zero length frame */

    UT_REQUIRE(CanSim_PopTxFrame(&channel, &frame));
    UT_CHECK_EQ(channel, CH_POLLED);
    UT_CHECK_EQ(frame.id, 0x123);
    UT_REQUIRE(CanSim_PopTxFrame(&channel, &frame));
    UT_CHECK_EQ(frame.id, 0x125);
    UT_REQUIRE(CanSim_PopTxFrame(&channel, &frame));
    UT_CHECK_EQ(frame.id, 0x124);
    UT_CHECK_EQ(frame.length, 0);
    UT_CHECK(!CanSim_PopTxFrame(&channel, &frame));
}

static void test_write_parameter_checks(void)
{
    static const uint8 data[16] = { 0u };

    setup(TRUE);

    UT_CHECK_EQ(write_frame(HRH_STD, 1u, 0x100u, data, 1u), E_NOT_OK);     /* receive object */
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_HANDLE);
    UT_CHECK_EQ(write_frame(6u, 1u, 0x100u, data, 1u), E_NOT_OK);          /* out of range */
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_HANDLE);
    UT_CHECK_EQ(Can_Write(HTH_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_POINTER);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 9u), E_NOT_OK);       /* classic frame > 8 */
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_DATA_LENGTH);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u | CAN_ID_FD_FLAG, data, 65u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_DATA_LENGTH);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, NULL_PTR, 1u), E_NOT_OK);   /* no trigger transmit here */
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_POINTER);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 6);
    UT_CHECK_EQ(tester_frames, 0);

    /* A stopped controller refuses to transmit without a development error. */
    (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 1u), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 6);
}

static void test_can_fd_frames_are_padded_to_a_valid_length(void)
{
    uint8 data[64];
    uint8 i;

    for (i = 0u; i < 64u; i++) { data[i] = (uint8)(i + 1u); }
    setup(TRUE);

    UT_CHECK_EQ(write_frame(HTH_B, 1u, 0x200u | CAN_ID_FD_FLAG, data, 10u), E_OK);
    UT_CHECK_EQ(tester_last.length, 12);
    UT_CHECK_MEM(tester_last.data, data, 10);
    UT_CHECK_EQ(tester_last.data[10], 0xAA);
    UT_CHECK_EQ(tester_last.data[11], 0xAA);
    UT_CHECK(tester_last.id == (0x200u | CAN_ID_FD_FLAG));
    Can_MainFunction_Write();

    UT_CHECK_EQ(write_frame(HTH_B, 1u, 0x200u | CAN_ID_FD_FLAG, data, 33u), E_OK);
    UT_CHECK_EQ(tester_last.length, 48);
    UT_CHECK_EQ(tester_last.data[32], 33);
    UT_CHECK_EQ(tester_last.data[47], 0xAA);
    Can_MainFunction_Write();

    UT_CHECK_EQ(write_frame(HTH_B, 1u, 0x200u | CAN_ID_FD_FLAG, data, 64u), E_OK);
    UT_CHECK_EQ(tester_last.length, 64);
    UT_CHECK_MEM(tester_last.data, data, 64);
    Can_MainFunction_Write();

    UT_CHECK_EQ(write_frame(HTH_B, 1u, 0x200u | CAN_ID_FD_FLAG, data, 5u), E_OK);   /* short FD frame: as is */
    UT_CHECK_EQ(tester_last.length, 5);
}

static void test_trigger_transmit(void)
{
    setup(TRUE);

    UT_CHECK_EQ(write_frame(HTH_B, 9u, 0x300u, NULL_PTR, 8u), E_OK);
    UT_CHECK_EQ(trigger_count, 1);
    UT_CHECK_EQ(tester_last.length, 3);
    UT_CHECK_EQ(tester_last.data[0], 0x11);
    UT_CHECK_EQ(tester_last.data[2], 0x33);
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_last, 9);

    /* Upper layer has no data: nothing is sent and the mailbox is free again. */
    trigger_result = E_NOT_OK;
    UT_CHECK_EQ(write_frame(HTH_B, 9u, 0x300u, NULL_PTR, 8u), E_NOT_OK);
    UT_CHECK_EQ(tester_frames, 1);
    trigger_result = E_OK;
    UT_CHECK_EQ(write_frame(HTH_B, 9u, 0x300u, NULL_PTR, 8u), E_OK);
}

static void test_receive_polling_and_filters(void)
{
    static const uint8 data[8] = { 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xA4u, 0xA5u, 0xA6u, 0xA7u };

    setup(TRUE);

    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, 0x105u, data, 8u), E_OK);
    UT_CHECK_EQ(rx_count, 0);                           /* polled controller: nothing yet */
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 1);
    UT_CHECK_EQ(rx_mailbox.CanId, 0x105);
    UT_CHECK_EQ(rx_mailbox.Hoh, HRH_STD);
    UT_CHECK_EQ(rx_mailbox.ControllerId, 0);
    UT_CHECK_EQ(rx_length, 8);
    UT_CHECK_MEM(rx_data, data, 8);

    /* Standard id outside the filter is dropped by the driver. */
    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, 0x110u, data, 2u), E_OK);
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 1);

    /* Extended identifiers arrive on the second receive object, even with the same low bits. */
    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, CAN_ID_EXTENDED_FLAG | 0x105u, data, 3u), E_OK);
    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, CAN_ID_EXTENDED_FLAG | 0x18DAF110u, data, 4u), E_OK);
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 3);
    UT_CHECK_EQ(rx_mailbox.Hoh, HRH_EXT);
    UT_CHECK(rx_mailbox.CanId == (CAN_ID_EXTENDED_FLAG | 0x18DAF110u));
    UT_CHECK_EQ(rx_length, 4);

    /* CAN FD frame of 64 bytes. */
    {
        uint8 big[64];
        uint8 i;

        for (i = 0u; i < 64u; i++) { big[i] = (uint8)(0x80u + i); }
        UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, CAN_ID_FD_FLAG | 0x10Fu, big, 64u), E_OK);
        Can_MainFunction_Read();
        UT_CHECK_EQ(rx_count, 4);
        UT_CHECK_EQ(rx_length, 64);
        UT_CHECK_MEM(rx_data, big, 64);
        UT_CHECK(rx_mailbox.CanId == (CAN_ID_FD_FLAG | 0x10Fu));
    }

    /* A stopped controller does not acknowledge frames. */
    (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, 0x105u, data, 8u), E_NOT_OK);
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 4);
}

static void test_interrupt_driven_controller(void)
{
    static const uint8 data[3] = { 9u, 8u, 7u };

    setup(TRUE);

    /* Reception is indicated inside the injection, no main function involved. */
    UT_CHECK_EQ(CanSim_InjectRx(CH_IRQ, 0x7FFu, data, 3u), E_OK);
    UT_CHECK_EQ(rx_count, 1);
    UT_CHECK_EQ(rx_mailbox.Hoh, HRH_IRQ);
    UT_CHECK_EQ(rx_mailbox.ControllerId, 1);

    /* Transmission is confirmed before Can_Write() returns. */
    UT_CHECK_EQ(write_frame(HTH_IRQ, 5u, 0x111u, data, 3u), E_OK);
    UT_CHECK_EQ(txconf_count, 1);
    UT_CHECK_EQ(txconf_last, 5);
    UT_CHECK_EQ(tester_channel, CH_IRQ);

    /* The confirmation handler may transmit again on the same mailbox. */
    write_in_txconf = 1;
    UT_CHECK_EQ(write_frame(HTH_IRQ, 6u, 0x112u, data, 3u), E_OK);
    UT_CHECK_EQ(write_in_txconf_result, E_OK);
    UT_CHECK_EQ(txconf_count, 3);
    UT_CHECK_EQ(txconf_last, 77);
    UT_CHECK_EQ(CanSim_GetTxFrameCount(CH_IRQ), 3);

    /* The polling main functions leave this controller alone. */
    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, 0x100u, data, 1u), E_OK);
    UT_CHECK_EQ(rx_count, 1);
    Can_Isr_Rx(CH_POLLED);                              /* a port may still call the entry directly */
    UT_CHECK_EQ(rx_count, 2);
}

static void test_interrupt_disable_nesting(void)
{
    static const uint8 data[1] = { 0x5Au };

    setup(TRUE);

    Can_EnableControllerInterrupts(1u);                 /* without a prior disable: no effect */
    Can_DisableControllerInterrupts(1u);
    Can_DisableControllerInterrupts(1u);
    UT_CHECK_EQ(CanSim_GetEnabledInterrupts(CH_IRQ), 0);

    UT_CHECK_EQ(CanSim_InjectRx(CH_IRQ, 0x10u, data, 1u), E_OK);
    UT_CHECK_EQ(write_frame(HTH_IRQ, 3u, 0x20u, data, 1u), E_OK);
    UT_CHECK_EQ(rx_count, 0);
    UT_CHECK_EQ(txconf_count, 0);

    Can_EnableControllerInterrupts(1u);
    UT_CHECK_EQ(rx_count, 0);                           /* still disabled once */
    Can_EnableControllerInterrupts(1u);
    UT_CHECK_EQ(rx_count, 1);                           /* pending events are served now */
    UT_CHECK_EQ(txconf_count, 1);
    UT_CHECK(CanSim_GetEnabledInterrupts(CH_IRQ) != 0u);

    Can_DisableControllerInterrupts(5u);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_CONTROLLER);
    Can_EnableControllerInterrupts(5u);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_bus_off_polling(void)
{
    static const uint8 data[2] = { 1u, 2u };
    Can_ControllerStateType mode = CAN_CS_UNINIT;
    Can_ErrorStateType      error = CAN_ERRORSTATE_ACTIVE;

    setup(TRUE);
    CanSim_SetTxConfirmationMode(CH_POLLED, CAN_SIM_TXCONF_MANUAL);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 2u), E_OK);       /* stays in the mailbox */

    CanSim_TriggerBusOff(CH_POLLED);
    UT_CHECK_EQ(busoff_count, 0);
    Can_MainFunction_BusOff();
    UT_CHECK_EQ(busoff_count, 1);
    UT_CHECK_EQ(busoff_controller, 0);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_OK);
    UT_CHECK_EQ(mode, CAN_CS_STOPPED);
    UT_CHECK_EQ(Can_GetControllerErrorState(0u, &error), E_OK);
    UT_CHECK_EQ(error, CAN_ERRORSTATE_BUSOFF);
    Can_MainFunction_BusOff();
    UT_CHECK_EQ(busoff_count, 1);

    /* The pending frame is cancelled: no confirmation, not even after the restart. */
    UT_CHECK_EQ(write_frame(HTH_A, 2u, 0x100u, data, 2u), E_NOT_OK);
    UT_CHECK_EQ(Can_SetControllerMode(0u, CAN_CS_STARTED), E_OK);
    (void)CanSim_ReleaseTxConfirmations(CH_POLLED, 8u);
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_count, 0);
    (void)Can_GetControllerErrorState(0u, &error);
    UT_CHECK_EQ(error, CAN_ERRORSTATE_ACTIVE);
    UT_CHECK_EQ(write_frame(HTH_A, 2u, 0x100u, data, 2u), E_OK);       /* mailbox usable again */

    UT_CHECK_EQ(Can_GetControllerErrorState(0u, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_POINTER);
    UT_CHECK_EQ(Can_GetControllerErrorState(9u, &error), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_CONTROLLER);
    CanSim_SetErrorState(CH_POLLED, CAN_ERRORSTATE_PASSIVE);
    (void)Can_GetControllerErrorState(0u, &error);
    UT_CHECK_EQ(error, CAN_ERRORSTATE_PASSIVE);
}

static void test_bus_off_interrupt(void)
{
    Can_ControllerStateType mode = CAN_CS_UNINIT;

    setup(TRUE);
    CanSim_TriggerBusOff(CH_IRQ);
    UT_CHECK_EQ(busoff_count, 1);
    UT_CHECK_EQ(busoff_controller, 1);
    (void)Can_GetControllerMode(1u, &mode);
    UT_CHECK_EQ(mode, CAN_CS_STOPPED);
    (void)Can_GetControllerMode(0u, &mode);
    UT_CHECK_EQ(mode, CAN_CS_STARTED);                  /* other controller unaffected */
}

static void test_held_back_and_missing_confirmations(void)
{
    static const uint8 data[1] = { 0u };

    setup(TRUE);
    CanSim_SetTxConfirmationMode(CH_POLLED, CAN_SIM_TXCONF_MANUAL);
    UT_CHECK_EQ(write_frame(HTH_A, 1u, 0x100u, data, 1u), E_OK);
    UT_CHECK_EQ(write_frame(HTH_B, 2u, 0x101u, data, 1u), E_OK);
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_count, 0);
    UT_CHECK_EQ(write_frame(HTH_A, 3u, 0x102u, data, 1u), CAN_BUSY);

    UT_CHECK_EQ(CanSim_ReleaseTxConfirmations(CH_POLLED, 1u), 1);       /* oldest first */
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_count, 1);
    UT_CHECK_EQ(txconf_last, 1);
    UT_CHECK_EQ(CanSim_ReleaseTxConfirmations(CH_POLLED, 5u), 1);
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_last, 2);
    UT_CHECK_EQ(CanSim_ReleaseTxConfirmations(CH_POLLED, 5u), 0);

    /* Stopping the controller drops a frame that was never acknowledged. */
    CanSim_SetTxConfirmationMode(CH_POLLED, CAN_SIM_TXCONF_DROP);
    UT_CHECK_EQ(write_frame(HTH_A, 4u, 0x100u, data, 1u), E_OK);
    Can_MainFunction_Write();
    UT_CHECK_EQ(write_frame(HTH_A, 5u, 0x100u, data, 1u), CAN_BUSY);
    (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
    (void)Can_SetControllerMode(0u, CAN_CS_STARTED);
    CanSim_SetTxConfirmationMode(CH_POLLED, CAN_SIM_TXCONF_IMMEDIATE);
    UT_CHECK_EQ(write_frame(HTH_A, 5u, 0x100u, data, 1u), E_OK);
    Can_MainFunction_Write();
    UT_CHECK_EQ(txconf_count, 3);
    UT_CHECK_EQ(txconf_last, 5);

    /* A mailbox the hardware reports as occupied. */
    CanSim_SetMailboxBusy(CH_POLLED, 0u, TRUE);
    UT_CHECK_EQ(write_frame(HTH_A, 6u, 0x100u, data, 1u), CAN_BUSY);
    UT_CHECK_EQ(write_frame(HTH_B, 7u, 0x100u, data, 1u), E_OK);
    CanSim_SetMailboxBusy(CH_POLLED, CAN_SIM_ALL_MAILBOXES, FALSE);
    UT_CHECK_EQ(write_frame(HTH_A, 6u, 0x100u, data, 1u), E_OK);
}

static void test_set_baudrate(void)
{
    setup(FALSE);

    UT_CHECK_EQ(Can_SetBaudrate(0u, 1u), E_OK);
    UT_CHECK_EQ(CanSim_GetBaudrate(CH_POLLED)->BaudRateKbps, 250);
    UT_CHECK_EQ(Can_SetBaudrate(0u, 9u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_BAUDRATE);
    UT_CHECK_EQ(Can_SetBaudrate(4u, 0u), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_CONTROLLER);

    (void)Can_SetControllerMode(0u, CAN_CS_STARTED);
    UT_CHECK_EQ(Can_SetBaudrate(0u, 0u), E_NOT_OK);     /* only while stopped */
    UT_CHECK_EQ(CanSim_GetBaudrate(CH_POLLED)->BaudRateKbps, 250);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_deinit_and_version(void)
{
    Std_VersionInfoType     version;
    Can_ControllerStateType mode;

    setup(TRUE);
    Can_DeInit();                                       /* controllers still started */
    UT_CHECK_EQ(last_det_error(), CAN_E_TRANSITION);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_OK);

    (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
    (void)Can_SetControllerMode(1u, CAN_CS_SLEEP);      /* invalid from STARTED */
    (void)Can_SetControllerMode(1u, CAN_CS_STOPPED);
    Can_DeInit();
    UT_CHECK_EQ(CanSim_GetControllerMode(CH_POLLED), CAN_CS_UNINIT);
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(Can_GetControllerMode(0u, &mode), E_NOT_OK);
    UT_CHECK_EQ(last_det_error(), CAN_E_UNINIT);

    Can_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, CAN_MODULE_ID);
    UT_CHECK_EQ(version.vendorID, CAN_VENDOR_ID);
    Can_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det_error(), CAN_E_PARAM_POINTER);

    Can_Init(&config);                                  /* leave the driver initialised for setup() */
}

static void test_capture_queue_and_rx_overrun(void)
{
    static const uint8 data[1] = { 0u };
    Can_HwFrameType frame;
    uint16 i;

    setup(TRUE);

    /* More frames than the tester capture can hold: the oldest are dropped. */
    for (i = 0u; i < (CAN_SIM_CAPTURE_SIZE + 10u); i++) {
        UT_CHECK_EQ(write_frame(HTH_IRQ, 1u, (Can_IdType)i, data, 1u), E_OK);
    }
    UT_CHECK_EQ(CanSim_GetCapturedCount(), CAN_SIM_CAPTURE_SIZE);
    UT_REQUIRE(CanSim_PopTxFrame(NULL_PTR, &frame));
    UT_CHECK_EQ(frame.id, 10);
    CanSim_ClearCaptured();
    UT_CHECK_EQ(CanSim_GetCapturedCount(), 0);

    /* The polled controller is not serviced: its receive queue overruns. */
    for (i = 0u; i < CAN_SIM_RX_QUEUE_SIZE; i++) {
        UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, 0x100u, data, 1u), E_OK);
    }
    UT_CHECK_EQ(CanSim_InjectRx(CH_POLLED, 0x100u, data, 1u), E_NOT_OK);
    UT_CHECK_EQ(CanSim_GetRxOverrunCount(CH_POLLED), 1);
    /* One main function call takes a bounded number of frames. */
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 32);
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 64);
    Can_MainFunction_Read();
    UT_CHECK_EQ(rx_count, 64);
}

int main(void)
{
    UT_RUN(test_uninitialised_services_report_det);
    UT_RUN(test_init_rejects_bad_configuration);
    UT_RUN(test_mode_transitions);
    UT_RUN(test_slow_mode_transition_is_completed_by_main_function);
    UT_RUN(test_write_polling);
    UT_RUN(test_write_parameter_checks);
    UT_RUN(test_can_fd_frames_are_padded_to_a_valid_length);
    UT_RUN(test_trigger_transmit);
    UT_RUN(test_receive_polling_and_filters);
    UT_RUN(test_interrupt_driven_controller);
    UT_RUN(test_interrupt_disable_nesting);
    UT_RUN(test_bus_off_polling);
    UT_RUN(test_bus_off_interrupt);
    UT_RUN(test_held_back_and_missing_confirmations);
    UT_RUN(test_set_baudrate);
    UT_RUN(test_deinit_and_version);
    UT_RUN(test_capture_queue_and_rx_overrun);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
