# ShM – Software Safety Concept (ASIL D)

Covers the safety mechanisms, the freedom-from-interference argument, the safety analyses
(ISO 26262-6:2018 clause 7.4.10 ff., ISO 26262-9:2018 clause 7 and 8) and the mapping to the method
tables of ISO 26262-6 for the Shared Memory Manager.

## 1 Safety scope

ShM is a Safety Element out of Context. It carries data of any ASIL up to D between partitions and
is itself developed to ASIL D, without ASIL decomposition.

**What ShM guarantees.** A reader obtains a message only if it is exactly what the configured
writer passed to `ShM_Write`, is newer than everything the reader accepted before, and (queue) is
the next one in order. Otherwise the reader obtains an error code and no data, within a bounded
time.

**What ShM does not guarantee.**

- It does not raise the integrity of the data. A value produced by a QM partition is still QM data
  after a verified transport.
- It does not guarantee availability. A faulty writer leads to a detected loss, not to a delivered
  message.
- It does not decide on the vehicle level reaction.

**Safe state of the element:** no delivery and no publication of data, error code to the caller,
event to the diagnostic handler. This state is reached per channel (rejected message, timeout) or
per partition (latched `FAULT`).

## 2 Fault model and coverage

### 2.1 Exchange of information (ISO 26262-6 Annex D.2.4)

| Fault | Mechanism | Result seen by the reader |
|---|---|---|
| Corruption of information | SM-03 CRC-32/P4 over header and payload | `SHM_E_INTEGRITY` |
| Repetition of information | SM-05 counter not greater than last accepted | `SHM_E_NO_NEW_DATA` (same slot) or `SHM_E_SEQUENCE` |
| Loss of information | SM-05 counter gap (queue: exactly +1, state: configurable gap), SM-07 timeout | `SHM_E_SEQUENCE`, `SHM_E_TIMEOUT` |
| Delay of information | SM-07 reception timeout | `SHM_E_TIMEOUT` |
| Insertion of information | SM-04 data id, SM-05 counter, SM-03 CRC | `SHM_E_INTEGRITY`, `SHM_E_SEQUENCE` |
| Masquerade, incorrect addressing | SM-04 data id inside the CRC, SM-01 single writer per area | `SHM_E_INTEGRITY` |
| Incorrect sequence | SM-05 counter | `SHM_E_SEQUENCE` |
| Asymmetric information to multiple receivers | all readers read the same published slot and verify it independently; SM-02 gives each a consistent copy | identical data or individual error |
| Information received by a subset of receivers | per-reader counter and timeout supervision | `SHM_E_TIMEOUT` at the reader concerned |
| Blocking access to the communication channel | D2 no lock, SM-02 bounded retries, SM-07 timeout | `SHM_E_BUSY`, then `SHM_E_TIMEOUT` |

### 2.2 Memory (Annex D.2.3)

| Fault | Mechanism |
|---|---|
| Corruption of content | shared data: SM-03; private data: SM-12; configuration: SM-09 |
| Inconsistent data (update during fetch) | SM-02 |
| Stack overflow or underflow | no large locals, no recursion; stack monitoring by the OS (AoU-02) |
| Read or write access to memory of another element | SM-01 MPU, SM-10 read-back, SM-16 trap test, SM-17 violation handling, SM-11 guards, SM-13 range checks; reaction SM-15 |

### 2.3 Timing and execution (Annex D.2.2)

| Fault | Mechanism |
|---|---|
| Blocking of execution, deadlock | no lock, no wait, no callback into another partition |
| Livelock | every loop has a static bound from the validated configuration |
| Incorrect allocation of execution time | O(length) services with documented bounds; timing protection by the OS (AoU-02) |
| Incorrect synchronisation between elements | SM-02 protocol argument, deterministic interleaving test, stress test |

## 3 Safety mechanisms

