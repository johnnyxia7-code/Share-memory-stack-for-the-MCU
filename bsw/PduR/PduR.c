/**
 * @file    PduR.c
 * @brief   PDU Router implementation.
 *
 * All module specific entry points at the end of this file are thin wrappers
 * around the generic routing functions, which work on the tables of the
 * post-build configuration only.  The PduR therefore has no compile-time
 * dependency on any of its neighbours.
 */
#include <string.h>

#include "PduR.h"
#include "PduR_Cfg.h"
#include "PduR_Com.h"
#include "PduR_LdCom.h"
#include "PduR_Dcm.h"
#include "PduR_CanIf.h"
#include "PduR_CanTp.h"
#include "PduR_CddShm.h"
#include "SchM_PduR.h"
#include "Det.h"

#if (PDUR_DEV_ERROR_DETECT == STD_ON)
#define PDUR_DET_REPORT(api, err)   (void)Det_ReportError(PDUR_MODULE_ID, 0u, (api), (err))
#else
#define PDUR_DET_REPORT(api, err)
#endif

#define PDUR_ARRAY_SIZE(n)          (((n) > 0u) ? (n) : 1u)

typedef struct {
    uint8   head;       /* index of the oldest entry          */
    uint8   count;      /* number of stored entries           */
    boolean busy;       /* a transmission awaits confirmation */
    boolean valid;      /* last-is-best buffer holds data     */
} PduR_QueueRamType;

static const PduR_PBConfigType* PduR_ConfigPtr;
static PduR_StateType           PduR_State = PDUR_UNINIT;
static boolean                  PduR_GroupEnabled[PDUR_ARRAY_SIZE(PDUR_MAX_ROUTING_PATH_GROUPS)];
static uint8                    PduR_TxPending[PDUR_ARRAY_SIZE(PDUR_MAX_ROUTING_PATHS)];
static boolean                  PduR_TxAnyOk[PDUR_ARRAY_SIZE(PDUR_MAX_ROUTING_PATHS)];
static PduR_QueueRamType        PduR_QueueRam[PDUR_ARRAY_SIZE(PDUR_MAX_QUEUES)];

/* ------------------------------------------------------------------------- */
/* Lookup helpers                                                             */
/* ------------------------------------------------------------------------- */

static const PduR_ModuleApiType* PduR_Api(uint8 module)
{
    return PduR_ConfigPtr->modules[module].api;
}

/* Routing path whose source is PDU `id` of `module`; NULL_PTR if there is none. */
static const PduR_RoutingPathType* PduR_SrcPath(uint8 module, PduIdType id, uint16* pathIdxPtr)
{
    const PduR_RoutingPathType* retVal;
    const PduR_ModuleCfgType* mod = &PduR_ConfigPtr->modules[module];

    if ((mod->srcPathTable == NULL_PTR) || (id >= mod->numSrcPdus)) {
        retVal = NULL_PTR;
    } else {
        uint16 pathIdx;

        pathIdx = mod->srcPathTable[id];
        if ((pathIdx == PDUR_NO_ROUTING_PATH) || (pathIdx >= PduR_ConfigPtr->numPaths)) {
            retVal = NULL_PTR;
        } else {
            if (pathIdxPtr != NULL_PTR) {
                *pathIdxPtr = pathIdx;
            }
            retVal = &PduR_ConfigPtr->paths[pathIdx];
        }
    }

    return retVal;
}

/* Destination addressed by confirmation handle `id` of lower-layer `module`. */
static const PduR_DestPduType* PduR_DestByRef(uint8 module, PduIdType id,
                                              const PduR_RoutingPathType** pathPtr, uint16* pathIdxPtr)
{
    const PduR_DestPduType* retVal;
    const PduR_ModuleCfgType*   mod = &PduR_ConfigPtr->modules[module];
    const PduR_DestRefType*     ref;
    const PduR_RoutingPathType* path;

    if ((mod->destRefTable == NULL_PTR) || (id >= mod->numDestPdus)) {
        retVal = NULL_PTR;
    } else {
        ref = &mod->destRefTable[id];
        if (ref->pathIdx >= PduR_ConfigPtr->numPaths) {
            retVal = NULL_PTR;
        } else {
            path = &PduR_ConfigPtr->paths[ref->pathIdx];
            if (ref->destIdx >= path->numDests) {
                retVal = NULL_PTR;
            } else {
                *pathPtr = path;
                if (pathIdxPtr != NULL_PTR) {
                    *pathIdxPtr = ref->pathIdx;
                }
                retVal = &path->dests[ref->destIdx];
            }
        }
    }

    return retVal;
}

