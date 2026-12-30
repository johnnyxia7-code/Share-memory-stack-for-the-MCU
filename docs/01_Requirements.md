# ShM – Requirements Specification

| | |
|---|---|
| Element | Shared Memory Manager (ShM) for multi-core automotive microcontrollers |
| Development approach | Safety Element out of Context (ISO 26262-10:2018, clause 9) and component out of context (ISO/SAE 21434:2021, 6.4.5) |
| Target integrity | ASIL D (ISO 26262), CAL 4 (ISO/SAE 21434 Annex E) |
| Document status | Draft 0.1 – not yet reviewed, see [06_Verification_Report.md](06_Verification_Report.md) chapter 6 for open work |

Clause and table numbers refer to ISO 26262:2018 and ISO/SAE 21434:2021. They were written from
working knowledge of the standards and must be checked against the licensed text during the
confirmation review.

## 1 Purpose and scope

ShM exchanges data between software partitions of **one** microcontroller through RAM that both
sides can see. A partition is an OS-Application or a core with its own memory protection set.
Typical users are a safety monitor, a control application and a connectivity stack that run on
different cores with different ASILs and different trust levels.

In scope:

- management of statically configured shared memory areas and their access rights,
- transport of data over these areas (state semantics and queue semantics),
- detection of every communication fault of ISO 26262-6 Annex D,
- protection against a compromised partition that tries to corrupt, forge or replay data or to
  disturb other partitions through the shared memory.

Out of scope (assumed from the environment, see [05_Safety_and_Security_Manual.md](05_Safety_and_Security_Manual.md)):

- the MPU driver, the OS, the hardware security module and their qualification,
- key provisioning, secure boot, debug port protection,
- the reaction of the application to an invalid signal (substitute value, degradation, safe state),
- encryption of the exchanged data (confidentiality is provided by read permissions only),
- communication between different ECUs.

## 2 Context

```mermaid
flowchart LR
    subgraph MCU["Multi-core MCU (lockstep cores, ECC RAM, MPU, HSM)"]
        subgraph P0["Partition SAFETY - core 0 - ASIL D"]
            A0[Safety monitor] --> S0[ShM]
        end
        subgraph P1["Partition CTRL - core 1 - ASIL D"]
            A1[Control application] --> S1[ShM]
        end
        subgraph P2["Partition COM - core 2 - QM, lower trust"]
            A2[Connectivity / diagnostics] --> S2[ShM]
        end
        SHM[("Shared RAM areas<br/>one owner per area<br/>MPU enforced")]
        S0 <--> SHM
        S1 <--> SHM
        S2 <--> SHM
        HSM["HSM / HSE<br/>keys, AES-CMAC"]
        S0 -. MAC .-> HSM
        S1 -. MAC .-> HSM
        S2 -. MAC .-> HSM
    end
    EXT["Vehicle network,<br/>backend, tester"] <--> A2
```

The external interface of the ECU is attached to the least trusted partition. This is the entry
point of the attacker model in [04_Cybersecurity_Concept.md](04_Cybersecurity_Concept.md).

## 3 Assumed top-level requirements

Because ShM is developed out of context, the requirements of the item are assumed. The integrator
has to confirm that they match the real technical safety concept and cybersecurity concept.

| ID | Assumed requirement | Source |
|---|---|---|
| TSR-A1 | Data exchanged between partitions shall not be used by an ASIL D receiver if it is corrupted, outdated, repeated, lost, reordered, inserted or from the wrong sender. | ISO 26262-6 Annex D.2.4 |
| TSR-A2 | A fault of one partition shall not corrupt memory of, or block the execution of, another partition. | ISO 26262-6 Annex D.2.2, D.2.3 |
| TSR-A3 | Faults shall be detected and signalled within the fault tolerant time budget given to the communication path (assumed: 10 ms detection for a 1 ms channel). | assumed FTTI allocation |
| CSG-A1 | The integrity and authenticity of safety relevant data crossing a trust boundary inside the ECU shall be protected. | assumed cybersecurity goal |
| CSG-A2 | A compromised lower-trust partition shall not gain influence on higher-trust partitions beyond the content of the channels it legitimately writes. | assumed cybersecurity goal |
| CSG-A3 | The availability of safety functions shall not be reduced by a compromised partition through the shared memory. | assumed cybersecurity goal |