| ID | Mechanism | Implementation | Detects / prevents | Reaction |
|---|---|---|---|---|
| SM-01 | Single-owner areas with MPU grants (writer R/W, readers R, others none) | `ShM_Prv_MemProt`, port | write access by a foreign partition (prevention) | start refused if not established |
| SM-02 | Consistent snapshot: double buffer, per-slot sequence lock, re-check of published index and lock after the copy | `ShM_Chan_FetchState`, `ShM_Chan_Write` | torn data, values going backwards, reader starvation | bounded retry, `SHM_E_BUSY` |
| SM-03 | CRC-32/P4, HD 6 up to 4 kByte, computed by the receiver on its private copy | `ShM_Proto`, `ShM_Crc` | corruption in shared RAM or during copy | reject, erase buffer, event |
| SM-04 | Data id of the channel inside CRC (and MAC) | `ShM_Proto_Verify` | masquerade, wrong area, wrong configuration pointer | reject |
| SM-05 | 64-bit sequence counter (24-bit epoch + 40-bit number), per reader reference | `ShM_Prv_CheckCounter` | repetition, loss, reordering, stale data from before a reset | reject, event |
| SM-06 | Logical program-flow signature over the verification steps | `ShM_Proto_Verify` | skipped verification step | latched FAULT |
| SM-07 | Reception timeout per reader endpoint, wrap-safe; a detected timeout is held until the next accepted message | `ShM_Prv_Supervise` | delay, loss, dead or blocked writer, persistent `BUSY` | state `TIMEOUT`, event |
| SM-08 | Complete configuration rule check before first use; defined initial state of all memory | `ShM_CfgChk_Validate`, `ShM_Init` | systematic configuration faults, overlapping areas | start refused |
| SM-09 | CRC signature over all configuration parameters, cyclic | `ShM_CfgChk_Signature`, `ShM_MainFunction` | corruption of configuration data | latched FAULT |
| SM-10 | Cyclic read-back of the effective memory protection. On TC3xx: the access rights the OS reports for every task and ISR, and the memory protection registers of the core as each partition sees them | `ShM_MainFunction`, port (`ShM_Tc3xx_CheckIsolation`, `ShM_Tc3xx_CheckMpu`) | MPU register upset, wrong OS or linker configuration, partition running in supervisor mode | event |
| SM-11 | Guard words at both ends of every area; scrubbing of published indices from the private copy | `ShM_Prv_MainWriter`, `ShM_Prv_MainReader` | overflow from a neighbour, corruption of a control word | event, repair |
| SM-12 | Redundant inverse storage of private variables; state and result codes with Hamming distance ≥ 12; message number and ring position of a queue endpoint checked against each other | `ShM_Red32/64`, `ShM_Types.h`, `ShM_Prv_QueueSync` | bit flips in private RAM, register or flag upsets, service terminated between two updates | latched FAULT; a difference of one step is completed and reported |
| SM-13 | Single fetch and range check of every shared control value; addresses derived from private data only | `ShM_Chan` | out-of-bounds access caused by shared memory content | `SHM_E_PROTOCOL`, event |
| SM-14 | Fail-silent output: buffer erased and length 0 on every rejection; per-partition FAULT state | `ShM_Prv_Accept`, `ShM_Prv_EnterFault` | use of unverified data | no data |
| SM-15 | Safe state reaction to lost memory protection. Per partition configured (`memProtReaction`): report only, or enter the latched FAULT state in the call that detects the deviation. `ShM_EnterSafeState` gives the same reaction to a supervision outside the stack. On TC3xx the configured events also call a safe state callout of the integrator in the detecting context | `ShM_MainFunction`, `ShM_EnterSafeState`, port (`ShM_Tc3xx_CheckMpu`, `ShM_Tc3xx_MpuTrapTest`, `ShM_Tc3xx_Cbk_SafeState`) | continued exchange of data by a partition that is no longer isolated | partition silent, peers see the timeout (SM-07); ECU safe state requested |
| SM-16 | Trap test of the MPU (TC3xx): a probe task of each partition accesses a word the partition must not access; the test passes only if the access ended in the ProtectionHook | port (`ShM_Tc3xx_MpuTrapTest`, `ShM_Tc3xx_MpuTrapProbe`) | MPU that does not trap although its registers are correct (latent fault of SM-01); protection never switched on; target accessible | event, SM-15 |
| SM-17 | Handling of a memory protection error in the ProtectionHook (TC3xx): only the announced access of a probe task is taken for the test; every other error is reported, answered with the OS reaction configured for the partition and leads to the safe state request | port (`ShM_Tc3xx_ProtectionHook`) | access violation by a partition; a violation hidden behind the trap test | OS-Application or ECU stopped as configured; event; ECU safe state requested |
| SM-18 | ECU reaction (TC3xx): a monitor in a trusted task turns a safe state request into a software alarm of the SMU and a command of the fault signalling protocol, checks that the SMU confirms both, and requests a watchdog reset if it does not or after a configured time. Requests made in supervisor mode raise the alarm in the requesting call. The reaction is latched in memory only trusted code can write | port (`ShM_Tc3xx_SafeState_Request`, `ShM_Tc3xx_SafeState_MainFunction`) | a safe state request that stays without reaction of the ECU; an SMU that does not take the alarm | SMU alarm reaction (fault signalling pin), watchdog reset |
| SM-19 | Alive indication (TC3xx): a partition that asked for the safe state no longer reports its checkpoint to the Watchdog Manager; the monitor reports its own only while there is neither request nor reaction | port (`ShM_Tc3xx_SafeState_Alive`, `ShM_Tc3xx_SafeState_MainFunction`), Watchdog Manager | monitor of SM-18 that does not run, runs without supervisor mode or cannot reach the SMU | watchdog no longer served: reset |
| SM-20 | Limit of the reset loop (TC3xx): the ECU reaction counts the starts in a row that ended in the reaction, in a history that survives a warm reset (two copies with CRC, written before the alarm) and, if a block of the NVRAM Manager is configured, in a copy in non-volatile memory that the monitor keeps up to date and that the start after a loss of the supply uses. The copy is a redundant block and carries a MAC of the HSM; it is used only if the HSM confirms it. Optionally a start that needs the copy and finds no authentic one is locked as well. When the configured limit is reached the next start is locked: fault signalled again, no data exchange, no further reset, watchdog served. The count is cleared after a configured time without request or by trusted code (diagnostic routine), and without the copy also by a cold power-on | port (`ShM_Tc3xx_SafeState_Init`, `ShM_Tc3xx_SafeState_MainFunction`, `ShM_Tc3xx_Diag_EraseHistory_Start`), callout `ShM_Tc3xx_Cbk_WarmStart`, NVRAM Manager, Csm and HSM | a cause that persists over the reset: endless sequence of start, operation, reaction and reset | ECU stays in the safe state signalled by the SMU; cause and count available to diagnostics |

