# Architecture

This document explains how the modules work together. The rules every module
follows (file layout, configuration, error handling) are in
[conventions.md](conventions.md).

## Transformers

A transformer converts between the data a software component sees and the
byte array a bus carries. Transformers are chained: on the sending side the
first one serialises, the following ones add protection; on the receiving
side the chain runs backwards.

| Transformer | Class | What it does |
|-------------|-------|--------------|
| `SomeIpXf` | serializer | SOME/IP wire format. A table of type descriptors (`SomeIpXf_TypeDescType`) describes each data type, so one generic serializer handles every data element and operation. It writes and checks the 8-byte SOME/IP header (request ID, protocol and interface version, message type, return code). |
| `ComXf` | serializer | Packs a signal group into the byte array representation of its Com I-PDU section, using the same bit packing as Com. |
| `E2EXf` | safety | Adds and checks the E2E header of a configured profile and runs the E2E state machine. Works out-of-place (separate input and output buffers) or in-place (the serializer leaves room for the header). |

The RTE calls the transformer functions named in the configuration
(`examples/demo_ecu/config/Xfrm_Lcfg.c`). Example for one data element:

```
Rte_Write of VehicleStatus
   SomeIpXf_LdCom_VehicleStatus(serialized, &serializedLength, &value)             serialise
   E2EXf_LdCom_VehicleStatus(protected, &protectedLength, serialized, serializedLength)
                                                                                   add the profile 4 header
   LdCom_Transmit(pdu, {protected, protectedLength})

Rte_Read of DriverCommand
   E2EXf_Inv_LdCom_DriverCommand(plain, &length, received, receivedLength)         check, state machine
   SomeIpXf_Inv_LdCom_DriverCommand(plain, length, &value)                         deserialise
   -> RTE_E_OK, or a hard or soft transformer error
```

The E2E transformer is also called when nothing new was received, so that its
state machine notices missing data. Its return value carries the state of the
state machine in the upper nibble and the status of the last check in the
lower nibble; the application reads both through the RTE.

For client/server communication the SOME/IP transformer maps the client
identifier and sequence counter of the RTE transaction handle to the SOME/IP
request ID, and it builds an error response on its own when a request cannot
be deserialised.

## Communication stack

```
 Com ───────┐                      ┌──── CanIf ── Can ── Can_Hw
 LdCom ─────┤                      │
 Dcm ───────┼──────  PduR  ────────┼──── CanTp ── CanIf
            │   (routing tables)   │
            └──────────────────────┴──── CddShm ── ShmChannel
```

* **PduR** knows its neighbours only through tables of function pointers, so
  any module with the standard interface or transport protocol API can be
  routed to any other. Besides one-to-one routing it supports multicast with
  a single confirmation, gateway routing with a FIFO, and transport protocol
  routing between Dcm or LdCom and CanTp.
* **Com** packs signals into I-PDUs, selects the transmission mode from signal
  filters, enforces the minimum delay time, monitors reception deadlines and
  handles update bits. Signal groups are exchanged consistently, either
  signal by signal through a shadow buffer or as a byte array for the COM
  based transformer.
* **LdCom** carries already serialised data, which is how SOME/IP messages
  reach the PduR.
* **ComM, CanSM, Nm, CanNm** manage the communication modes: a user request
  for full communication starts the CAN controller through the CanSM, starts
  network management, and BswM switches the Com I-PDU groups on. Releasing
  the request leads through ready sleep and prepare bus-sleep back to no
  communication. The CanSM recovers from bus-off and reports it to the Dem.

## Shared-memory channel

`ShmChannel` is a pair of single-producer/single-consumer ring buffers in one
memory region, one ring per direction. Each side only writes its own indices,
so no lock is needed between two cores or between an interrupt and a task.
Frames are stored as `id | length | payload` and published by a single index
update, so the reader never sees a partial frame. Each ring has a header with
a magic number and layout version that is verified when a side attaches, and
the receiver never trusts indices or lengths found in the shared region:
inconsistent values are reported instead of being followed out of bounds.

