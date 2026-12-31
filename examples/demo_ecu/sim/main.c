/* Exploration build, replaced below. */
#include <stdio.h>
#include "DemoSim.h"
#include "Det.h"
#include "CanIf_Cfg.h"
#include "CddShm_Cfg.h"

static void dump_det(void)
{
    uint8 i;
    Det_LogEntryType e;
    printf("  det: dev=%u rt=%u\n", (unsigned)Det_GetCount(DET_KIND_DEVELOPMENT), (unsigned)Det_GetCount(DET_KIND_RUNTIME));
    for (i = 0u; i < Det_GetLogSize(); i++) {
        (void)Det_GetLogEntry(i, &e);
        printf("    module %u api 0x%02X error 0x%02X kind %d\n", e.ModuleId, e.ApiId, e.ErrorId, (int)e.Kind);
    }
}

int main(void)
{
    boolean started;
    VehicleStatus_T st;
    uint8 rsp[64];
    static const uint8 req[] = { 0x22u, 0xF1u, 0x90u };
    sint32 n;
    int i;

    DemoSim_PowerOn(TRUE);
    started = DemoSim_RunUntilStarted(3000u);
    printf("started: %d after %u ms\n", (int)started, (unsigned)DemoSim_Now());
    dump_det();
    DemoSim_SetBodyStatus(TRUE, 2u, 21);
    DemoSim_SetTorqueRequest(TRUE, 120, TRUE);
    DemoSim_Run(1500u);
    printf("t=%u: 0x100 x%u, 0x101 x%u, NM x%u, shm status x%u, shm body x%u\n", (unsigned)DemoSim_Now(),
           (unsigned)DemoSim_CanTxCount(CANIF_CANID_VEHICLE_DYNAMICS), (unsigned)DemoSim_CanTxCount(CANIF_CANID_WHEEL_SPEEDS),
           (unsigned)DemoSim_CanTxCount(CANIF_CANID_NM_OWN), (unsigned)DemoSim_ShmRxCount(CDDSHM_WIRE_ID_VEHICLE_STATUS),
           (unsigned)DemoSim_ShmRxCount(CDDSHM_WIRE_ID_BODY_STATUS));
    dump_det();
    if (DemoSim_GetVehicleStatus(&st)) {
        printf("status: t=%u speed=%u torque=%d limit=%u state=0x%02X enabled=%d samples=%u\n", (unsigned)st.Timestamp,
               st.VehicleSpeed, st.AppliedTorque, st.TorqueLimit, st.TorqueRequestState, (int)st.TorqueEnabled, st.Samples.Size);
    } else {
        printf("no valid status\n");
    }
    n = DemoSim_Uds(FALSE, req, 3u, rsp, sizeof(rsp), 1000u);
    printf("uds 22 F190 -> %d:", (int)n);
    for (i = 0; i < n; i++) { printf(" %02X", rsp[i]); }
    printf("\n");
    dump_det();
    return 0;
}