static boolean PduR_DestEnabled(const PduR_DestPduType* dest)
{
    boolean retVal;

    if (dest->routingPathGroup == PDUR_NO_ROUTING_PATH_GROUP) {
        retVal = TRUE;
    } else if (dest->routingPathGroup >= PduR_ConfigPtr->numGroups) {
        retVal = FALSE;
    } else {
        retVal = PduR_GroupEnabled[dest->routingPathGroup];
    }

    return retVal;
}

/* Common entry checks; reports to the Det and returns FALSE if the call must be ignored. */
static boolean PduR_CheckCall(uint8 module, uint8 apiId)
{
    boolean retVal;

    if (PduR_State != PDUR_ONLINE) {
        PDUR_DET_REPORT(apiId, PDUR_E_UNINIT);
        retVal = FALSE;
    } else if (PduR_Api(module) == NULL_PTR) {
        PDUR_DET_REPORT(apiId, PDUR_E_PDU_ID_INVALID);
        retVal = FALSE;
    } else {
        (void)apiId;
        retVal = TRUE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Gateway FIFO                                                               */
/* ------------------------------------------------------------------------- */

static void PduR_QueueFlush(PduR_QueueRamType* ram)
{
    ram->head  = 0u;
    ram->count = 0u;
}

/* Appends a copy of the PDU; the caller holds the exclusive area. */
static boolean PduR_QueuePush(const PduR_QueueCfgType* cfg, PduR_QueueRamType* ram, const PduInfoType* info)
{
    boolean retVal;

    if ((ram->count >= cfg->depth) || (info->SduLength > cfg->maxLength)) {
        retVal = FALSE;
    } else {
        uint8 slot;

        slot = (uint8)((ram->head + ram->count) % cfg->depth);
        if (info->SduLength > 0u) {
            (void)memcpy(&cfg->storage[(uint32)slot * cfg->maxLength], info->SduDataPtr, info->SduLength);
        }
        cfg->lengths[slot] = info->SduLength;
        ram->count++;
        retVal = TRUE;
    }

    return retVal;
}

/* Describes the oldest entry without removing it. */
static void PduR_QueueFront(const PduR_QueueCfgType* cfg, const PduR_QueueRamType* ram, PduInfoType* info)
{
    info->SduDataPtr  = &cfg->storage[(uint32)ram->head * cfg->maxLength];
    info->MetaDataPtr = NULL_PTR;
    info->SduLength   = cfg->lengths[ram->head];
}

static void PduR_QueuePop(const PduR_QueueCfgType* cfg, PduR_QueueRamType* ram)
{
    if (ram->count > 0u) {
        ram->head = (uint8)((ram->head + 1u) % cfg->depth);
        ram->count--;
    }
}

/* Forwards a received interface PDU to a lower-layer destination (gateway). */
static void PduR_GatewayIf(const PduR_DestPduType* dest, const PduInfoType* info)
{
    const PduR_ModuleApiType* api = PduR_Api(dest->destModule);
    const PduR_QueueCfgType*  cfg;
    PduR_QueueRamType*        ram;
    boolean                   sendNow = FALSE;
    boolean                   lost    = FALSE;

    if ((api == NULL_PTR) || (api->Transmit == NULL_PTR)) {
        /* nothing to do */
    } else if ((dest->queueIdx == PDUR_NO_QUEUE) || (dest->queueIdx >= PduR_ConfigPtr->numQueues)) {
        (void)api->Transmit(dest->destPduId, info);
    } else {
        cfg = &PduR_ConfigPtr->queues[dest->queueIdx];
        ram = &PduR_QueueRam[dest->queueIdx];

        SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
        if (dest->dataProvision == PDUR_TRIGGERTRANSMIT) {
            /* The lower layer fetches the data later: always buffer it. */
            if (cfg->depth == 1u) {
                PduR_QueueFlush(ram);                       /* last-is-best */
            }
            if (PduR_QueuePush(cfg, ram, info) == FALSE) {
                PduR_QueueFlush(ram);
                lost = TRUE;
                (void)PduR_QueuePush(cfg, ram, info);
            }
            ram->valid = (boolean)(ram->count > 0u);
            if (ram->busy == FALSE) {
                ram->busy = TRUE;
                sendNow   = TRUE;
            }
        } else if (ram->busy == FALSE) {
            ram->busy = TRUE;
            sendNow   = TRUE;
        } else if (PduR_QueuePush(cfg, ram, info) == FALSE) {
            /* FIFO overrun (SWS_PduR_00255): drop the backlog and handle the newest
             * instance as with an empty FIFO, i.e. transmit it.  This is also what
             * gets the path going again when a confirmation never arrived (bus-off,
             * stopped controller): it does not stay blocked for good.            */
            PduR_QueueFlush(ram);
            lost    = TRUE;
            sendNow = TRUE;
        } else {
            /* queued */
        }
        SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();

        if (lost == TRUE) {
            (void)Det_ReportRuntimeError(PDUR_MODULE_ID, 0u, PDUR_SID_RX_INDICATION, PDUR_E_PDU_INSTANCES_LOST);
        }
        if (sendNow == TRUE) {
            if (api->Transmit(dest->destPduId, info) != E_OK) {
                SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                ram->busy = FALSE;
                SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
            } else if (dest->txConfirmation == FALSE) {
                /* Nobody will release the destination: treat it as immediately free. */
                SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                ram->busy = FALSE;
                SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
            } else {
                /* wait for the confirmation */
            }
        }
    }
}

/* A queued gateway destination confirmed: send the next instance, if any. */
static void PduR_GatewayConfirmed(const PduR_DestPduType* dest)
{
    const PduR_ModuleApiType* api = PduR_Api(dest->destModule);
    PduInfoType               next;
    boolean                   more = TRUE;

    if ((dest->queueIdx == PDUR_NO_QUEUE) || (dest->queueIdx >= PduR_ConfigPtr->numQueues)) {
        /* nothing to do */
    } else {
        const PduR_QueueCfgType* cfg;
        PduR_QueueRamType* ram;

        cfg = &PduR_ConfigPtr->queues[dest->queueIdx];
        ram = &PduR_QueueRam[dest->queueIdx];

        while (more == TRUE) {
            more = FALSE;
            SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
            if ((ram->count == 0u) || ((dest->dataProvision == PDUR_TRIGGERTRANSMIT) && (cfg->depth == 1u))) {
                ram->busy = FALSE;
                SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
            } else {
                Std_ReturnType sent;

                PduR_QueueFront(cfg, ram, &next);
                if (dest->dataProvision == PDUR_DIRECT) {
                    PduR_QueuePop(cfg, ram);    /* the lower layer copies during Transmit */
                }
                /* The exclusive area is kept until the lower layer has taken its
                 * copy: a reception in between could otherwise reuse the entry.  */
                sent = api->Transmit(dest->destPduId, &next);
                if ((sent != E_OK) && (dest->dataProvision == PDUR_TRIGGERTRANSMIT)) {
                    PduR_QueuePop(cfg, ram);
                }
                SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
                if (sent != E_OK) {
                    /* The instance is lost; try the following one. */
                    (void)Det_ReportRuntimeError(PDUR_MODULE_ID, 0u, PDUR_SID_TX_CONFIRMATION,
                                                 PDUR_E_PDU_INSTANCES_LOST);
                    more = TRUE;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Generic routing functions                                                  */
/* ------------------------------------------------------------------------- */

/* TRUE if a transmit request can be forwarded to this destination right now. */
static boolean PduR_TxDestUsable(const PduR_DestPduType* dest)
{
    const PduR_ModuleApiType* api = PduR_Api(dest->destModule);

    return (boolean)((api != NULL_PTR) && (api->Transmit != NULL_PTR) && (PduR_DestEnabled(dest) == TRUE));
}

static Std_ReturnType PduR_RouteTransmit(uint8 srcModule, PduIdType id, const PduInfoType* info)
{
    Std_ReturnType retVal;
    const PduR_RoutingPathType* path;
    Std_ReturnType              result     = E_NOT_OK;
    uint16                      pathIdx    = 0u;
    uint8                       expected   = 0u;
    boolean                     multicast;
    boolean                     confirmNow = FALSE;
    uint8                       i;

    if (PduR_CheckCall(srcModule, PDUR_SID_TRANSMIT) == FALSE) {
        retVal = E_NOT_OK;
    } else if (info == NULL_PTR) {
        PDUR_DET_REPORT(PDUR_SID_TRANSMIT, PDUR_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        path = PduR_SrcPath(srcModule, id, &pathIdx);
        if (path == NULL_PTR) {
            PDUR_DET_REPORT(PDUR_SID_TRANSMIT, PDUR_E_PDU_ID_INVALID);
            retVal = E_NOT_OK;
        } else {
            multicast = (boolean)(path->numDests > 1u);
            if (multicast == TRUE) {
                /* Multicast: the confirmation is forwarded once, after the last one arrived
                 * (SWS_PduR_00589).  Count the expected confirmations up front because a
                 * lower layer may confirm from within its Transmit function.              */
                for (i = 0u; i < path->numDests; i++) {
                    if (PduR_TxDestUsable(&path->dests[i]) && (path->dests[i].txConfirmation == TRUE)) {
                        expected++;
                    }
                }
                SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                PduR_TxPending[pathIdx] = expected;
                PduR_TxAnyOk[pathIdx]   = FALSE;
                SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
            }

            for (i = 0u; i < path->numDests; i++) {
                const PduR_DestPduType* dest = &path->dests[i];

                if (PduR_TxDestUsable(dest) == FALSE) {
                    continue;
                }
                if (PduR_Api(dest->destModule)->Transmit(dest->destPduId, info) == E_OK) {
                    result = E_OK;                              /* SWS_PduR_00218 */
                } else if ((multicast == TRUE) && (dest->txConfirmation == TRUE)) {
                    /* This destination will never confirm. */
                    SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                    if (PduR_TxPending[pathIdx] > 0u) {
                        PduR_TxPending[pathIdx]--;
                    }
                    if ((PduR_TxPending[pathIdx] == 0u) && (PduR_TxAnyOk[pathIdx] == TRUE)) {
                        confirmNow = TRUE;                      /* the others confirmed already */
                    }
                    SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
                } else {
                    /* single destination or no confirmation expected */
                }
            }

            if (confirmNow == TRUE) {
                const PduR_ModuleApiType* src = PduR_Api(srcModule);

                if (src->TxConfirmation != NULL_PTR) {
                    src->TxConfirmation(path->srcConfPduId, E_OK);
                }
            }
            retVal = result;
        }
    }

    return retVal;
}

static Std_ReturnType PduR_RouteCancelTransmit(uint8 srcModule, PduIdType id)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const PduR_RoutingPathType* path;

    if (PduR_CheckCall(srcModule, PDUR_SID_CANCEL_TRANSMIT) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        path = PduR_SrcPath(srcModule, id, NULL_PTR);
        if (path == NULL_PTR) {
            PDUR_DET_REPORT(PDUR_SID_CANCEL_TRANSMIT, PDUR_E_PDU_ID_INVALID);
            retVal = E_NOT_OK;
        } else {
            Std_ReturnType result = E_NOT_OK;
            uint8 i;

            /* E_OK only if every destination accepted the cancellation (SWS_PduR_00701). */
            for (i = 0u; (retDone == FALSE) && (i < path->numDests); i++) {
                const PduR_ModuleApiType* api = PduR_Api(path->dests[i].destModule);

                if ((api == NULL_PTR) || (api->CancelTransmit == NULL_PTR)) {
                    retVal = E_NOT_OK;
                    retDone = TRUE;
                } else {
                    result = api->CancelTransmit(path->dests[i].destPduId);
                    if (result != E_OK) {
                        retVal = E_NOT_OK;
                        retDone = TRUE;
                    }
                }
            }
            if (retDone == FALSE) {
                retVal = result;
            }
        }
    }

    return retVal;
}

static Std_ReturnType PduR_RouteCancelReceive(uint8 upModule, PduIdType rxId)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;

    if (PduR_CheckCall(upModule, PDUR_SID_CANCEL_RECEIVE) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        uint16 p;

        /* Rarely used: search the reception path that ends at this upper-layer PDU. */
        for (p = 0u; (retDone == FALSE) && (p < PduR_ConfigPtr->numPaths); p++) {
            const PduR_RoutingPathType* path = &PduR_ConfigPtr->paths[p];
            const PduR_ModuleApiType*   src  = PduR_Api(path->srcModule);

            if ((path->numDests == 1u) && (path->dests[0].destModule == upModule) &&
                (path->dests[0].destPduId == rxId) && (src != NULL_PTR) && (src->CancelReceive != NULL_PTR)) {
                retVal = src->CancelReceive(path->srcConfPduId);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            PDUR_DET_REPORT(PDUR_SID_CANCEL_RECEIVE, PDUR_E_PDU_ID_INVALID);
            retVal = E_NOT_OK;
        }
    }

    return retVal;
}

static void PduR_RouteRxIndication(uint8 srcModule, PduIdType id, const PduInfoType* info)
{
    const PduR_RoutingPathType* path;
    uint8                       i;

    if (PduR_CheckCall(srcModule, PDUR_SID_RX_INDICATION) == FALSE) {
        /* nothing to do */
    } else if (info == NULL_PTR) {
        PDUR_DET_REPORT(PDUR_SID_RX_INDICATION, PDUR_E_PARAM_POINTER);
    } else {
        path = PduR_SrcPath(srcModule, id, NULL_PTR);
        if (path == NULL_PTR) {
            PDUR_DET_REPORT(PDUR_SID_RX_INDICATION, PDUR_E_PDU_ID_INVALID);
        } else {
            for (i = 0u; i < path->numDests; i++) {
                const PduR_DestPduType*   dest = &path->dests[i];
                const PduR_ModuleApiType* api  = PduR_Api(dest->destModule);

                if ((api == NULL_PTR) || (PduR_DestEnabled(dest) == FALSE)) {
                    continue;
                }
                if (api->RxIndication != NULL_PTR) {
                    api->RxIndication(dest->destPduId, info);       /* reception by an upper layer */
                } else {
                    PduR_GatewayIf(dest, info);                     /* gateway to another bus      */
                }
            }
        }
    }
}

static void PduR_RouteTxConfirmation(uint8 loModule, PduIdType id, Std_ReturnType result)
{
    const PduR_RoutingPathType* path    = NULL_PTR;
    uint16                      pathIdx = 0u;
    boolean                     forward  = TRUE;

    if (PduR_CheckCall(loModule, PDUR_SID_TX_CONFIRMATION) == FALSE) {
        /* nothing to do */
    } else {
        const PduR_DestPduType* dest;

        dest = PduR_DestByRef(loModule, id, &path, &pathIdx);
        if (dest == NULL_PTR) {
            PDUR_DET_REPORT(PDUR_SID_TX_CONFIRMATION, PDUR_E_PDU_ID_INVALID);
        } else {
            const PduR_ModuleApiType* src;

            src = PduR_Api(path->srcModule);
            if ((src == NULL_PTR) || (src->TxConfirmation == NULL_PTR)) {
                PduR_GatewayConfirmed(dest);                        /* source is a lower layer */
            } else {
                Std_ReturnType upResult = result;

                if (path->numDests > 1u) {
                    /* SWS_PduR_00589: confirm once, E_OK if at least one destination succeeded. */
                    SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                    if (result == E_OK) {
                        PduR_TxAnyOk[pathIdx] = TRUE;
                    }
                    if (PduR_TxPending[pathIdx] > 0u) {
                        PduR_TxPending[pathIdx]--;
                    }
                    forward  = (boolean)(PduR_TxPending[pathIdx] == 0u);
                    upResult = (PduR_TxAnyOk[pathIdx] == TRUE) ? (Std_ReturnType)E_OK : (Std_ReturnType)E_NOT_OK;
                    SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
                }
                if (forward == TRUE) {
                    src->TxConfirmation(path->srcConfPduId, upResult);
                }
            }
        }
    }
}

static Std_ReturnType PduR_RouteTriggerTransmit(uint8 loModule, PduIdType id, PduInfoType* info)
{
    Std_ReturnType retVal;
    const PduR_RoutingPathType* path = NULL_PTR;
    const PduR_DestPduType*     dest;
    const PduR_ModuleApiType*   src;
    const PduR_QueueCfgType*    cfg;
    PduR_QueueRamType*          ram;
    PduInfoType                 front;
    Std_ReturnType              result = E_NOT_OK;

    if (PduR_CheckCall(loModule, PDUR_SID_TRIGGER_TRANSMIT) == FALSE) {
        retVal = E_NOT_OK;
    } else if ((info == NULL_PTR) || (info->SduDataPtr == NULL_PTR)) {
        PDUR_DET_REPORT(PDUR_SID_TRIGGER_TRANSMIT, PDUR_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dest = PduR_DestByRef(loModule, id, &path, NULL_PTR);
        if (dest == NULL_PTR) {
            PDUR_DET_REPORT(PDUR_SID_TRIGGER_TRANSMIT, PDUR_E_PDU_ID_INVALID);
            retVal = E_NOT_OK;
        } else {
            src = PduR_Api(path->srcModule);
            if ((src != NULL_PTR) && (src->TriggerTransmit != NULL_PTR)) {
                retVal = src->TriggerTransmit(path->srcConfPduId, info);
            } else {
                /* Gateway destination: serve the request from the buffer. */
                if ((dest->queueIdx == PDUR_NO_QUEUE) || (dest->queueIdx >= PduR_ConfigPtr->numQueues)) {
                    retVal = E_NOT_OK;
                } else {
                    cfg = &PduR_ConfigPtr->queues[dest->queueIdx];
                    ram = &PduR_QueueRam[dest->queueIdx];

                    SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                    if ((ram->count > 0u) && (ram->valid == TRUE)) {
                        PduR_QueueFront(cfg, ram, &front);
                        if (front.SduLength <= info->SduLength) {
                            if (front.SduLength > 0u) {
                                (void)memcpy(info->SduDataPtr, front.SduDataPtr, front.SduLength);
                            }
                            info->SduLength = front.SduLength;
                            result          = E_OK;
                            if (cfg->depth > 1u) {
                                PduR_QueuePop(cfg, ram);    /* FIFO: consumed; depth 1 keeps the last value */
                            }
                        }
                    }
                    SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
                    retVal = result;
                }
            }
        }
    }

    return retVal;
}

/* Single upper-layer destination of a transport protocol reception path. */
static const PduR_ModuleApiType* PduR_TpRxDest(uint8 loModule, PduIdType id, uint8 apiId, PduIdType* upIdPtr)
{
    const PduR_ModuleApiType* retVal;
    const PduR_RoutingPathType* path;
    const PduR_ModuleApiType*   api;

    if (PduR_CheckCall(loModule, apiId) == FALSE) {
        retVal = NULL_PTR;
    } else {
        path = PduR_SrcPath(loModule, id, NULL_PTR);
        if ((path == NULL_PTR) || (path->numDests != 1u)) {
            PDUR_DET_REPORT(apiId, PDUR_E_PDU_ID_INVALID);
            retVal = NULL_PTR;
        } else if (PduR_DestEnabled(&path->dests[0]) == FALSE) {
            retVal = NULL_PTR;
        } else {
            api = PduR_Api(path->dests[0].destModule);
            if ((api == NULL_PTR) || (api->StartOfReception == NULL_PTR) || (api->CopyRxData == NULL_PTR) ||
                (api->TpRxIndication == NULL_PTR)) {
                /* Transport protocol gateways are not supported. */
                retVal = NULL_PTR;
            } else {
                *upIdPtr = path->dests[0].destPduId;
                retVal = api;
            }
        }
    }

    return retVal;
}

static BufReq_ReturnType PduR_RouteStartOfReception(uint8 loModule, PduIdType id, const PduInfoType* info,
                                                    PduLengthType TpSduLength, PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    PduIdType                 upId = 0u;
    const PduR_ModuleApiType* api  = PduR_TpRxDest(loModule, id, PDUR_SID_START_OF_RECEPTION, &upId);

    if (api == NULL_PTR) {
        retVal = BUFREQ_E_NOT_OK;
    } else if (bufferSizePtr == NULL_PTR) {
        PDUR_DET_REPORT(PDUR_SID_START_OF_RECEPTION, PDUR_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else {
        retVal = api->StartOfReception(upId, info, TpSduLength, bufferSizePtr);
    }

    return retVal;
}

static BufReq_ReturnType PduR_RouteCopyRxData(uint8 loModule, PduIdType id, const PduInfoType* info,
                                              PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    PduIdType                 upId = 0u;
    const PduR_ModuleApiType* api  = PduR_TpRxDest(loModule, id, PDUR_SID_COPY_RX_DATA, &upId);

    if (api == NULL_PTR) {
        retVal = BUFREQ_E_NOT_OK;
    } else if ((info == NULL_PTR) || (bufferSizePtr == NULL_PTR)) {
        PDUR_DET_REPORT(PDUR_SID_COPY_RX_DATA, PDUR_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else {
        retVal = api->CopyRxData(upId, info, bufferSizePtr);
    }

    return retVal;
}

static void PduR_RouteTpRxIndication(uint8 loModule, PduIdType id, Std_ReturnType result)
{
    PduIdType                 upId = 0u;
    const PduR_ModuleApiType* api  = PduR_TpRxDest(loModule, id, PDUR_SID_TP_RX_INDICATION, &upId);

    if (api != NULL_PTR) {
        api->TpRxIndication(upId, result);
    }
}

/* Upper-layer source of a transport protocol transmission path. */
static const PduR_ModuleApiType* PduR_TpTxSource(uint8 loModule, PduIdType id, uint8 apiId, PduIdType* upIdPtr)
{
    const PduR_ModuleApiType* retVal;
    const PduR_RoutingPathType* path = NULL_PTR;
    const PduR_ModuleApiType*   api;

    if (PduR_CheckCall(loModule, apiId) == FALSE) {
        retVal = NULL_PTR;
    } else if (PduR_DestByRef(loModule, id, &path, NULL_PTR) == NULL_PTR) {
        PDUR_DET_REPORT(apiId, PDUR_E_PDU_ID_INVALID);
        retVal = NULL_PTR;
    } else {
        api = PduR_Api(path->srcModule);
        if ((api == NULL_PTR) || (api->CopyTxData == NULL_PTR) || (api->TpTxConfirmation == NULL_PTR)) {
            retVal = NULL_PTR;
        } else {
            *upIdPtr = path->srcConfPduId;
            retVal = api;
        }
    }

    return retVal;
}

static BufReq_ReturnType PduR_RouteCopyTxData(uint8 loModule, PduIdType id, const PduInfoType* info,
                                              const RetryInfoType* retry, PduLengthType* availableDataPtr)
{
    BufReq_ReturnType retVal;
    PduIdType                 upId = 0u;
    const PduR_ModuleApiType* api  = PduR_TpTxSource(loModule, id, PDUR_SID_COPY_TX_DATA, &upId);

    if (api == NULL_PTR) {
        retVal = BUFREQ_E_NOT_OK;
    } else if ((info == NULL_PTR) || (availableDataPtr == NULL_PTR)) {
        PDUR_DET_REPORT(PDUR_SID_COPY_TX_DATA, PDUR_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else {
        retVal = api->CopyTxData(upId, info, retry, availableDataPtr);
    }

    return retVal;
}

static void PduR_RouteTpTxConfirmation(uint8 loModule, PduIdType id, Std_ReturnType result)
{
    PduIdType                 upId = 0u;
    const PduR_ModuleApiType* api  = PduR_TpTxSource(loModule, id, PDUR_SID_TP_TX_CONFIRMATION, &upId);

    if (api != NULL_PTR) {
        api->TpTxConfirmation(upId, result);
    }
}

/* ------------------------------------------------------------------------- */
/* Control API                                                                */
/* ------------------------------------------------------------------------- */

void PduR_Init(const PduR_PBConfigType* ConfigPtr)
{
    PduR_State = PDUR_UNINIT;
    if ((ConfigPtr == NULL_PTR) ||
        (ConfigPtr->numPaths > PDUR_MAX_ROUTING_PATHS) ||
        (ConfigPtr->numGroups > PDUR_MAX_ROUTING_PATH_GROUPS) ||
        (ConfigPtr->numQueues > PDUR_MAX_QUEUES) ||
        ((ConfigPtr->numPaths > 0u) && (ConfigPtr->paths == NULL_PTR)) ||
        ((ConfigPtr->numQueues > 0u) && (ConfigPtr->queues == NULL_PTR))) {
        PDUR_DET_REPORT(PDUR_SID_INIT, PDUR_E_INIT_FAILED);
    } else {
        uint16 i;

        PduR_ConfigPtr = ConfigPtr;

        for (i = 0u; i < PDUR_ARRAY_SIZE(PDUR_MAX_ROUTING_PATH_GROUPS); i++) {
            PduR_GroupEnabled[i] = (boolean)((i < ConfigPtr->numGroups) &&
                                             ((ConfigPtr->groupEnabledAtInit == NULL_PTR) ||
                                              (ConfigPtr->groupEnabledAtInit[i] == TRUE)));
        }
        for (i = 0u; i < PDUR_ARRAY_SIZE(PDUR_MAX_ROUTING_PATHS); i++) {
            PduR_TxPending[i] = 0u;
            PduR_TxAnyOk[i]   = FALSE;
        }
        for (i = 0u; i < PDUR_ARRAY_SIZE(PDUR_MAX_QUEUES); i++) {
            PduR_QueueRam[i].head  = 0u;
            PduR_QueueRam[i].count = 0u;
            PduR_QueueRam[i].busy  = FALSE;
            PduR_QueueRam[i].valid = FALSE;
        }
        PduR_State = PDUR_ONLINE;
    }
}

void PduR_GetVersionInfo(Std_VersionInfoType* versionInfo)
{
    if (versionInfo == NULL_PTR) {
        PDUR_DET_REPORT(PDUR_SID_GET_VERSION_INFO, PDUR_E_PARAM_POINTER);
    } else {
        versionInfo->vendorID         = PDUR_VENDOR_ID;
        versionInfo->moduleID         = PDUR_MODULE_ID;
        versionInfo->sw_major_version = PDUR_SW_MAJOR_VERSION;
        versionInfo->sw_minor_version = PDUR_SW_MINOR_VERSION;
        versionInfo->sw_patch_version = PDUR_SW_PATCH_VERSION;
    }
}

PduR_PBConfigIdType PduR_GetConfigurationId(void)
{
    PduR_PBConfigIdType retVal;

    if (PduR_State != PDUR_ONLINE) {
        PDUR_DET_REPORT(PDUR_SID_GET_CONFIGURATION_ID, PDUR_E_UNINIT);
        retVal = 0u;
    } else {
        retVal = PduR_ConfigPtr->configId;
    }

    return retVal;
}

void PduR_EnableRouting(PduR_RoutingPathGroupIdType id)
{
    if (PduR_State != PDUR_ONLINE) {
        PDUR_DET_REPORT(PDUR_SID_ENABLE_ROUTING, PDUR_E_UNINIT);
    } else if (id >= PduR_ConfigPtr->numGroups) {
        PDUR_DET_REPORT(PDUR_SID_ENABLE_ROUTING, PDUR_E_ROUTING_PATH_GROUP_ID_INVALID);
    } else {
        PduR_GroupEnabled[id] = TRUE;
    }
}

void PduR_DisableRouting(PduR_RoutingPathGroupIdType id, boolean initialize)
{
    uint16 p;
    uint8  d;

    if (PduR_State != PDUR_ONLINE) {
        PDUR_DET_REPORT(PDUR_SID_DISABLE_ROUTING, PDUR_E_UNINIT);
    } else if (id >= PduR_ConfigPtr->numGroups) {
        PDUR_DET_REPORT(PDUR_SID_DISABLE_ROUTING, PDUR_E_ROUTING_PATH_GROUP_ID_INVALID);
    } else {
        PduR_GroupEnabled[id] = FALSE;

        /* Flush the gateway buffers of the group; `initialize` also drops last-is-best values. */
        for (p = 0u; p < PduR_ConfigPtr->numPaths; p++) {
            const PduR_RoutingPathType* path = &PduR_ConfigPtr->paths[p];

            for (d = 0u; d < path->numDests; d++) {
                const PduR_DestPduType* dest = &path->dests[d];

                if ((dest->routingPathGroup == id) && (dest->queueIdx != PDUR_NO_QUEUE) &&
                    (dest->queueIdx < PduR_ConfigPtr->numQueues)) {
                    PduR_QueueRamType* ram = &PduR_QueueRam[dest->queueIdx];

                    SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0();
                    if ((initialize == TRUE) || (PduR_ConfigPtr->queues[dest->queueIdx].depth > 1u)) {
                        PduR_QueueFlush(ram);
                        ram->valid = FALSE;
                    }
                    ram->busy = FALSE;
                    SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0();
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Module specific entry points                                               */
/* ------------------------------------------------------------------------- */

/* --- Com ------------------------------------------------------------------ */
Std_ReturnType PduR_ComTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    return PduR_RouteTransmit(PDUR_MODULE_COM, TxPduId, PduInfoPtr);
}

Std_ReturnType PduR_ComCancelTransmit(PduIdType TxPduId)
{
    return PduR_RouteCancelTransmit(PDUR_MODULE_COM, TxPduId);
}

/* --- LdCom ---------------------------------------------------------------- */
Std_ReturnType PduR_LdComTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    return PduR_RouteTransmit(PDUR_MODULE_LDCOM, TxPduId, PduInfoPtr);
}

Std_ReturnType PduR_LdComCancelTransmit(PduIdType TxPduId)
{
    return PduR_RouteCancelTransmit(PDUR_MODULE_LDCOM, TxPduId);
}

Std_ReturnType PduR_LdComCancelReceive(PduIdType RxPduId)
{
    return PduR_RouteCancelReceive(PDUR_MODULE_LDCOM, RxPduId);
}

/* --- Dcm ------------------------------------------------------------------ */
Std_ReturnType PduR_DcmTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    return PduR_RouteTransmit(PDUR_MODULE_DCM, TxPduId, PduInfoPtr);
}

Std_ReturnType PduR_DcmCancelTransmit(PduIdType TxPduId)
{
    return PduR_RouteCancelTransmit(PDUR_MODULE_DCM, TxPduId);
}

Std_ReturnType PduR_DcmCancelReceive(PduIdType RxPduId)
{
    return PduR_RouteCancelReceive(PDUR_MODULE_DCM, RxPduId);
}

/* --- CanIf ---------------------------------------------------------------- */
void PduR_CanIfRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    PduR_RouteRxIndication(PDUR_MODULE_CANIF, RxPduId, PduInfoPtr);
}

void PduR_CanIfTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    PduR_RouteTxConfirmation(PDUR_MODULE_CANIF, TxPduId, result);
}

Std_ReturnType PduR_CanIfTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    return PduR_RouteTriggerTransmit(PDUR_MODULE_CANIF, TxPduId, PduInfoPtr);
}

/* --- CanTp ---------------------------------------------------------------- */
BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType* info,
                                             PduLengthType TpSduLength, PduLengthType* bufferSizePtr)
{
    return PduR_RouteStartOfReception(PDUR_MODULE_CANTP, id, info, TpSduLength, bufferSizePtr);
}

BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr)
{
    return PduR_RouteCopyRxData(PDUR_MODULE_CANTP, id, info, bufferSizePtr);
}

void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result)
{
    PduR_RouteTpRxIndication(PDUR_MODULE_CANTP, id, result);
}

BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                       PduLengthType* availableDataPtr)
{
    return PduR_RouteCopyTxData(PDUR_MODULE_CANTP, id, info, retry, availableDataPtr);
}

void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result)
{
    PduR_RouteTpTxConfirmation(PDUR_MODULE_CANTP, id, result);
}

/* --- Shared-memory CDD ---------------------------------------------------- */
void PduR_CddShmRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    PduR_RouteRxIndication(PDUR_MODULE_CDDSHM, RxPduId, PduInfoPtr);
}

void PduR_CddShmTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    PduR_RouteTxConfirmation(PDUR_MODULE_CDDSHM, TxPduId, result);
}

Std_ReturnType PduR_CddShmTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    return PduR_RouteTriggerTransmit(PDUR_MODULE_CDDSHM, TxPduId, PduInfoPtr);
}
