/*
 * Integration test of the demo ECU: all BSW modules, the transformers, the
 * RTE and the example components run together on the simulation ports.  The
 * test plays the CAN partner, the UDS tester and the application core.
 */
#include "DemoSim.h"
#include "DemoEcu_Integration.h"
#include "IoHwAb.h"
#include "Det.h"
#include "Os.h"
#include "E2E.h"
#include "Can_Hw_Sim.h"
#include "Mcu_Hw_Sim.h"
#include "CanIf_Cfg.h"
#include "CanNm_Cfg.h"
#include "CddShm_Cfg.h"
#include "Dem_Cfg.h"
#include "E2EXf_Cfg.h"
#include "utest.h"

#define IGNITION_ON     2u

static uint8  rsp[160];
static sint32 rsp_len;

/* Sends a physical request and keeps the response in rsp / rsp_len. */
#define UDS(...) \
    do { const uint8 req_[] = { __VA_ARGS__ }; \
         rsp_len = DemoSim_Uds(FALSE, req_, (uint16)sizeof(req_), rsp, (uint16)sizeof(rsp), 1500u); } while (0)

#define EXPECT_RSP(...) \
    do { const uint8 exp_[] = { __VA_ARGS__ }; UT_CHECK_EQ(rsp_len, (sint32)sizeof(exp_)); \
         if (rsp_len == (sint32)sizeof(exp_)) { UT_CHECK_MEM(rsp, exp_, sizeof(exp_)); } } while (0)

/* Checks that no module reported a development error and lists them otherwise. */
static void expect_no_development_errors(void)
{
    Det_LogEntryType entry;

    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    if (Det_GetCount(DET_KIND_DEVELOPMENT) != 0u) {
        uint8 i;

        for (i = 0u; i < Det_GetLogSize(); i++) {
            (void)Det_GetLogEntry(i, &entry);
            printf("      Det: module %u, service 0x%02X, error 0x%02X, kind %d\n", entry.ModuleId, entry.ApiId,
                   entry.ErrorId, (int)entry.Kind);
        }
    }
}

static void start_ecu(boolean eraseFlash)
{
    DemoSim_PowerOn(eraseFlash);
    IoHwAb_SetWheelSpeeds(5000u, 5020u);                    /* 50.00 / 50.20 km/h */
    UT_REQUIRE(DemoSim_RunUntilStarted(1000u));
    DemoSim_SetBodyStatus(TRUE, IGNITION_ON, 21);
    DemoSim_SetTorqueRequest(TRUE, 120, TRUE);
    DemoSim_Run(600u);                                      /* network up, E2E state machines valid */
}

static boolean unlock_security(void)
{
    boolean retVal;

    UDS(0x10u, 0x03u);
    if ((rsp_len != 6) || (rsp[0] != 0x50u)) {
        retVal = FALSE;
    } else {
        UDS(0x27u, 0x01u);
        if ((rsp_len != 6) || (rsp[0] != 0x67u)) {
            retVal = FALSE;
        } else {
            uint8 key[4];

            DemoSim_ComputeKey(&rsp[2], key);
            UDS(0x27u, 0x02u, key[0], key[1], key[2], key[3]);
            retVal = (boolean)((rsp_len == 2) && (rsp[0] == 0x67u) && (rsp[1] == 0x02u));
        }
    }

    return retVal;
}