## 4 Functional requirements

| ID | Requirement | Verification |
|---|---|---|
| FR-001 | ShM shall provide a **state channel**: one writer, up to 8 readers, each read returns the most recently published value ("last is best"). | TC-06, TC-23, TC-37 |
| FR-002 | ShM shall provide a **queue channel**: one writer, one reader, first-in first-out, a full queue refuses new messages instead of overwriting. Order and content shall be kept when the internal ring position wraps (after 2^32 messages); for this the depth of a queue is a power of two. | TC-17, TC-23, TC-37 |
| FR-003 | All memory shall be allocated statically by configuration. ShM shall not use dynamic memory. | inspection |
| FR-004 | No ShM service shall block or wait for another partition. The execution time of every service shall have a static upper bound. | TC-12, TC-23, inspection |
| FR-005 | A channel shall carry messages of variable length from 1 byte up to its configured capacity (maximum 4000 bytes). | TC-06, TC-17 |

## 5 Software safety requirements (ASIL D)

| ID | Requirement | Annex D fault | Mechanism | Verification |
|---|---|---|---|---|
| SSR-001 | Every shared area shall have exactly one partition with write access. ShM shall request write access for the owner, read access for its configured peers and no access for anybody else, and shall not start if this cannot be established. | memory: access to memory of another element | SM-01 | TC-04, TC-07, TC-21 |
| SSR-002 | ShM shall detect corruption of a message with a Hamming distance of at least 6. | corruption | SM-03 | TC-01, TC-09, TC-18 |
| SSR-003 | ShM shall detect a message that belongs to another channel. | masquerade, incorrect addressing, insertion | SM-04 | TC-10 |
| SSR-004 | ShM shall detect repeated, lost and reordered messages. | repetition, loss, incorrect sequence | SM-05 | TC-13, TC-18 |
| SSR-005 | ShM shall detect that no valid message was received within the configured timeout. A detected timeout shall last until the next accepted message, also when the tick counter wraps in between. | delay, loss, blocked channel | SM-07 | TC-14 |
| SSR-006 | ShM shall never deliver a message that is a mixture of two writes. | memory: inconsistent data | SM-02 | TC-12, TC-23 |
| SSR-007 | ShM shall deliver data to the application only together with the result "verified". In every other case the output buffer shall contain no message data and the result shall name the reason. | all | SM-14 | TC-06, TC-09, TC-16 |
| SSR-008 | A partition that stops, restarts or runs wild shall not block, delay beyond a static bound, or crash a ShM service called by another partition. | timing: blocking, deadlock, livelock | SM-02, SM-13 | TC-11, TC-12, TC-23 |
| SSR-009 | ShM shall treat every value read from shared memory and every caller argument as unchecked input and shall never use it to form an address or a length without a range check. | memory: corruption | SM-13 | TC-08, TC-10, TC-11, TC-19, TC-37 |
| SSR-010 | ShM shall check the complete configuration at start-up and shall refuse to start with an invalid configuration. The check includes that no private object (module state, endpoint context) lies in a shared area. | systematic configuration fault | SM-08 | TC-05, TC-22, TC-37 |
| SSR-011 | ShM shall detect a change of the configuration at run time. The configuration shall be constant data without any run-time pointer to it. | memory: corruption | SM-09 | TC-05, TC-20 |
| SSR-012 | Safety relevant private variables shall be stored redundantly. State and result codes shall differ from each other in at least 12 bits. | memory: corruption | SM-12 | TC-02, TC-20 |
| SSR-013 | ShM shall cyclically verify the effective memory protection, the guard words around each area and the published control words. | memory: access violation, corruption | SM-10, SM-11 | TC-11, TC-19, TC-21, TC-40, TC-41 |
| SSR-014 | On an internal inconsistency ShM shall enter a latched FAULT state for the affected partition in which no data is delivered or published, and shall leave it only by a privileged re-initialisation. Other partitions shall not be affected. | – | SM-14 | TC-04, TC-20, TC-22 |
| SSR-015 | The function that releases a message as "verified" shall check that all verification steps were executed. | control flow fault | SM-06 | analysis (see 06, chapter 4) |
| SSR-016 | Every detected fault shall be reported to the diagnostic event handler with channel and fault class. | – | – | TC-07, TC-14 |
| SSR-017 | After initialisation all shared areas and contexts shall be in a defined state; a reader shall get "no data" until the first message was written. | memory: uninitialised data | SM-08 | TC-04, TC-06 |
| SSR-018 | Message number and ring position of a queue endpoint shall be checked against each other in every service. If a service was terminated between the two updates (difference of exactly one step), the next service of the endpoint shall restore the consistency without loss, repetition or reordering of a message and shall report it. Every other difference is an internal inconsistency (SSR-014). | timing and execution: terminated execution; memory: corruption | SM-12 | TC-20 |
| SSR-019 | For every partition it shall be configured whether a deviation of its effective memory protection is only reported, or also puts the partition into the latched FAULT state of SSR-014 in the function call that detects it. ShM shall provide a service with which a supervision outside the stack puts the calling partition into that state; a caller that is no partition shall be rejected and reported. | memory: access violation | SM-15 | TC-21, TC-41, TC-42 |

