/**
 * @file    main.c
 * @brief   Demo ECU on the simulation ports: a guided tour through the stack.
 *
 * The program starts the ECU, plays its CAN partner, a UDS tester and the
 * application core on the shared memory channel, and prints what happens on
 * every layer.  It returns 0 if every step behaved as expected.
 */
#include <stdio.h>
#include <string.h>

#include "DemoSim.h"
#include "DemoSim_Port.h"
#include "IoHwAb.h"
#include "Det.h"
#include "Os.h"
#include "Mcu_Hw_Sim.h"
#include "CanIf_Cfg.h"
#include "CddShm_Cfg.h"
#include "Dem_Cfg.h"

static int failures;

static void check(boolean ok, const char* what)
{
    (void)printf("    [%s] %s\n", ok ? " ok " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

static void print_bytes(const char* label, const uint8* data, uint32 length)
{
    uint32 i;

    (void)printf("    %s", label);
    for (i = 0u; i < length; i++) {
        (void)printf(" %02X", data[i]);
    }
    (void)printf("\n");
}

static void print_status(void)
{
    VehicleStatus_T status;

    if (DemoSim_GetVehicleStatus(&status)) {
        (void)printf("    VehicleStatus: t=%u ms, speed %u.%02u km/h, torque %d Nm (limit %u), "
               "E2E state 0x%02X, enabled %d, %u samples\n",
               (unsigned)status.Timestamp, status.VehicleSpeed / 100u, status.VehicleSpeed % 100u,
               status.AppliedTorque, status.TorqueLimit, status.TorqueRequestState, (int)status.TorqueEnabled,
               status.Samples.Size);
    } else {
        (void)printf("    VehicleStatus: none received or E2E check failed\n");
    }
}

static sint32 uds(const char* text, const uint8* request, uint16 length, uint8* response, uint16 size)
{
    sint32 n = DemoSim_Uds(FALSE, request, length, response, size, 2000u);

    (void)printf("    %s\n", text);
    print_bytes("  request :", request, length);
    if (n > 0) {
        print_bytes("  response:", response, (uint32)n);
    } else {
        (void)printf("      response: none\n");
    }
    return n;
}

int main(void)
{
    static const uint8 readVin[]      = { 0x22u, 0xF1u, 0x90u };
    static const uint8 extended[]     = { 0x10u, 0x03u };
    static const uint8 requestSeed[]  = { 0x27u, 0x01u };
    static const uint8 readDtcs[]     = { 0x19u, 0x02u, 0x08u };
    static const uint8 clearDtcs[]    = { 0x14u, 0xFFu, 0xFFu, 0xFFu };
    static const uint8 ecuReset[]     = { 0x11u, 0x01u };
    static const uint8 vin[17]        = { 'W', 'A', 'U', 'Z', 'Z', 'Z', '8', 'V', '0', 'J', 'A', '0', '0', '0', '0', '4', '2' };
    VehicleStatus_T status;
    uint8  response[64];
    uint8  request[24];
    uint8  frame[8];
    uint8  length = 0u;
    uint16 applied = 0u;
    uint8  returnCode = 0xFFu;
    sint32 n;
    uint32 waited;

    (void)printf("AUTOSAR Classic stack - demo ECU on the host simulation\n");
    (void)printf("=======================================================\n\n");

    (void)printf("1. Start-up (EcuM -> OS -> BswM: NvM_ReadAll, communication stack, RTE)\n");
    DemoSim_PowerOn(TRUE);
    IoHwAb_SetWheelSpeeds(5000u, 5020u);
    check(DemoSim_RunUntilStarted(1000u), "ECU reached RUN");
    (void)printf("    start-up took %u ms on blank data flash\n\n", (unsigned)DemoSim_Now());

    (void)printf("2. Cyclic communication on CAN (Com, CanNm) and to the application core (LdCom, shared memory)\n");
    DemoSim_SetBodyStatus(TRUE, 2u, 21);
    DemoSim_SetTorqueRequest(TRUE, 120, TRUE);
    DemoSim_Run(1000u);
    (void)printf("    after 1 s: 0x100 VehicleDynamics x%u, 0x101 WheelSpeeds x%u, NM x%u, VehicleStatus x%u, gateway x%u\n",
           (unsigned)DemoSim_CanTxCount(CANIF_CANID_VEHICLE_DYNAMICS), (unsigned)DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS),
           (unsigned)DemoSim_CanTxCount(CANIF_CANID_NM_OWN), (unsigned)DemoSim_ShmRxCount(CDDSHM_WIRE_ID_VEHICLE_STATUS),
           (unsigned)DemoSim_ShmRxCount(CDDSHM_WIRE_ID_BODY_STATUS));
    if (DemoSim_CanLastTx(CANIF_CANID_WHEEL_SPEEDS, frame, &length)) {
        print_bytes("WheelSpeeds frame (CRC16, counter | front, rear, quality):", frame, length);
    }
    check(DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS) > 80u, "E2E protected signal group is sent every 10 ms");
    (void)printf("\n");

    (void)printf("3. Transformer chains: TorqueRequest (Com -> E2EXf -> ComXf) in, VehicleStatus (SomeIpXf -> E2EXf -> LdCom) out\n");
    print_status();
    check(DemoSim_GetVehicleStatus(&status) && (status.AppliedTorque == 120), "requested torque is applied");
    DemoSim_SetTorqueRequest(TRUE, 500, TRUE);
    DemoSim_Run(200u);
    print_status();
    check(DemoSim_GetVehicleStatus(&status) && (status.AppliedTorque == 300), "torque is limited to the calibration value");
    (void)printf("\n");

    (void)printf("4. E2E error handling: eight corrupted TorqueRequest frames\n");
    DemoSim_CorruptTorqueRequests(8u);
    DemoSim_Run(200u);
    print_status();
    check(DemoSim_GetVehicleStatus(&status) && (status.AppliedTorque == 0), "function inhibited (Dem event -> FiM)");
    n = uds("ReadDTCInformation, confirmed DTCs", readDtcs, 3u, response, sizeof(response));
    check((n >= 7) && (response[3] == 0xC1u) && (response[4] == 0x00u) && (response[5] == 0x83u), "DTC 0xC10083 stored");
    DemoSim_Run(600u);
    print_status();
    check(DemoSim_GetVehicleStatus(&status) && (status.AppliedTorque == 300), "function released after recovery");
    (void)printf("\n");

    (void)printf("5. Diagnostics over ISO-TP (CanTp, Dcm) with security access and a non-volatile write\n");
    n = uds("ReadDataByIdentifier 0xF190 (VIN, segmented response)", readVin, 3u, response, sizeof(response));
    check(n == 20, "VIN read");
    (void)uds("DiagnosticSessionControl extended", extended, 2u, response, sizeof(response));
    n = uds("SecurityAccess requestSeed", requestSeed, 2u, response, sizeof(response));
    if (n == 6) {
        request[0] = 0x27u;
        request[1] = 0x02u;
        DemoSim_ComputeKey(&response[2], &request[2]);
        n = uds("SecurityAccess sendKey", request, 6u, response, sizeof(response));
        check((n == 2) && (response[0] == 0x67u), "ECU unlocked");
    }
    request[0] = 0x2Eu;
    request[1] = 0xF1u;
    request[2] = 0x90u;
    (void)memcpy(&request[3], vin, sizeof(vin));
    n = uds("WriteDataByIdentifier 0xF190 (segmented request, answered when the NvM is done)", request, 20u,
            response, sizeof(response));
    check((n == 3) && (response[0] == 0x6Eu), "VIN written");
    n = uds("ClearDiagnosticInformation", clearDtcs, 4u, response, sizeof(response));
    check((n == 1) && (response[0] == 0x54u), "event memory cleared");
    (void)printf("\n");

    (void)printf("6. Client/server over SOME/IP on the shared memory channel\n");
    check(DemoSim_CallSetTorqueLimit(180u, &applied, &returnCode) && (returnCode == 0u) && (applied == 180u),
          "CalibrationService.SetTorqueLimit(180) -> E_OK");
    check(DemoSim_CallSetTorqueLimit(5000u, &applied, &returnCode) && (returnCode == 0x20u),
          "SetTorqueLimit(5000) -> application error E_OUT_OF_RANGE (return code 0x20)");
    DemoSim_Run(200u);
    print_status();
    (void)printf("\n");

    (void)printf("7. ECU reset (UDS 0x11): Dem_Shutdown, NvM_WriteAll, EcuM shutdown, Mcu reset\n");
    n = uds("ECUReset hardReset", ecuReset, 2u, response, sizeof(response));
    check((n == 2) && (response[0] == 0x51u), "positive response before the reset");
    for (waited = 0u; (waited < 3000u) && (Os_IsShutdown() == FALSE); waited++) {
        DemoSim_Run(1u);
    }
    check((Os_IsShutdown() == TRUE) && (McuSim_GetResetRequests() == 1u), "ECU went down and requested the reset");
    (void)printf("    shutdown took %u ms\n\n", (unsigned)waited);

    (void)printf("8. Next power cycle on the same data flash\n");
    DemoSim_PowerOn(FALSE);
    check(DemoSim_RunUntilStarted(1000u), "ECU reached RUN");
    DemoSim_SetBodyStatus(TRUE, 2u, 21);
    DemoSim_SetTorqueRequest(TRUE, 300, TRUE);
    DemoSim_Run(700u);
    n = uds("ReadDataByIdentifier 0xF190", readVin, 3u, response, sizeof(response));
    check((n == 20) && (memcmp(&response[3], vin, sizeof(vin)) == 0), "VIN survived the reset");
    print_status();
    check(DemoSim_GetVehicleStatus(&status) && (status.TorqueLimit == 180u), "calibration survived the reset");
    (void)printf("\n");

    (void)printf("Development errors reported to the Det: %u, missed OS ticks: %u\n",
           (unsigned)Det_GetCount(DET_KIND_DEVELOPMENT), (unsigned)DemoSim_Port_TickOverruns());
    if ((Det_GetCount(DET_KIND_DEVELOPMENT) != 0u) || (DemoSim_Port_TickOverruns() != 0u)) {
        failures++;
    }
    (void)printf("%s\n", (failures == 0) ? "All steps passed." : "Some steps FAILED.");
    return (failures == 0) ? 0 : 1;
}