/* TRUE if a ReadDTCInformation (0x19 0x02) response lists the DTC; returns its status byte. */
static boolean dtc_reported(uint32 dtc, uint8 statusMask, uint8* status)
{
    boolean retVal;
    boolean retDone = FALSE;

    UDS(0x19u, 0x02u, statusMask);
    if ((rsp_len < 3) || (rsp[0] != 0x59u) || (rsp[1] != 0x02u)) {
        retVal = FALSE;
    } else {
        sint32 i;

        for (i = 3; (retDone == FALSE) && ((i + 3) < rsp_len); i += 4) {
            if ((((uint32)rsp[i] << 16) | ((uint32)rsp[i + 1] << 8) | rsp[i + 2]) == dtc) {
                if (status != NULL_PTR) { *status = rsp[i + 3]; }
                retVal = TRUE;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = FALSE;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */

static void test_startup_and_cyclic_communication(void)
{
    static const E2E_P05ConfigType p05 = { 0u, 64u, E2EXF_DATAID_WheelSpeeds, 15u };
    E2E_P05CheckStateType check;
    uint8  frame[8];
    uint8  length = 0u;
    uint32 dynamics, wheels, nm;

    DemoSim_PowerOn(TRUE);
    IoHwAb_SetWheelSpeeds(5000u, 5020u);
    UT_REQUIRE(DemoSim_RunUntilStarted(1000u));
    UT_CHECK(DemoSim_Now() < 300u);                         /* NvM_ReadAll on blank flash + init */
    DemoSim_Run(500u);

    dynamics = DemoSim_CanTxCount(CANIF_CANID_VEHICLE_DYNAMICS);
    wheels   = DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS);
    nm       = DemoSim_CanTxCount(CANIF_CANID_NM_OWN);
    DemoSim_Run(1000u);
    /* periods: 20 ms, 10 ms, NM 100 ms */
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_VEHICLE_DYNAMICS) - dynamics >= 49u);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_VEHICLE_DYNAMICS) - dynamics <= 51u);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) - wheels >= 99u);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) - wheels <= 101u);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_NM_OWN) - nm >= 9u);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_NM_OWN) - nm <= 11u);

    /* plain Com signal: vehicle speed = mean of the axles, little endian */
    UT_REQUIRE(DemoSim_CanLastTx(CANIF_CANID_VEHICLE_DYNAMICS, frame, &length));
    UT_CHECK_EQ(length, 8);
    UT_CHECK_EQ(frame[0] | (frame[1] << 8), 5010);

    /* signal group through ComXf + E2EXf: CRC and layout as the receiver sees them */
    UT_REQUIRE(DemoSim_CanLastTx(CANIF_CANID_WHEEL_SPEEDS, frame, &length));
    (void)E2E_P05CheckInit(&check);
    UT_CHECK_EQ(E2E_P05Check(&p05, &check, frame, 8u), E2E_E_OK);
    UT_CHECK(check.Status != E2E_P05STATUS_ERROR);
    UT_CHECK_EQ(frame[3] | (frame[4] << 8), 5000);
    UT_CHECK_EQ(frame[5] | (frame[6] << 8), 5020);
    UT_CHECK_EQ(frame[7], 3);

    /* NM PDU: source node identifier in byte 0 */
    UT_REQUIRE(DemoSim_CanLastTx(CANIF_CANID_NM_OWN, frame, &length));
    UT_CHECK_EQ(frame[0], CANNM_NODE_ID);

    expect_no_development_errors();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_torque_request_through_e2e_chain(void)
{
    VehicleStatus_T status;
    uint8 dtcStatus = 0u;

    start_ecu(TRUE);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 120);
    UT_CHECK_EQ(status.TorqueEnabled, TRUE);
    UT_CHECK_EQ(status.TorqueLimit, 300);
    UT_CHECK_EQ(status.VehicleSpeed, 5010);
    UT_CHECK_EQ(status.Samples.Size, 4);
    UT_CHECK_EQ(status.Samples.Values[3], 5010);

    DemoSim_SetTorqueRequest(TRUE, 500, TRUE);              /* above the calibrated limit */
    DemoSim_Run(200u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 300);

    DemoSim_SetTorqueRequest(TRUE, -700, TRUE);
    DemoSim_Run(200u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, -300);

    DemoSim_SetTorqueRequest(TRUE, 100, FALSE);             /* enable bit cleared */
    DemoSim_Run(200u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 0);
    UT_CHECK_EQ(status.TorqueEnabled, FALSE);

    /* Corrupted frames: E2E detects them, the monitor fails, the FiM inhibits the function. */
    DemoSim_SetTorqueRequest(TRUE, 100, TRUE);
    DemoSim_Run(200u);
    UT_CHECK(!dtc_reported(DEM_DTC_TORQUE_REQUEST_E2E, 0xFFu, NULL_PTR));
    DemoSim_CorruptTorqueRequests(8u);
    DemoSim_Run(200u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 0);
    UT_CHECK_EQ(status.TorqueEnabled, FALSE);
    UT_CHECK(dtc_reported(DEM_DTC_TORQUE_REQUEST_E2E, 0xFFu, &dtcStatus));
    UT_CHECK_EQ(dtcStatus & 0x09u, 0x09u);                  /* testFailed + confirmedDTC */

    /* Communication recovers: the monitor passes, the function is released again. */
    DemoSim_Run(600u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 100);
    UT_CHECK_EQ(status.TorqueRequestState, 0x00);
    UT_CHECK(dtc_reported(DEM_DTC_TORQUE_REQUEST_E2E, 0xFFu, &dtcStatus));
    UT_CHECK_EQ(dtcStatus & 0x01u, 0x00u);                  /* not failed any more, still stored */
    UT_CHECK_EQ(dtcStatus & 0x08u, 0x08u);
    expect_no_development_errors();
}