Diagnostic coverage claims for the individual mechanisms have to be made in the item level safety
analysis. As orientation: CRC-32/P4 detects all errors of up to 5 bits in a protected block of up to
4 kByte and has a residual probability of about 2^-32 for random patterns; test TC-09 confirms that
every single bit flip in a slot is either detected or does not alter the delivered data.

## 4 Fault detection and reaction times

`T_rd` period of the reading task, `T_main` period of `ShM_MainFunction` in the partition concerned,
`T_to` configured timeout.

| Fault | Detection time | Reaction time after detection |
|---|---|---|
| Corrupted, foreign, replayed or reordered message | in the `ShM_Read` call that would have delivered it (never delivered) | 0 – same call |
| Loss or delay of messages, dead writer | ≤ `T_to` + min(`T_rd`, `T_main`) | 0 – same call |
| Inconsistent snapshot (interference by writer) | same call; persistent: as loss | 0 |
| Private variable or state code corrupted | at next use, at the latest `T_main` | 0 – FAULT latched |
| Configuration corrupted | ≤ `T_main` | 0 – FAULT latched |
| MPU setting changed | ≤ `T_main` (stack), period of `ShM_Tc3xx_CheckMpu` (all objects) | 0 – event; with `SHM_REACTION_FAIL_SILENT` the partition is in FAULT in the same call (SM-15); peers detect it within `T_to` + min(`T_rd`, `T_main`) |
| MPU does not trap (TC3xx) | period of `ShM_Tc3xx_MpuTrapTest` | as above |
| Access violation by a partition (TC3xx) | at the access (trap) | reaction of the OS in the ProtectionHook; safe state request in the hook |
| Safe state requested for the ECU (TC3xx) | – | request in supervisor mode: SMU alarm in the requesting call. Request of a partition: SMU alarm ≤ one period of the monitor; watchdog reset `resetDelay` cycles later, or in the same cycle if the SMU does not confirm. Independent of the monitor: the alive supervision of the partition expires (SM-19) |
| Cause of the safe state persists over the reset (TC3xx) | – | locked at the start that follows `resetLimit` starts in a row which ended in the reaction: SMU alarm inside the initialisation, before the OS is started (SM-20) |
| Guard word destroyed, published index corrupted | ≤ `T_main` | event; index repaired |

Example for assumption TSR-A3 (1 ms channel, 10 ms detection): `T_to` = 5 ms, `T_rd` = 1 ms,
`T_main` = 2 ms gives a worst case detection of 6 ms. The integrator must add the reaction time of
the application and compare the sum with the FTTI.

### 4.1 Safe state

ShM has one safe state per partition: the latched FAULT state, in which the partition neither
publishes nor delivers data (SSR-014). Its peers are not told; they detect the silence by the
reception timeout and apply their substitute values (AoU-08). What ShM cannot do is bring the
vehicle function to a safe state. For that the port for TC3xx calls a callout of the integrator
(SM-15) at the moment a configured event is detected, and its ECU reaction turns the request into
an alarm of the SMU, the fault signalling protocol and a watchdog reset (SM-18). The alive
supervision of the Watchdog Manager is the second, independent path (SM-19): it acts when the
monitor of SM-18 does not.