`CddShm` connects a channel to the PduR as a complex driver: `CddShm_Transmit`
writes a frame with the wire identifier of the PDU, and `CddShm_MainFunction`
delivers received frames with `PduR_CddShmRxIndication`. Because the PduR
treats it like any other bus, a PDU can be routed between CAN and shared
memory by configuration alone, which the demo uses as a gateway.

On a multi-core MCU place the region in memory that both cores map at the same
address. One side formats it (`formatOnInit`), the other only attaches.

## Diagnostics

* **Dcm** receives requests through the PduR transport protocol interface,
  checks session, security level and addressing against its service table,
  and runs the service processor. Long operations return `DCM_E_PENDING` and
  are continued from `Dcm_MainFunction`; the Dcm sends "response pending"
  (0x78) on its own when P2 is about to expire.
* **Dem** debounces event reports, maintains the UDS status byte over
  operation cycles, stores events with freeze frames and extended data, ages
  them, and gives the Dcm filtered access to the event memory. Its data is
  kept in two NvM blocks. Configure `Dem_NvM_JobFinished` as the job end
  callback of both blocks: the NvM refuses to mark a block as changed while a
  job of that block is running, and the callback sets the mark afterwards, so
  that the last changes before a shutdown are written by `NvM_WriteAll`.
* **FiM** derives function permissions from Dem event states, so an
  application can stop a function while a relevant fault is present.
* **Det** records development, runtime and transient errors of all modules.

## Memory stack

```
 NvM  ──  MemIf  ──  Fee  ──  Fls  ──  Fls_Hw
```

The NvM processes its job queue asynchronously, protects blocks with a CRC,
falls back to the redundant copy or ROM defaults, and handles the multi-block
requests at start-up and shutdown. The Fee stores blocks as a log in two or
more flash sectors: a record becomes valid only when its commit marker is
written, and a full sector is compacted into the next one before it is
erased. A power loss during a write leaves the previous copy of the block
intact; the unit tests cut the power after every possible number of
programmed bytes of a record to check this.

## System services and start-up

```
 EcuM_Init
   DriverInitZero / DriverInitOne      Det, Mcu, Can, Fls, I/O
   StartOS                             kernel, alarms
 EcuM_StartupTwo (first task)
   SchM, BswM
   BswM rule "start-up"                Fee, NvM, NvM_ReadAll
   BswM rule "ReadAll finished"        CanIf, CanTp, CddShm, PduR, Com, LdCom, transformers,
                                       CanSM, CanNm, Nm, ComM, FiM, Dem, Dcm, Rte_Start
 RUN
   BswM rules                          ComM mode -> I-PDU groups, Dcm communication control
 Shutdown (EcuM_GoDown / UDS ECUReset)
   Rte_Stop, Dem_Shutdown, NvM_WriteAll, ShutdownOS, Mcu_PerformReset
```

The **Os** is a cooperative OSEK-style kernel. Alarms activate tasks and the
dispatcher runs the ready task of the highest priority to completion. Events
make a task ready again; `WaitEvent` does not block but names the events the
task waits for after it returned. Interrupts may activate tasks and set
events. In the demo the BSW main functions run in three tasks (1 ms for CAN,
CanTp and the shared-memory channel, 10 ms for communication, diagnostics and
mode management, and a background task for the memory stack); the application
runnables have tasks of their own.

**BswM** evaluates rules over mode request ports (ComM, EcuM, NvM, Dcm and
generic requests) and executes action lists, which is where the mode
dependent behaviour of the ECU is configured instead of coded.

## RTE

`examples/demo_ecu/rte/Rte.c` is written by hand in the style of a generated
RTE: per component an application header with `Rte_Read`, `Rte_Write`,
`Rte_Call` and `Rte_Mode` functions, the task bodies that call the
runnables, the callbacks of Com and LdCom, and the transformer chains with
their buffers. A different ECU needs a different `Rte.c`; the common types are
in `bsw/Rte`.