static void test_torque_request_timeout(void)
{
    VehicleStatus_T status;
    uint8 dtcStatus = 0u;

    start_ecu(TRUE);
    DemoSim_SetTorqueRequest(FALSE, 0, FALSE);              /* the partner stops sending */
    DemoSim_Run(400u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 0);
    UT_CHECK_EQ(status.TorqueEnabled, FALSE);
    UT_CHECK(dtc_reported(DEM_DTC_TORQUE_REQUEST_TIMEOUT, 0x01u, &dtcStatus));

    DemoSim_SetTorqueRequest(TRUE, 80, TRUE);
    DemoSim_Run(600u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.AppliedTorque, 80);
    UT_CHECK(!dtc_reported(DEM_DTC_TORQUE_REQUEST_TIMEOUT, 0x01u, NULL_PTR));   /* testFailed cleared */
}

static void test_uds_services(void)
{
    VehicleStatus_T status;
    static const uint8 newVin[17] = { 'W', 'V', 'W', 'Z', 'Z', 'Z', '1', 'J', 'Z', 'X', 'W', '0', '0', '0', '0', '4', '2' };
    uint8 request[20];
    uint8 key[4];

    start_ecu(TRUE);

    /* default session */
    UDS(0x22u, 0xF1u, 0x86u);
    EXPECT_RSP(0x62u, 0xF1u, 0x86u, 0x01u);
    UDS(0x22u, 0x01u, 0x00u);
    EXPECT_RSP(0x62u, 0x01u, 0x00u, 0x13u, 0x92u);          /* 5010 */
    UDS(0x22u, 0x01u, 0x00u, 0x01u, 0x01u);                 /* two DIDs in one request */
    EXPECT_RSP(0x62u, 0x01u, 0x00u, 0x13u, 0x92u, 0x01u, 0x01u, 0x01u, 0x2Cu);
    UDS(0x3Eu, 0x00u);
    EXPECT_RSP(0x7Eu, 0x00u);
    UDS(0x99u);
    EXPECT_RSP(0x7Fu, 0x99u, 0x11u);                        /* serviceNotSupported */
    UDS(0x22u, 0x12u, 0x34u);
    EXPECT_RSP(0x7Fu, 0x22u, 0x31u);                        /* requestOutOfRange */
    UDS(0x27u, 0x01u);
    EXPECT_RSP(0x7Fu, 0x27u, 0x7Fu);                        /* not in the default session */
    UDS(0x2Eu, 0x01u, 0x01u, 0x00u, 0xC8u);
    EXPECT_RSP(0x7Fu, 0x2Eu, 0x7Fu);

    /* functional addressing: TesterPresent with suppressPosRspMsgIndicationBit gets no answer */
    {
        static const uint8 testerPresent[] = { 0x3Eu, 0x80u };
        UT_CHECK_EQ(DemoSim_Uds(TRUE, testerPresent, 2u, rsp, (uint16)sizeof(rsp), 100u), 0);
    }

    /* extended session: timing parameters P2 = 50 ms, P2* = 5000 ms */
    UDS(0x10u, 0x03u);
    EXPECT_RSP(0x50u, 0x03u, 0x00u, 0x32u, 0x01u, 0xF4u);
    UDS(0x22u, 0xF1u, 0x86u);
    EXPECT_RSP(0x62u, 0xF1u, 0x86u, 0x03u);
    UDS(0x2Eu, 0x01u, 0x01u, 0x00u, 0xC8u);
    EXPECT_RSP(0x7Fu, 0x2Eu, 0x33u);                        /* securityAccessDenied */

    /* security access: wrong key, then the right one */
    UDS(0x27u, 0x01u);
    UT_REQUIRE_EQ(rsp_len, 6);
    UDS(0x27u, 0x02u, 0x00u, 0x00u, 0x00u, 0x00u);
    EXPECT_RSP(0x7Fu, 0x27u, 0x35u);                        /* invalidKey */
    UDS(0x27u, 0x01u);
    UT_REQUIRE_EQ(rsp_len, 6);
    UT_CHECK_EQ(rsp[0], 0x67);
    DemoSim_ComputeKey(&rsp[2], key);
    UDS(0x27u, 0x02u, key[0], key[1], key[2], key[3]);
    EXPECT_RSP(0x67u, 0x02u);

    /* write the calibration: the control component uses it at once */
    UDS(0x2Eu, 0x01u, 0x01u, 0x00u, 0x64u);                 /* 100 Nm */
    EXPECT_RSP(0x6Eu, 0x01u, 0x01u);
    DemoSim_Run(200u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.TorqueLimit, 100);
    UT_CHECK_EQ(status.AppliedTorque, 100);
    UDS(0x2Eu, 0x01u, 0x01u, 0x13u, 0x88u);                 /* 5000 Nm: rejected by the component */
    EXPECT_RSP(0x7Fu, 0x2Eu, 0x31u);

    /* write the VIN: segmented request, answered when the NvM finished the write */
    request[0] = 0x2Eu; request[1] = 0xF1u; request[2] = 0x90u;
    memcpy(&request[3], newVin, 17u);
    rsp_len = DemoSim_Uds(FALSE, request, 20u, rsp, (uint16)sizeof(rsp), 2000u);
    EXPECT_RSP(0x6Eu, 0xF1u, 0x90u);
    UDS(0x22u, 0xF1u, 0x90u);                               /* segmented response */
    UT_REQUIRE_EQ(rsp_len, 20);
    UT_CHECK_MEM(&rsp[3], newVin, 17);

    /* routine control */
    UDS(0x31u, 0x03u, 0x02u, 0x03u);
    EXPECT_RSP(0x7Fu, 0x31u, 0x24u);                        /* results before start: requestSequenceError */
    UDS(0x31u, 0x01u, 0x02u, 0x03u);
    EXPECT_RSP(0x71u, 0x01u, 0x02u, 0x03u);
    UDS(0x31u, 0x03u, 0x02u, 0x03u);
    EXPECT_RSP(0x71u, 0x03u, 0x02u, 0x03u, 0x01u);

    /* S3 timeout: without tester present the ECU falls back to the default session */
    DemoSim_Run(5200u);
    UDS(0x22u, 0xF1u, 0x86u);
    EXPECT_RSP(0x62u, 0xF1u, 0x86u, 0x01u);
    expect_no_development_errors();
}