A reset does not remove a cause that lies in the ECU. Without a limit the ECU would start, run its
function for a short time, react and reset again, for as long as it is supplied. The ECU reaction
therefore counts the starts that ended this way and locks the start that follows the configured
number (SM-20): the fault is signalled before the OS runs, ShM is not initialised, and the watchdog
is served so that the state is stable and diagnostics can read the cause. With the copy of the
history in non-volatile memory the lock outlasts the supply and ends when the diagnostic routine
erased the history and the ECU was reset; without it a cold power-on ends it as well. That the outputs stay safe between a reset and the alarm of the
locked start has to be ensured by the hardware and the start-up code (AoU-T23).

| Cause | Reaction of ShM | Request to the ECU (TC3xx) |
|---|---|---|
| internal inconsistency (SSR-014) | FAULT of the partition | callout, if `SHM_EVT_INTERNAL_FAULT` is configured for it |
| effective memory protection deviates (SM-10), MPU does not trap (SM-16) | event; FAULT of the partition if configured with `SHM_REACTION_FAIL_SILENT` | callout, if `SHM_EVT_MEMPROT` is configured for it |
| memory protection error of a partition (SM-17) | event | callout; reaction of the OS as configured per partition |
| a supervision outside ShM calls `ShM_EnterSafeState` | FAULT of the calling partition | as for an internal inconsistency |

`SHM_REACTION_REPORT` is meant for a partition whose data nobody relies on for safety (QM), so
that a latent fault of its MPU setting does not take its function away. For a partition with
safety functions `SHM_REACTION_FAIL_SILENT` is the choice: the data path is still protected end
to end, but the partition can no longer claim freedom from interference for its private data.

## 5 Freedom from interference

The claim: a partition of lower ASIL (or a faulty partition of any ASIL) that uses ShM cannot
violate a safety requirement of another partition through ShM.

| Path | Argument |
|---|---|
| Lower-ASIL partition as **writer** to an ASIL D reader | It owns its writer area and can fill it with anything. The reader fetches once, bounds every length and index, copies into private memory and verifies there (SM-03, SM-04, SM-05, SM-13). The reader loop count is bounded (SM-02). Worst outcome: the reader gets an error for this channel. |
| Lower-ASIL partition as **reader** of an ASIL D writer | It has read-only access to the writer area. For a queue it owns one word, the tail. The writer derives no address from it and never waits for it; an implausible value gives `SHM_E_PROTOCOL`, a stale value `SHM_E_FULL`. Worst outcome: the writer cannot send on this channel and is told so immediately. |
| Partition with **no configured role** on a channel | No MPU grant (SM-01), so every access traps. The software access check in the API reports the attempt. |
| Shared code | ShM code is read-only and reentrant; it has no static variables. Each partition works on its own contexts. |
| Shared event sink | `ShM_Port_ReportEvent` must not block (AoU-11). |
| Shared CPU time on one core | services are bounded; overruns are caught by the timing protection of the OS (AoU-02). |

The spatial part of the argument depends on the MPU (hardware) and its configuration (OS). ShM
contributes the layout that makes a correct MPU configuration possible (one owner per area, D1),
requests the grants, and supervises them (SM-10). If the MPU fails silently, SM-03 to SM-05 still
detect the resulting corruption of channel data, and SM-11 detects overflows into an area.
On TC3xx the trap test (SM-16) shows per partition that the MPU does refuse an access, and a
partition whose protection is found deviating stops exchanging data if configured so (SM-15).

## 6 Software safety analysis (FMEA extract)

Effect is stated without the mechanism; "Residual" with it.