## 6 Cybersecurity requirements

| ID | Requirement | Control | Verification |
|---|---|---|---|
| CSR-001 | Only the configured writer shall be able to write a channel and only configured readers shall be able to read it. The identity of the caller shall be taken from the OS or hardware, never from an argument. | SC-01 | TC-07 |
| CSR-002 | Access to shared memory shall follow least privilege and default deny, enforced by hardware. | SC-02 | TC-21, integration test on target |
| CSR-003 | For channels marked as crossing a trust boundary ShM shall protect authenticity and integrity with AES-128 CMAC (128-bit tag) computed in the HSM. | SC-03 | TC-03, TC-15, TC-16, TC-18 |
| CSR-004 | ShM shall reject replayed messages, including messages recorded before a reset or power cycle. The freshness value shall be a 64-bit counter covered by the tag, built from a monotonic initialisation epoch (24 bit) and a message number (40 bit), that never repeats during the life of the ECU. Without a valid epoch ShM shall not start. | SC-04 | TC-04, TC-13, TC-15 |
| CSR-005 | Data from shared memory shall be fetched exactly once and validated before use (no double fetch). | SC-05 | TC-08, TC-10, TC-19, inspection |
| CSR-006 | All verification shall be done on a private copy so that data cannot be changed between check and use. | SC-05 | TC-12, inspection |
| CSR-007 | A compromised partition shall not be able to make a ShM service of another partition loop, block, overflow a buffer or access memory outside the configured areas. | SC-06 | TC-12, TC-19, sanitizer run |
| CSR-008 | Shared areas shall be cleared at initialisation and de-initialisation. Rejected data shall be erased from the output buffer. | SC-07 | TC-04, TC-09 |
| CSR-009 | Keys shall never be present in ShM, in shared memory or in application RAM. MAC generation for a channel shall be bound to its writer partition by the key usage policy of the HSM. | SC-11 | TC-15 (policy model), integration |
| CSR-010 | Initialisation and de-initialisation shall only be possible from a privileged trusted context. | SC-09 | TC-04 |
| CSR-011 | The verification path shall be hardened against single fault injection (instruction skip, data glitch): distance coded results, flow signature, constant time tag comparison. | SC-08 | TC-02, analysis |
| CSR-012 | Access violations, authentication failures, replay and protocol violations shall be reported as security events. | SC-10 | TC-07, TC-15, TC-19 |
| CSR-013 | The configuration (access matrix, addresses, key slots) shall be immutable at run time. | SC-12 | TC-05, inspection |