static void test_dtc_lifecycle(void)
{
    uint8 dtcStatus = 0u;

    start_ecu(TRUE);
    UDS(0x19u, 0x01u, 0x09u);                               /* number of DTCs failed or confirmed */
    EXPECT_RSP(0x59u, 0x01u, 0xFFu, 0x01u, 0x00u, 0x00u);

    IoHwAb_SetWheelSpeeds(1000u, 3000u);                    /* axles disagree by 20 km/h */
    DemoSim_Run(100u);
    UT_CHECK(dtc_reported(DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE, 0x08u, &dtcStatus));
    UT_CHECK_EQ(dtcStatus & 0x0Bu, 0x0Bu);                  /* failed, failed this cycle, confirmed */
    UDS(0x19u, 0x01u, 0x09u);
    EXPECT_RSP(0x59u, 0x01u, 0xFFu, 0x01u, 0x00u, 0x01u);

    /* freeze frame record 1: DID 0x0100 = vehicle speed when the fault was detected (20.00 km/h) */
    UDS(0x19u, 0x04u, 0x50u, 0x01u, 0x64u, 0x01u);
    UT_REQUIRE(rsp_len >= 12);
    UT_CHECK_EQ(rsp[0], 0x59);
    UT_CHECK_EQ(rsp[1], 0x04);
    UT_CHECK_EQ(rsp[2], 0x50);
    UT_CHECK_EQ(rsp[6], 0x01);                              /* record number */
    UT_CHECK_EQ(rsp[7], 0x01);                              /* one DID */
    UT_CHECK_EQ(rsp[8], 0x01);
    UT_CHECK_EQ(rsp[9], 0x00);
    UT_CHECK_EQ((rsp[10] << 8) | rsp[11], 2000);

    /* extended data record 1: occurrence counter */
    UDS(0x19u, 0x06u, 0x50u, 0x01u, 0x64u, 0x01u);
    UT_REQUIRE_EQ(rsp_len, 8);
    UT_CHECK_EQ(rsp[6], 0x01);
    UT_CHECK_EQ(rsp[7], 0x01);

    /* fault heals: still stored as confirmed */
    IoHwAb_SetWheelSpeeds(3000u, 3010u);
    DemoSim_Run(100u);
    UT_CHECK(dtc_reported(DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE, 0x08u, &dtcStatus));
    UT_CHECK_EQ(dtcStatus & 0x01u, 0x00u);

    /* ControlDTCSetting off: a new fault is not recorded */
    UDS(0x10u, 0x03u);
    UDS(0x14u, 0xFFu, 0xFFu, 0xFFu);
    EXPECT_RSP(0x54u);
    UDS(0x85u, 0x02u);
    EXPECT_RSP(0xC5u, 0x02u);
    IoHwAb_SetWheelSpeeds(1000u, 3000u);
    DemoSim_Run(100u);
    UT_CHECK(!dtc_reported(DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE, 0xFFu, NULL_PTR));
    UDS(0x85u, 0x01u);
    EXPECT_RSP(0xC5u, 0x01u);
    DemoSim_Run(100u);
    UT_CHECK(dtc_reported(DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE, 0x01u, NULL_PTR));
    expect_no_development_errors();
}