| # | Element | Failure mode | Effect without measure | Detection / prevention | Residual |
|---|---|---|---|---|---|
| 1 | Slot payload / header | bit flips in shared RAM | wrong value used by ASIL D reader | SM-03 (plus ECC, AoU-01) | none for ≤ 5 bit; 2^-32 for random patterns |
| 2 | Slot | overwritten by foreign partition | wrong value used | SM-01 prevents; SM-03/04/05 detect; SM-10/11 reveal the cause | as 1 |
| 3 | Published index (state) | out of range | read outside the area | SM-13 → `SHM_E_PROTOCOL`; SM-11 repairs | none |
| 4 | Published index (state) | flipped to the other slot | older value delivered | SM-05 → `SHM_E_SEQUENCE`; SM-11 repairs | none |
| 5 | Head (queue) | too large | unwritten or old slots read | SM-13 if > depth; else SM-03 / SM-05 per slot | none |
| 6 | Tail (queue) | implausible | writer overwrites unread slots | SM-13 → `SHM_E_PROTOCOL` / `SHM_E_FULL`; SM-11 repairs | messages not sent, signalled |
| 7 | Sequence lock | stuck at odd | reader waits forever | bounded retry → `SHM_E_BUSY`; SM-07 | none |
| 8 | Writer partition | stops or is terminated inside a write | half written value read; queue: message number and ring position one step apart | published slot untouched; SM-07; queue: SM-12 completes the step at the next service | none |
| 9 | Writer partition | writes much too often | reader never gets a snapshot | bounded retry; SM-07; queue: `SHM_E_FULL` | channel unavailable, signalled |
| 10 | Reader partition (queue) | stops | writer blocked | writer returns `SHM_E_FULL` at once | messages not sent, signalled |
| 11 | Writer context | counter or index corrupted | counter jumps, wrong slot written | SM-12 → FAULT | none |
| 12 | Reader context | counter, tick or state corrupted | replay accepted, timeout missed | SM-12 → FAULT | none |
| 13 | Module state | corrupted to another value | service runs although not initialised | SM-12, 12 bit distance → FAULT | none |
| 14 | Configuration | wrong (systematic) | overlapping areas, wrong sizes | SM-08 → no start; offline generator check | rules not covered by SM-08: reviewed generator |
| 15 | Configuration | corrupted in ROM | wrong addresses used | SM-09 → FAULT (plus ECC, AoU-01) | none |
| 16 | `ShM_Proto_Verify` | check skipped (control flow fault) | unverified data released | SM-06 → FAULT; external program flow monitoring (AoU-15) | fault inside the final comparison |
| 17 | Caller identity (port) | wrong partition id | wrong context used | unknown id rejected; write with wrong identity traps in the MPU | depends on OS integrity (AoU-02) |
| 18 | Tick source | stops | timeout never expires | AoU-07 (monitored ASIL D time base) | assumption |
| 19 | Tick source | jumps forward | false timeout | safe direction | availability only |
| 20 | CRC routine | systematic fault on both sides | corruption undetected | tested against an independent bit-wise implementation and the standard check value (TC-01); SM-04/05 are independent of the CRC | low |
| 21 | MAC service (HSM) | reports "valid" wrongly | – | not credited for safety: CRC is computed by the reader itself (D5) | none for safety |
| 22 | Shared RAM | data of the previous power cycle still present | old value taken as new | areas cleared at init (SM-08); epoch in the counter (SM-05) | none |
| 23 | Atomic store / barrier (port, compiler) | stores become visible in wrong order | torn slot looks complete | SM-03 detects; correctness of the port is AoU-10 | 2^-32 per event |
| 24 | Output buffer | holds rejected data after an error | application uses it by mistake | SM-14 erases buffer, length 0 | application ignores the return code (AoU-08) |
| 25 | Port: caller identity (`GetApplicationID` mapping) | wrong partition returned | access check against the wrong role | constant mapping table; OS ASIL D (AoU-T02); the MPU still blocks a write to an area the task does not own | assumption on the OS |
| 26 | Port: tick register | wrong register configured, timer stopped | timeout never or always expires | AoU-T05; review of the configuration (AoU-T12) | assumption |
| 27 | Port: area placed in a cached or core local segment | reader sees stale or different memory | IR-006: refused at `ShM_Init` | none for the configured segment list |
| 28 | OS memory protection configuration | a partition can write an area it does not own | undetected corruption path | IR-007 every cycle for the own channels, IR-008 for the complete matrix; end-to-end checks independent of the MPU | faults between two checks: covered by CRC, counter, guards |
| 29 | Event latch | event overwritten before it is dispatched | diagnosis incomplete | saturating counter per event type; the return code to the application does not depend on the latch | diagnostic information only |
| 30 | Trip counter (Fee, data flash) | lost, corrupted, write interrupted | epoch repeats or is missing | two records with inverse and CRC, write and read back before use, fail closed (IR-010 … IR-012) | availability: no start without counter. No safety effect: CRC, data id, counter and timeout do not depend on the epoch |
| 31 | Trip counter RAM copy | bit flip after start-up | – | stored with inverse; used only inside `ShM_Init` | none |
| 32 | Fee / flash driver | job never ends | start-up blocked | bounded polling, cancel, memory error (IR-013) | start-up time budget on target |
| 33 | PduR adapter | wrong PDU id mapping (configuration) | data on the wrong channel | data id and length are checked by ShM on the channel; routing configuration is reviewed (AoU-18) | assumption; ASIL data does not rely on the PduR (AoU-T11) |
| 34 | PduR adapter | receive loop does not end with a fast writer | task overrun | at most `maxPerCycle` PDUs per channel and call (IR-016) | none |
| 35 | MPU (hardware, OS configuration) | does not trap an illegal access although the registers read back correctly | private data of a partition can be corrupted unnoticed (latent fault of SM-01) | SM-16 trap test per partition; reaction SM-15 | detection time = period of the trap test; a fault limited to other addresses than the probe target is not found |
| 36 | Partition | keeps publishing after its memory protection was found deviating | data computed from possibly corrupted private data reaches ASIL D readers with a valid CRC | SM-15: partition silent in the detecting call, readers detect the timeout; ECU safe state requested, SM-18, SM-19 | the reaction of the SMU alarm, the external safety path and the watchdog are configured by the integrator (AoU-T19 … AoU-T21) |
| 37 | ProtectionHook handler | takes a real violation for the trap test | violation not reported, partition not stopped | SM-17: only the probe task, only while its partition announced the access, never an ISR; the access itself is still refused by the MPU | a compromised partition can make its own probe task perform one refused access per announcement without being stopped (07, chapter 9) |
| 38 | Trap test | does not run, or its result is wrong (probe task not activated or not preempting, hook not reached, state corrupted) | MPU fault stays latent | every such case fails the test (IR-024); result stored redundantly | none found on host |
| 39 | Monitor of the ECU reaction | does not run, runs too late or runs without supervisor mode | a request of a partition is not turned into an SMU alarm | SM-19: the partition withholds its checkpoint and the checkpoint of the monitor is missing, the Watchdog Manager stops serving the watchdog; requests made in supervisor mode do not need the monitor for the alarm | reaction time of this path = alive supervision of the Watchdog Manager |
| 40 | SMU command interface | SMU not in the RUN state, command refused, alarm not set | no alarm reaction although the monitor reacted | SM-18: state, command result and alarm status are read back; watchdog reset in the same cycle | an SMU that confirms the alarm but does not react is covered by the reset after `resetDelay` only; not at all with `SHM_TC3XX_SAFESTATE_NO_RESET` |
| 41 | Safe state request | damaged or lost | request lost | every content other than the idle pattern is a request; the monitor latches the reaction in memory only trusted code can write | a faulty partition that overwrites its own request with the idle pattern within one period of the monitor withdraws it; the ProtectionHook and the checks of the other partitions remain |
| 42 | State of the monitor | damaged | reaction lost, or started without cause | stored with its complement; a damaged state starts the reaction and requests the reset in the same cycle | reset without cause after a fault of that RAM cell: availability only |
| 43 | Partition | asks for the safe state without cause (fault or attack) | loss of availability of the ECU | accepted: the reaction is in the safe direction; `ecuReaction` can be switched off per partition | – |
| 44 | Cause of the safe state | persists over the reset | endless reset loop: the function runs for a short time after every start, outputs toggle, flash and trip counter wear | SM-20: locked start after the configured number of starts in a row | the limit and the healing time are chosen by the integrator; the state of the outputs between reset and alarm is outside ShM (AoU-T23) |
| 45 | History of the ECU reaction | one copy damaged, or reset in the middle of an update | count lost or wrong | two copies with identification and CRC, written one after the other; the first valid copy is used | – |
| 46 | History of the ECU reaction | both copies damaged, or the memory was initialised although the reset was warm | count lost: the limit is reached later or never if this repeats at every reset | one reaction is assumed and reported with its own cause | a fault that destroys the history at every reset defeats SM-20; the safe state of each single run is not affected. The sections have to be excluded from the initialisation (AoU-T24) |
| 47 | Callout `ShM_Tc3xx_Cbk_WarmStart` | reports a warm start after a cold power-on | undefined memory content taken for a history | identification and CRC make a valid record unlikely; a damaged record counts as one reaction only | one start reported as following a reaction: availability and a wrong entry in the event memory |
| 48 | Callout `ShM_Tc3xx_Cbk_WarmStart` | reports a cold start after a warm reset | history discarded at every start: no limit | none in ShM | review and test of the callout against the reset reasons of the MCU driver (AoU-T24) |
| 49 | Monitor of the ECU reaction | never runs, the reset comes from the alive supervision alone | run not counted by the monitor | the request of the partition is kept over the reset and counted at the next start | only if the request objects lie in memory that is not initialised (AoU-T24); otherwise such runs are not limited |
| 50 | Partition | asks for the safe state again and again (fault or attack) | ECU locked until the history is erased by the diagnostic routine; without a copy in non-volatile memory until the next cold power-on | accepted: stable safe state instead of a reset loop; `ecuReaction` per partition | a compromised partition can lock the ECU: availability (docs/07, chapter 9) |
| 51 | Locked start | SMU does not take the alarm | fault not signalled although the ECU does not run its function | status `ALARM_FAILED`; ShM is not initialised, so no data is exchanged | no reset in this state by design; the watchdog reaction to the missing function is outside ShM |
| 52 | Cause of the safe state | returns after every power cycle | reset loop limited within each power cycle only, repeated with every ignition cycle | SM-20: copy of the history in non-volatile memory, used at a cold start | only with a configured block (`nvBlock`); otherwise accepted and stated in the manual |
| 53 | Copy in non-volatile memory | both NV blocks cannot be read or fail their CRC, or the block was never written | count lost at a cold start: no lock although the limit was reached | a read that failed is repeated within the start, after a wait (IR-042, IR-043); unreadable data is never taken for a count; status `NV_NO_DATA`, block written again. With `nvFailClosed`: that start is locked | the example sets `nvFailClosed`: the lock is preferred to availability (row 61). Without it a fault or an attacker that destroys the block releases a lock (AoU-T08, AoU-T26). After a warm reset the RAM still holds the count |
| 54 | Copy in non-volatile memory | write fails, is refused or does not end | copy older than the history: after a loss of the supply the last reactions are not counted | three attempts per content, time limit for a pending job, status `NV_FAILED`, Dem event in the example | the reaction itself does not depend on the write: RAM, alarm and reset come first |
| 55 | Copy in non-volatile memory | supply lost or reset during a write | one NV block half written | redundant block: the NVRAM Manager writes the two NV blocks one after the other and reads the one that is in order; the record is accepted only with identification, CRC and MAC; the RAM carries the count over a warm reset and the next start writes it again | after a loss of the supply during the first NV block that one reaction is not counted; the count before it stays. Relies on the NVRAM Manager and its configuration (AoU-T25) |
| 56 | NVRAM Manager | does not answer at the start, or a job never ends | start-up blocked, or image changed under a running job | bounded polling at the start; no request and no change of the image while a job may be pending; the monitor does its reaction before it looks at the copy | the watchdog covers a memory stack that blocks inside its own functions |
| 57 | Erase routine | called without need, at the wrong time, or by an unauthorised tester | history erased: the limit starts from zero; a lock is released after the next reset | trusted context only, refused while the reaction runs, every erase reported as security event; access control by the Dcm (AoU-T27) | each single run still ends in the safe state; the routine cannot unlock the running start |
| 58 | Copy in non-volatile memory | one NV block lost (cell fault, interrupted write) | none while the other one is in order; with the second loss as row 53 | redundant block with a CRC of the NVRAM Manager per NV block; the next write of the history restores both | the lost redundancy is reported by the NVRAM Manager, not by this unit (AoU-T25) |
| 59 | HSM, Csm | does not verify the MAC at the start, or reports a wrong result | an authentic copy is not used: as row 53. A wrong "authentic" for a record this ECU did not write: count or lock taken from it | a copy is used only with a positive result of the HSM; an error or a missing result counts as not authentic. After an error of the Csm the read and the verification are repeated a configured number of times, each time after a configured wait (IR-042, IR-043); a negative answer is final. The HSM is assumed to compute the MAC correctly (AoU-T28) | a fault of the HSM that lasts through all attempts and waits of one cold start costs the count of that start (or locks it, with `nvFailClosed`) |
| 60 | HSM, Csm | does not generate the MAC, or one of another length | copy not brought up to date | nothing is stored without MAC; three attempts per content, status `NV_FAILED`, Dem event in the example; the erase routine answers generalProgrammingFailure | the reaction itself does not depend on it: RAM, alarm and reset come first. A call of the HSM that does not return is ended by the watchdog |
| 61 | Option `nvFailClosed` | new ECU, data flash exchanged or reprogrammed, both NV blocks lost by a fault; or the read of the block or the MAC verification fails in every attempt of one cold start (memory stack or HSM not ready, job error), or the read job does not end within all attempts of that start | start locked although no reaction took place, and the following starts as well, because the record of the lock is stored: loss of availability until a workshop visit | for a failed read job, a read request that is not accepted and an error of the Csm: repetition within the start, each time after a wait (IR-042, IR-043; two repetitions after 10 ms each in the example), reported as status and Dem event. A read job that has not ended is waited for in the next attempt without a second request (IR-044). For the other cases none: that is the purpose of the option. Cause `SHM_TC3XX_SAFESTATE_CAUSE_NV` on record; ends with the erase routine and a reset, which is a step at the end of line and of every repair of the data flash | the example sets the option. The direction is safe. A memory stack or an HSM that needs more time after the reset than the waits give, and a read job that does not end in any attempt (a job in progress cannot be ended and requested again), still lock the start (AoU-T25, AoU-T28); to be weighed per project against row 53 |
| 62 | Wait before a repeated read (callout, GPT timer) | timer does not count, or counts too fast or too slow; callout returns at once or not at all | too fast or returning at once: the repetition comes too early, as without a wait (row 61). Too slow: start-up delayed. Not at all: start-up blocked before the OS runs | the wait time is limited by the configuration check (1000 ms, 7 repetitions); the callout of the example ends its loop after a limited number of passes and stops the timer; a start that needed a repetition is reported | the wait only improves availability: a wrong wait never leads to a copy being used that is not authentic. A blocked start-up is ended by the watchdog (AoU-T29). The limit of the loop is set by the integrator; too small a value shortens the wait unnoticed |