## 7 Non-functional requirements

| ID | Requirement | Verification |
|---|---|---|
| NFR-001 | C99/C11 subset, MISRA C:2012 with documented deviations only. | static analysis |
| NFR-002 | No recursion, no function pointers, no dynamic memory, one exit point per function. | static analysis, inspection |
| NFR-003 | Cyclomatic complexity per function not above 15. | metric (measured maximum: 15) |
| NFR-004 | Statement and branch coverage 100 % by requirement based tests, MC/DC 100 % (ISO 26262-6 Table 9, ASIL D). Not covered code needs a written rationale. | coverage (see 06) |
| NFR-005 | Hardware independent core. All hardware, OS and crypto dependencies behind `ShM_Port.h`. | inspection |
| NFR-006 | Compatible with the AUTOSAR Classic layering as a complex driver (naming, main function, Dem / IdsM / Csm mapping). | inspection |

## 8 Integration requirements: AURIX TC3xx, AUTOSAR Classic OS, HSM, Fee, PduR

These requirements apply to the target port in `port/tc3xx/`, to the freshness value manager and
the PduR adapter in `bsw/`. The design is in
[07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md). The test cases named here run
on a PC against mocks of the AUTOSAR modules; verification on the target is open for every one of
them.

| ID | Requirement | Refines | Verification |
|---|---|---|---|
| IR-001 | The port shall take the identity of the caller from the OS (`GetApplicationID`) and map it to a partition through constant configuration. An OS-Application that is not configured, or no OS-Application, shall give "invalid partition". | CSR-001 | TC-24 |
| IR-002 | The port shall report a trusted context only while the CPU is in supervisor mode, read from the processor status word. | CSR-010 | TC-24 |
| IR-003 | The tick shall be one read of a free running 32-bit window of the system timer. | SSR-005 | TC-25 |
| IR-004 | The atomic load and store of the port shall be one aligned 32-bit access each, with a synchronisation of the data accesses of the core (DSYNC) before a load and after a store. | SSR-006 | TC-25 |
| IR-005 | The MAC shall be computed and verified by the crypto service manager with a job that is configured for exactly this key, this calling partition and this direction. Without such a job, on any error of the service and on a tag of another length than 128 bit the port shall report a crypto failure. A tag shall count as verified only if the service positively confirms it. | CSR-003, CSR-009 | TC-26, TC-35 |
| IR-006 | The port shall refuse a shared area that is not word aligned, that lies in a cached or core local address segment or whose configured protection registers do not hold the expected value. | SSR-001, SSR-013 | TC-27 |
| IR-007 | The port shall verify with the OS that every configured task and ISR of a partition has exactly the access its role requires on an area: read and write for the owner, read only for a peer. A partition without a configured task or ISR shall count as not verified. | SSR-001, SSR-013 | TC-27, TC-36 |
| IR-008 | The port shall provide a check of the complete access matrix: for every area and every partition the access is as configured, and a partition without relation to the channel has no write access and, if read isolation is configured, no read access. The check shall include the private objects of the stack (module state of every partition, context of every endpoint): the owner can write them and no other partition can. | SSR-001, CSR-002 | TC-28, TC-35, TC-36 |
| IR-009 | Reporting an event shall only store it in private memory of the caller and shall not call a diagnostic module. A separate, non safety function shall forward stored events with partition and channel to Dem and IdsM. An event of a partition without storage shall be dropped without any other effect. | SSR-016, CSR-012, SSR-008 | TC-29, TC-35 |
| IR-010 | The trip counter shall be read from non-volatile memory at start-up, incremented, stored and read back before it is used. It shall be strictly greater than at every earlier start. It shall be handed out as epoch for one initialisation only; a further initialisation needs a new trip counter. | CSR-004 | TC-30, TC-34 |
| IR-011 | The trip counter shall be kept in two records with a check value so that the loss or corruption of one record, including an interrupted write, does not lower or lose the counter. If only one valid record is found, the lost record may have held the value that was used last: the counter shall then continue two above the valid record. | CSR-004 | TC-30 |
| IR-012 | Without a trip counter that was stored and read back successfully the port shall return no epoch, so that ShM does not start (fail closed). This includes: no valid record, memory error, exhausted counter, corrupted RAM copy. | CSR-004, SSR-014 | TC-31, TC-34 |
| IR-013 | Waiting for the non-volatile memory shall be bounded. A job that does not end in time shall be cancelled and treated as a memory error. | FR-004 | TC-31 |
| IR-014 | Provisioning shall write the first records only if no valid record exists. | CSR-004 | TC-31 |
| IR-015 | `ShM_Transmit` shall write the PDU to the channel configured for its id and shall return `E_NOT_OK` without any other effect for an unknown id, a missing pointer, and every result of `ShM_Write` other than success. | NFR-006 | TC-32 |
| IR-016 | The PduR adapter shall indicate a received PDU to the PduR only after ShM verified it, only for PDUs of the calling partition and for at most the configured number of PDUs per channel and call. | SSR-007, FR-004 | TC-33 |
| IR-017 | A transmit confirmation shall be given once per accepted PDU, also when several PDUs are accepted between two calls of the main function, from the main function of the same partition, and only where configured. | NFR-006 | TC-32 |
| IR-018 | With the port, the freshness value manager and the stack together, a message recorded before a restart shall be rejected after the restart, and a start-up without a usable trip counter shall leave every partition without data exchange. | CSR-004 | TC-34 |
| IR-019 | The port shall provide a check that reads the memory protection registers of the core for the calling task or ISR (protection enable, active protection set, its read and write enables, the bounds of the enabled ranges) and compares what they allow with the configuration: the caller can read and write every byte of the areas it owns and of its own private objects; it can read every byte of the areas of its peers and write none; it can write no byte of any other area and of any foreign private object and, if read isolation is configured, read no byte of an area it has no relation to. A deviation shall be reported as memory protection event that names the channel. | SSR-001, SSR-013 | TC-38, TC-39 |
| IR-020 | When a partition that the MPU confines verifies its own grants from user mode, the port shall compare the memory protection registers of the core for that area in addition to the query of the OS. | SSR-013 | TC-40 |
| IR-021 | The check of IR-019 shall fail if the memory protection is switched off, if the active protection set does not exist, if the caller runs in supervisor mode or if the address range of an object cannot be evaluated. For a caller that is no partition, or a partition configured as trusted, it shall return "not applicable" without an event. | SSR-013, CSR-010 | TC-35, TC-39 |
| IR-022 | When the register check of IR-019 or the trap test of IR-024 fails for a partition, the port shall apply the reaction configured for that partition (SSR-019) before the service returns. | SSR-019 | TC-35, TC-42, TC-44 |
| IR-023 | For every event that is configured for it, the port shall call a safe state callout of the integrator at the moment the event is detected, in the detecting context and with the partition concerned, without a call into a diagnostic module. Events of callers that are neither trusted nor a partition shall not be passed. | SSR-016, SSR-019 | TC-35, TC-42 |
| IR-024 | The port shall provide a trap test of the MPU for a partition in user mode: a probe task of the partition writes to a word that the partition must not access and, if configured, reads it. The test shall pass only if every access ended in the ProtectionHook, and the hook found the probe task of that partition with the access announced. It shall fail and report a memory protection event if an access was carried out, if the probe task did not run before the result is evaluated, if the hook was not reached or could not name the task, if the result is not stored consistently, or if no target is configured. Called in supervisor mode it shall fail; for a caller that is no confined partition with a trap test it shall return "not applicable" without an access. | SSR-013 | TC-35, TC-36, TC-43, TC-44 |
| IR-025 | The handler of the port for the ProtectionHook shall take a memory protection error for the trap test only if it was caused by the probe task of a partition, not by an ISR, while that partition announced the access; it shall then end only that task and report nothing. Every other memory protection error shall be reported as a memory protection event for the trusted context, shall request the safe state (IR-023) for the partition whose task or ISR caused it, and shall be answered with the reaction configured for that partition, or with the default reaction if the cause belongs to no partition. Other errors shall be answered with the default reaction without an event. | SSR-013, SSR-019 | TC-35, TC-45 |
| IR-026 | The ECU reaction of the port shall store a safe state request where the requesting context may write: in user mode in the private memory of the requesting partition, in supervisor mode for the partition concerned or, without partition, in memory of the monitor; the first cause shall be kept. A monitor in a trusted context shall, in its cycle that sees a request of trusted code or of a partition configured for the ECU reaction, raise the configured software alarm of the SMU and, if configured, command the fault signalling protocol. A request made in supervisor mode shall raise the alarm before the request returns. Nothing shall be written to the SMU in user mode, and storing a request shall call neither Dem nor the Watchdog Manager. | SSR-019 | TC-35, TC-46, TC-49 |
| IR-027 | The monitor shall take the alarm for raised only if the SMU is in the RUN or FAULT state, accepted every command, and shows the alarm in its alarm status. If that is not the case, or if the state of the monitor is not stored consistently, it shall request a watchdog reset from the Watchdog Manager in the same cycle; otherwise it shall request the reset when the configured number of cycles has passed since the reaction began, unless no reset is configured. The reaction shall be stored in memory that only trusted code can write, shall be repeated in every cycle, and shall end only with a new initialisation. | SSR-019 | TC-35, TC-46, TC-47 |
| IR-028 | A partition configured for the ECU reaction shall report its checkpoint to the Watchdog Manager in every call of the alive service unless a request of that partition is stored. The monitor shall report its own checkpoint only in supervisor mode and only in a cycle without request and without reaction. Every content of a request other than the idle pattern shall count as a request. | SSR-019 | TC-35, TC-48 |
| IR-029 | The ECU reaction shall be armed, and its requests withdrawn, in supervisor mode only. It shall arm nothing if the configured alarm number does not exist, and a monitor that was never armed shall count as a request. It shall be configurable per partition whether its requests lead to the ECU reaction or are stored only, and whether it reports a checkpoint. | SSR-019, CSR-010 | TC-35, TC-36, TC-49 |
| IR-030 | The ECU reaction shall keep a history in memory that only trusted code can write and that keeps its content over a warm reset: the number of starts in a row that ended in the reaction, the cause of the last one, and how far that reaction came. A run shall be counted once, however long its reaction lasts, and the count shall not wrap. The history shall be stored in two copies, each with a CRC, written one after the other, and it shall hold the new count before the alarm command of that reaction is written to the SMU. | SSR-019 | TC-35, TC-50, TC-51, TC-52 |
| IR-031 | If the history holds at least the configured number of starts when the ECU reaction is initialised, that start shall be locked, unless no limit is configured: the initialisation shall raise the software alarm and, if configured, command the fault signalling protocol before it returns, and shall return an error with which the start-up code does not start the data exchange. In a locked start the monitor shall repeat the alarm in every cycle, request no watchdog reset and report its checkpoint; the alive service shall report the checkpoint of every supervised partition; requests shall be neither stored nor counted. A locked start shall not change the count. | SSR-019 | TC-35, TC-50, TC-52 |
| IR-032 | The history in RAM shall be used only if a callout of the integration states that the memory kept its content since the previous run. Otherwise the initialisation shall discard it without looking at it, together with stored requests, so that without a copy in non-volatile memory (IR-035) a cold power-on ends a locked state. | SSR-019 | TC-35, TC-50, TC-52 |
| IR-033 | The count shall be cleared when the monitor has run the configured number of cycles without request since the start, unless healing is switched off; a shorter run without reaction shall leave it unchanged. The ECU reaction shall provide two services for supervisor mode only: one hands out, once per start, the count, the cause and the status found at that start and whether the start is locked, and only if the previous run ended in the reaction or the start is locked; the other erases the history, after which a reaction that is running counts as the first and a lock of the running start remains. | SSR-019, CSR-010 | TC-35, TC-51 |
| IR-034 | A damaged copy of the history shall be recognised by its identification and its CRC, and the other copy used; of two valid copies the one written first. If both are damaged after a warm reset, one reaction shall be assumed and reported with a cause of its own. A request of a partition configured for the ECU reaction that is still stored with the pattern of a request, after a run the monitor did not count, shall be counted at the start with its cause; any other content of a request shall not be counted. A monitor whose state is not stored consistently shall take the count from the history, or from zero if there is none, before it counts its reaction. The history shall not be changed by an initialisation that fails. | SSR-019 | TC-35, TC-36, TC-52 |
| IR-035 | If a block of the NVRAM Manager is configured for it, the ECU reaction shall keep a copy of the history in non-volatile memory: the count, the cause and whether the reaction began, with the identification and the CRC of IR-034 and the MAC of IR-039. Only the monitor, in a trusted context, shall request the write, in the cycle that finds the copy different from the history in RAM, and after everything else that cycle does, so that neither the count in RAM, the alarm nor the reset waits for the non-volatile memory. No request, hook or alive service shall call the NVRAM Manager. A write that cannot be signed (IR-039), fails or is refused shall be repeated at most three times for the same content. Without a configured block the history shall stay in RAM only. | SSR-019 | TC-35, TC-36, TC-53, TC-54 |
| IR-036 | The initialisation shall read the copy before it decides on the lock. After a start for which the callout of IR-032 states that the RAM lost its content, the count, the cause and the status of the copy shall be taken as the history, so that the count and a lock outlast a loss of the supply; without an authentic copy (IR-037, IR-039) the count shall be zero, unless IR-040 applies. After a warm start the history in RAM shall be used; if both of its copies are damaged, one reaction shall be added to the count of the authentic copy and reported with the cause of IR-034. | SSR-019 | TC-35, TC-50, TC-52, TC-53, TC-54 |
| IR-037 | The initialisation shall wait for the copy for at most the configured number of runs of the memory stack. A copy that was not read, was reported as failed by the NVRAM Manager in every attempt of the start (IR-042), does not carry the identification and the CRC, or is not authentic (IR-039) shall count as no history, and that shall be readable as a status until the next start. The image handed to the NVRAM Manager shall not be changed and no new job requested while a job of the block may be pending, including when the NVRAM Manager does not tell the result; after a job that was not the write of the image, the history shall be stored again. The status shall also tell that the copy is not yet up to date, and that it cannot be brought up to date: the attempts are used up, a job is pending longer than the configured number of cycles, or the history in RAM cannot be read. | SSR-019 | TC-54 |
| IR-038 | The port shall provide a routine for the diagnostic service RoutineControl that erases the history in RAM and, through the monitor, its copy. It shall work in a trusted context only, shall refuse with conditionsNotCorrect while the ECU reaction is running in an unlocked start, shall report every accepted erase to the integration for a security event, shall answer pending until the copy is erased and generalProgrammingFailure if it cannot be, and shall not erase again in a repeated call. A lock of the running start shall remain until the next reset. | SSR-019, CSR-010, CSR-012 | TC-35, TC-55, TC-61 |
| IR-039 | The copy of the history shall carry an AES-128 CMAC of 128 bits over identification, count, cause and status, generated and verified in the HSM through two synchronous Csm jobs; the key shall not be present in ShM. The monitor shall request the write of a record only after the HSM delivered its MAC in full length; a MAC that is not delivered shall count as a failed attempt of IR-035. The initialisation shall have the MAC of a copy verified whose identification and CRC fit, and shall use the copy only if the HSM confirms it. A copy whose MAC is wrong or cannot be verified shall count as no history (IR-037). A complete record with a wrong MAC shall be told apart in the status from a damaged or missing one, and the example integration shall report it as a security event once per start. Neither the count in RAM, the alarm nor the reset shall wait for the HSM. | SSR-019, CSR-009, CSR-012 | TC-56 |
| IR-040 | It shall be configurable that a start which has to rely on the copy, because the RAM lost its content or both copies in RAM are damaged, and which finds no authentic copy, is locked as in IR-031: the count shall be set to the limit and a cause of its own stored, so that the following starts are locked by an authentic record until the routine of IR-038 has run and the ECU was reset. A start that uses the history in RAM, and a start with an authentic copy, shall not be locked by this rule. Without a limit, without a block of the NVRAM Manager, or with the option switched off the rule shall have no effect. | SSR-019, CSR-012 | TC-58, TC-59, TC-60, TC-61 |
| IR-041 | The block of the copy shall be a redundant block of the NVRAM Manager, used through its read, write and status services only, without selection of one of its two NV blocks. The loss of one NV block, including by a write that a loss of the supply interrupts, shall leave a complete record: the previous one while the first NV block of the write is written, the new one afterwards. If both NV blocks are lost the copy shall count as no history (IR-037, IR-040). A record of one NV block that is not authentic shall not be replaced by this unit with the record of the other NV block. | SSR-019 | TC-57 (against a model of the redundant block) |
| IR-042 | The initialisation shall repeat the read of the copy, and with it the verification of its MAC, at most the configured number of times within one start, each time after the wait of IR-043, if the read request was not accepted, the read job ended with a failure, or the Csm returned an error for the verification. A read job that has not ended is given further attempts as IR-044 says. It shall not repeat after a job of the block that is pending before the first request (IR-037), after a NVRAM Manager that does not tell its state then, after a block reported as holding no data, and after a record that was read and does not carry the identification and the CRC or that the HSM answered as not authentic, including a success without result. The first authentic record shall be used as without a fault; if no attempt delivers one, IR-036, IR-037 and IR-040 shall apply unchanged. A start that needed a repetition shall tell it as a status until the next start, whatever the result. The number of repetitions shall be limited to 7; a larger value shall be refused as a configuration error before anything is read. | SSR-019 | TC-62, TC-58, TC-59, TC-63, TC-66 |
| IR-043 | Before each repetition of IR-042 the initialisation shall call a callout of the integration with the configured wait time in milliseconds: once per repetition, not before the first attempt, not after the last one, and not after a result that is not repeated. With a wait time of 0 the callout shall not be called. During the call only the read job of IR-044 may be pending. The wait time shall be limited to 1000 ms; a larger value shall be refused as a configuration error before anything is read or waited for. The callout of the example shall wait with a polled one-shot channel of the GPT driver, run the memory stack meanwhile, stop the channel, and return after a limited number of passes also if the timer does not count. | SSR-019 | TC-64, TC-58, TC-59, TC-65, TC-66 |
| IR-044 | If the read job of the copy has not ended within the configured number of steps of one attempt, the initialisation shall not request the block again and shall neither write to nor evaluate the image handed to the NVRAM Manager. Within the repetitions of IR-042, and after the wait of IR-043, the next attempt shall wait for the same job, again for at most the configured number of steps. If the job ends, its result shall be treated as that of the read job of that attempt: a record is verified, a failure is repeated by a new request if an attempt is left. If the job has not ended in the last attempt, the start has no authentic copy (IR-036, IR-040), and the monitor shall request nothing for the block until the job has ended (IR-037). The block shall be requested once per start as long as no job ended with a failure. | SSR-019 | TC-67, TC-66 |