static void test_communication_control(void)
{
    uint32 before;

    start_ecu(TRUE);
    UDS(0x10u, 0x03u);
    UDS(0x28u, 0x01u, 0x01u);                               /* enableRxAndDisableTx, normal messages */
    EXPECT_RSP(0x68u, 0x01u);
    DemoSim_Run(50u);
    before = DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS);
    DemoSim_Run(300u);
    UT_CHECK_EQ(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS), before);       /* application PDUs silent */
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_NM_OWN) > 0u);

    UDS(0x3Eu, 0x00u);                                      /* diagnostics still answers */
    EXPECT_RSP(0x7Eu, 0x00u);
    UDS(0x28u, 0x00u, 0x01u);                               /* enableRxAndTx */
    EXPECT_RSP(0x68u, 0x00u);
    DemoSim_Run(300u);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) >= before + 25u);
}

static void test_shared_memory_services(void)
{
    VehicleStatus_T status;
    uint8  frame[8];
    uint8  data[16];
    uint8  length = 0u;
    uint16 shmLength = 0u;
    uint16 applied = 0u;
    uint8  returnCode = 0xFFu;
    uint32 count;

    start_ecu(TRUE);

    /* gateway: the CAN frame BodyStatus is forwarded to the application core unchanged */
    UT_CHECK(DemoSim_ShmRxCount(CDDSHM_WIRE_ID_BODY_STATUS) >= 5u);
    UT_REQUIRE(DemoSim_ShmLastRx(CDDSHM_WIRE_ID_BODY_STATUS, data, &shmLength));
    UT_CHECK_EQ(shmLength, 4);
    UT_CHECK_EQ(data[0], IGNITION_ON);
    UT_CHECK_EQ(data[1], 21);

    /* event from the application core: SOME/IP + E2E profile 4 */
    UT_CHECK(DemoSim_SendDriverCommand(DRIVER_COMMAND_SET_GEAR, 3u, FALSE));
    DemoSim_Run(50u);
    UT_REQUIRE(DemoSim_CanLastTx(CANIF_CANID_VEHICLE_DYNAMICS, frame, &length));
    UT_CHECK_EQ((frame[2] >> 1) & 0x07, 3);
    UT_CHECK(DemoSim_SendDriverCommand(DRIVER_COMMAND_SET_GEAR, 5u, TRUE));     /* corrupted: ignored */
    DemoSim_Run(50u);
    UT_REQUIRE(DemoSim_CanLastTx(CANIF_CANID_VEHICLE_DYNAMICS, frame, &length));
    UT_CHECK_EQ((frame[2] >> 1) & 0x07, 3);

    /* client/server over SOME/IP: CalibrationService.SetTorqueLimit */
    UT_REQUIRE(DemoSim_CallSetTorqueLimit(250u, &applied, &returnCode));
    UT_CHECK_EQ(returnCode, 0x00);
    UT_CHECK_EQ(applied, 250);
    DemoSim_Run(150u);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.TorqueLimit, 250);
    UT_REQUIRE(DemoSim_CallSetTorqueLimit(5000u, &applied, &returnCode));
    UT_CHECK_EQ(returnCode, 0x20);                          /* application error 1 + 0x1F */

    /* the status record keeps flowing with increasing time stamps */
    count = DemoSim_ShmRxCount(CDDSHM_WIRE_ID_VEHICLE_STATUS);
    DemoSim_Run(500u);
    UT_CHECK_EQ(DemoSim_ShmRxCount(CDDSHM_WIRE_ID_VEHICLE_STATUS) - count, 5);
    expect_no_development_errors();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_ecu_reset_and_nonvolatile_data(void)
{
    VehicleStatus_T status;
    static const uint8 newVin[17] = { 'P', 'E', 'R', 'S', 'I', 'S', 'T', 'E', 'N', 'T', '0', '0', '0', '0', '0', '0', '7' };
    uint8  request[20];
    uint16 applied = 0u;
    uint8  returnCode = 0xFFu;
    uint32 waited;

    start_ecu(TRUE);
    UT_REQUIRE(unlock_security());
    request[0] = 0x2Eu; request[1] = 0xF1u; request[2] = 0x90u;
    memcpy(&request[3], newVin, 17u);
    rsp_len = DemoSim_Uds(FALSE, request, 20u, rsp, (uint16)sizeof(rsp), 2000u);
    EXPECT_RSP(0x6Eu, 0xF1u, 0x90u);
    UT_REQUIRE(DemoSim_CallSetTorqueLimit(180u, &applied, &returnCode));
    IoHwAb_SetWheelSpeeds(1000u, 3000u);                    /* leaves a confirmed DTC */
    DemoSim_Run(100u);
    IoHwAb_SetWheelSpeeds(5000u, 5020u);
    DemoSim_Run(100u);

    /* ECUReset: positive response first, then NvM_WriteAll and the reset */
    UDS(0x11u, 0x01u);
    EXPECT_RSP(0x51u, 0x01u);
    for (waited = 0u; (waited < 3000u) && (Os_IsShutdown() == FALSE); waited++) {
        DemoSim_Run(1u);
    }
    UT_CHECK(Os_IsShutdown());
    UT_CHECK_EQ(McuSim_GetResetRequests(), 1);

    /* next power cycle on the same flash content */
    DemoSim_PowerOn(FALSE);
    UT_REQUIRE(DemoSim_RunUntilStarted(1000u));
    DemoSim_SetBodyStatus(TRUE, IGNITION_ON, 21);
    DemoSim_SetTorqueRequest(TRUE, 300, TRUE);
    DemoSim_Run(700u);
    UDS(0x22u, 0xF1u, 0x90u);
    UT_REQUIRE_EQ(rsp_len, 20);
    UT_CHECK_MEM(&rsp[3], newVin, 17);
    UT_REQUIRE(DemoSim_GetVehicleStatus(&status));
    UT_CHECK_EQ(status.TorqueLimit, 180);
    UT_CHECK_EQ(status.AppliedTorque, 180);
    UT_CHECK(dtc_reported(DEM_DTC_WHEEL_SPEED_IMPLAUSIBLE, 0x08u, NULL_PTR));   /* event memory restored */
    expect_no_development_errors();
}