Rows 25 … 61 belong to the integration for AURIX TC3xx and AUTOSAR
([07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md)).

## 7 Dependent failure analysis

| Coupling factor | Affected elements | Type | Measure |
|---|---|---|---|
| Same ShM code protects and verifies | writer and reader side | common cause (systematic) | ASIL D development of the stack; protect and verify are separate functions; CRC cross-checked against an independent implementation; counter and data id checks do not depend on the CRC |
| Same configuration tables | all partitions | common cause | SM-08, SM-09; generation tool confidence (ISO 26262-8 clause 11) |
| Same time base | all timeout supervisions | common cause | AoU-07 |
| Same HSM | all authenticated channels | common cause | affects security and availability only; safety integrity rests on the CRC (D5) |
| Same RAM, clock, supply, core | all partitions | common cause (hardware) | lockstep, ECC, clock and voltage monitoring (AoU-01) |
| Shared areas | writer → reader | cascading | reader validates every input (chapter 5) |
| Reader-owned tail | reader → writer | cascading | writer validates, never waits (chapter 5) |
| Event sink | all partitions | cascading (blocking) | non-blocking port (AoU-11) |
| MPU configuration | all partitions | cascading | SM-10 read-back, SM-16 trap test, SM-15 reaction, SM-11 guards, end-to-end checks independent of the MPU |
| Same OS answers the identity and the access right queries | access control and its supervision | common cause | OS developed to ASIL D (AoU-T02); MPU registers of the core and bus level protection registers read back independently of the OS; end-to-end checks |
| Same data flash for both trip counter records | epoch | common cause | fail closed; availability only |
| Same request, same core and same clock for both paths of the ECU reaction | SM-18, SM-19 | common cause | the paths end in different hardware (SMU and fault signalling pin; watchdog) and run in different contexts (trusted task; task of the partition and the Watchdog Manager); the watchdog is assumed to have a time base the software cannot stop (AoU-T21); lockstep and clock monitoring (AoU-01) |
| Fault that causes the reaction also destroys its history | SM-20 | common cause | the history lies in memory of trusted code, apart from the partitions that ask; two copies; a lost history is reported and counted as one reaction, on top of the count in non-volatile memory if there is a copy; ECC of the RAM (AoU-01). Not covered: a fault that destroys both copies at every reset |

## 8 Mapping to ISO 26262-6

### 8.1 Mechanisms for error detection and error handling (7.4.12, 7.4.13)

| Standard mechanism | Used as |
|---|---|
| Range checks of input and output data | SM-13, parameter checks of the API |
| Plausibility check | counter, index and state code plausibility (SM-05, SM-12, SM-13) |
| Detection of data errors | CRC (SM-03), multiple storage (SM-12), signature (SM-09) |
| External monitoring facility | assumed: watchdog / program flow monitoring of the calling tasks (AoU-15); on TC3xx used by SM-19 for the tasks that carry the safe state request |
| Temporal monitoring | SM-07 |
| Diverse redundancy in the design | CRC and MAC on authenticated channels; table CRC verified against bit-wise CRC in test |
| Access violation control | SM-01, SM-10, SM-16, SM-17, API access check |
| Deactivation to reach a safe state | SM-14, SM-15, SM-18, SM-19; kept over a reset by SM-20 |
| Static recovery | scrubbing of published indices (SM-11); re-synchronisation of the counter |
| Graceful degradation | per channel and per partition containment; decision by the application |
| Access permission management | SM-01 |

### 8.2 Unit design principles (Table 6, ASIL D)

| Principle | Status |
|---|---|
| One entry and one exit point in functions | fulfilled |
| No dynamic objects or variables | fulfilled |
| Initialisation of variables | fulfilled, all contexts set by `ShM_Init` |
| No multiple use of variable names | fulfilled (`-Wshadow` is an error) |
| Avoid global variables or justify their usage | no global variable in the stack; `ShM_Config` is a constant |
| Restricted use of pointers | pointers only to configured objects and caller buffers; no pointer arithmetic except array indexing; no function pointers |
| No implicit type conversions | fulfilled (`-Wconversion -Wsign-conversion` are errors) |
| No hidden data flow or control flow | fulfilled; no macros with side effects, no `setjmp`, no callbacks |
| No unconditional jumps | fulfilled |
| No recursions | fulfilled |

### 8.3 Verification methods

See [06_Verification_Report.md](06_Verification_Report.md) for Tables 4, 7, 8 and 9 with the
status of each method.