static void test_bus_off_recovery(void)
{
    uint32 before;
    uint8  dtcStatus = 0u;

    start_ecu(TRUE);
    CanSim_TriggerBusOff(0u);
    DemoSim_Run(30u);
    before = DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS);
    DemoSim_Run(1000u);                                     /* recovery time 50 ms, then normal operation */
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) >= before + 80u);
    UT_CHECK(dtc_reported(DEM_DTC_CAN_BUS_OFF, 0x08u, &dtcStatus));
    UT_CHECK_EQ(dtcStatus & 0x01u, 0x00u);                  /* recovered */
}

static void test_network_release_and_wakeup(void)
{
    uint32 before;

    start_ecu(TRUE);
    UT_CHECK_EQ(CanSim_GetControllerMode(0u), CAN_CS_STARTED);

    /* The application releases the bus: ready sleep -> prepare bus sleep -> bus sleep. */
    UT_CHECK(DemoSim_SendDriverCommand(DRIVER_COMMAND_RELEASE_COM, 0u, FALSE));
    DemoSim_SetTorqueRequest(FALSE, 0, FALSE);
    DemoSim_SetBodyStatus(FALSE, 0u, 0);
    DemoSim_Run(2500u);                                     /* NM timeout 1 s + wait bus sleep 0.5 s */
    before = DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) + DemoSim_CanTxCount(CANIF_CANID_NM_OWN);
    DemoSim_Run(500u);
    UT_CHECK_EQ(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) + DemoSim_CanTxCount(CANIF_CANID_NM_OWN), before);
    UT_CHECK(CanSim_GetControllerMode(0u) != CAN_CS_STARTED);

    /* The application core asks for communication again. */
    UT_CHECK(DemoSim_SendDriverCommand(DRIVER_COMMAND_REQUEST_COM, 0u, FALSE));
    DemoSim_Run(500u);
    UT_CHECK_EQ(CanSim_GetControllerMode(0u), CAN_CS_STARTED);
    UT_CHECK(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) + DemoSim_CanTxCount(CANIF_CANID_NM_OWN) > before + 20u);
}

int main(void)
{
    UT_RUN(test_startup_and_cyclic_communication);
    UT_RUN(test_torque_request_through_e2e_chain);
    UT_RUN(test_torque_request_timeout);
    UT_RUN(test_uds_services);
    UT_RUN(test_dtc_lifecycle);
    UT_RUN(test_communication_control);
    UT_RUN(test_shared_memory_services);
    UT_RUN(test_ecu_reset_and_nonvolatile_data);
    UT_RUN(test_bus_off_recovery);
    UT_RUN(test_network_release_and_wakeup);
    return UT_RESULT();
}
