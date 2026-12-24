# ShM – Software Architectural Design

Covers ISO 26262-6:2018 clause 7 (software architectural design) and clause 8 (unit design) for the
Shared Memory Manager, and ISO/SAE 21434:2021 clause 10.4.1 (design). Requirements are in
[01_Requirements.md](01_Requirements.md).

## 1 Design principles

| # | Decision | Reason |
|---|---|---|
| D1 | **One owner per area.** Every piece of shared RAM is written by exactly one partition. A queue needs two areas: slots and head belong to the writer, the tail belongs to the reader. | The MPU can then enforce the whole access matrix. No partition ever needs write access to memory that another partition relies on (spatial freedom from interference, least privilege). |
| D2 | **No lock across partitions.** State channels are wait-free for the writer, queue channels are lock-free; readers retry a bounded number of times. | A spinlock shared between ASIL D and QM code lets the QM side block the ASIL D side (temporal interference, denial of service). |
| D3 | **Private state is authoritative.** Each side keeps its own index and counter in private, redundant RAM. Shared control words are only publications for the peer. | A corrupted or manipulated shared word can never redirect the owner's memory accesses. |
| D4 | **Copy, then verify.** The reader copies header and payload into private memory with a single fetch and verifies the copy. | Removes time-of-check/time-of-use and double-fetch problems; a fault or an attacker cannot change data after the check. |
| D5 | **CRC for safety, MAC for security, both when needed.** | The CRC is computed in the ASIL D context of the receiver, so the safety argument does not depend on the integrity level of the HSM. The MAC adds what a CRC cannot give: resistance against intentional modification. |
| D6 | **Link-time configuration in ROM**, validated completely at start-up and re-checked by signature. | No pointer to the configuration exists in RAM; the access matrix cannot be altered at run time. |
| D7 | **Fail-silent.** Data leaves ShM only with the result "verified". Internal inconsistencies latch a FAULT state per partition. | The safe state of a communication service is "no data plus a clear indication". The application decides on the vehicle level reaction. |
| D8 | **Library in the caller's context.** ShM code runs unprivileged inside each partition. Only `ShM_Init` / `ShM_DeInit` need a privileged context. | No system call per message, no shared privileged data, and the MPU (not a software check) is the final authority on access. |

## 2 Static view

```mermaid
flowchart TB
    APP["Application software components<br/>(per partition)"]
    subgraph ShM["ShM - target independent, ASIL D"]
        API["ShM<br/>API, access control,<br/>module state, supervision"]
        CHAN["ShM_Chan<br/>state channel (double buffer + sequence lock)<br/>queue channel (SPSC ring)"]
        PROTO["ShM_Proto<br/>slot format, CRC, counter,<br/>MAC, flow signature"]
        CFG["ShM_CfgChk<br/>configuration rules,<br/>configuration signature"]
        CRC["ShM_Crc<br/>CRC-32/P4"]
    end
    LCFG[("ShM_Lcfg<br/>generated tables (ROM)")]
    subgraph PORT["ShM_Port - target specific"]
        P1["caller identity"]
        P2["atomic load / store"]
        P3["tick"]
        P4["MAC generate / verify"]
        P5["memory protection<br/>apply / verify"]
        P6["event report"]
    end
    APP --> API
    API --> CHAN --> PROTO --> CRC
    API --> CFG --> CRC
    API --> LCFG
    API --> PORT
    CHAN --> PORT
    PROTO --> PORT
    PORT --> OS["OS / MPU"] & HSM["Csm / HSM"] & DEM["Dem / IdsM"]
```

### 2.1 Software units

| Unit | File | Responsibility | ASIL | NLOC | max. v(G) |
|---|---|---|---|---|---|
| ShM | `src/ShM.c` | public API, caller identification and access control, per-partition state machine, sequence and timeout supervision, cyclic supervision, initialisation | D | 590 | 13 |
| ShM_Chan | `src/ShM_Chan.c` | wait-free state protocol, lock-free queue protocol, plausibility of peer indices | D | 159 | 15 |
| ShM_Proto | `src/ShM_Proto.c` | slot layout, serialisation, CRC and MAC protection and verification, logical flow signature | D | 151 | 13 |
| ShM_CfgChk | `src/ShM_CfgChk.c` | configuration rule check, configuration signature | D | 190 | 12 |
| ShM_Crc | `src/ShM_Crc.c` | CRC-32/P4 table implementation | D | 65 | 2 |
| ShM_Port | `include/ShM_Port.h` | abstraction of OS, MPU, HSM, time, atomics, event sink | D (interface), implementation by integrator | – | – |
| ShM_Lcfg | `config/example/` | configuration tables and memory objects | D (data) | – | – |
| ShM_Port_Tc3xx | `port/tc3xx/ShM_Port_Tc3xx.c`, `ShM_Tc3xx_Hw.h` | port for AURIX TC3xx with AUTOSAR OS and Csm (HSM); isolation check; event latch | D | 363 | 7 |
| ShM_FvM | `bsw/ShM_FvM.c` | trip counter (epoch) in data flash through Fee | security relevant, fails closed | 222 | 7 |
| ShM_PduR | `bsw/ShM_PduR.c` | lower layer communication interface for the AUTOSAR PduR | as the calling partition | 70 | 6 |

Totals: 59 functions, about 1200 non-comment lines, average cyclomatic complexity 4.7, about 12 kB
code on x86-64 at `-O2` (indicative only), no static RAM in the stack itself – all RAM is defined
by the configuration.

The last three units are the integration for one concrete platform. They are described in
[07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md) and add 44 functions and about
660 non-comment lines. The units above them do not depend on any platform.

### 2.2 Deployment and memory map

```mermaid
flowchart LR
    subgraph ROM["ROM - read / execute for all partitions"]
        CODE["ShM code"]
        TAB["ShM_Config tables"]
    end
    subgraph PRIV0["Private RAM partition A"]
        ST0["ShM_PartitionStateType"]
        W0["writer contexts"]
        R0["reader contexts"]
    end
    subgraph PRIV1["Private RAM partition B"]
        ST1["ShM_PartitionStateType"]
        W1["writer contexts"]
        R1["reader contexts"]
    end
    subgraph SH["Shared RAM"]
        WA["writer area of channel X<br/>A: read/write, B: read only"]
        RA["reader area of queue X<br/>B: read/write, A: read only"]
    end
    W0 --- WA
    R1 --- WA
    R1 --- RA
    W0 --- RA
```

| Memory object | Location | Partition A (writer) | Partition B (reader) | All others |
|---|---|---|---|---|
| ShM code, configuration | ROM | R/X | R/X | R/X |
| Contexts of A | private RAM of A | R/W | – | – |
| Contexts of B | private RAM of B | – | R/W | – |
| Writer area of a channel | shared RAM, own MPU region | R/W | R | – |
| Reader area of a queue | shared RAM, own MPU region | R | R/W | – |

### 2.3 Layout of an area

Unit: 32-bit words. All areas are word aligned; control fields are accessed as whole words, the
payload as bytes. No C structure is overlaid on shared memory, so padding and layout are not
compiler dependent.

| Word | State channel, writer area | Queue channel, writer area | Queue channel, reader area |
|---|---|---|---|
| 0 | guard low = `0x6B5A3C96 ^ dataId` | guard low | guard low |
| 1 | index of the published slot (0 or 1) | head, free running message count | tail, free running message count |
| 2 … | slot 0, slot 1 | slot 0 … slot depth-1 | – |
| last | guard high = `~guard low` | guard high | guard high |

Sizes: `SHM_STATE_AREA_WORDS(maxLen)`, `SHM_QUEUE_WAREA_WORDS(maxLen, depth)`,
`SHM_QUEUE_RAREA_WORDS` in `ShM_CfgTypes.h`.

### 2.4 Layout of a slot

| Word | Field | CRC | MAC | Meaning |
|---|---|---|---|---|
| 0 | seqlock | – | – | even: complete, odd: write in progress. Changes with every write. |
| 1 | magic | x | x | `0x53484D01`, layout version |
| 2 | dataId | x | x | identity of the channel |
| 3 | length | x | x | payload bytes, 1 … maxLen |
| 4 | counter low | x | x | 64-bit sequence / freshness counter: |
| 5 | counter high | x | x | bits 63…40 initialisation epoch, bits 39…0 message number starting at 1 |
| 6 | crc | – | – | CRC-32/P4 over words 1–5 (little endian) and payload |
| 7 | reserved | – | – | must be 0 |
| 8–11 | mac | – | – | AES-128 CMAC over words 1–5 and payload, zero on CRC-only channels |
| 12 … | payload | x | x | `ceil(maxLen / 4)` words |

## 3 Dynamic view

### 3.1 Module state per partition

```mermaid
stateDiagram-v2
    [*] --> UNINIT
    UNINIT --> RUN : ShM_Init() ok [trusted context]
    UNINIT --> FAULT : ShM_Init() memory protection failed or no valid epoch
    RUN --> FAULT : internal inconsistency detected
    RUN --> FAULT : memory protection deviates [SHM_REACTION_FAIL_SILENT]
    RUN --> FAULT : ShM_EnterSafeState()
    UNINIT --> FAULT : ShM_EnterSafeState()
    RUN --> UNINIT : ShM_DeInit() [trusted context]
    FAULT --> RUN : ShM_Init() ok [trusted context]
    FAULT --> UNINIT : ShM_DeInit() [trusted context]
```

`RUN → FAULT` is taken on a redundancy error of a private variable, an invalid state code, a
configuration signature mismatch, a flow signature error or exhausted message numbers. A
partition configured with `SHM_REACTION_FAIL_SILENT` also takes it when `ShM_MainFunction` (or, on
TC3xx, the register check or the trap test of the port) finds its memory protection deviating,
and any partition takes it for itself with `ShM_EnterSafeState()` (safety concept, chapter 4.1).

In `UNINIT` and `FAULT` every service returns `SHM_E_UNINIT` / `SHM_E_FAULT` and neither reads nor
writes shared memory. The state is kept per partition: a fault of partition A does not stop B.

### 3.2 Reception state per reader endpoint

```mermaid
stateDiagram-v2
    [*] --> NO_DATA : init
    NO_DATA --> VALID : message verified
    VALID --> VALID : message verified
    VALID --> ERROR : message rejected
    ERROR --> VALID : message verified
    NO_DATA --> ERROR : message rejected
    NO_DATA --> TIMEOUT : age > timeout
    VALID --> TIMEOUT : age > timeout
    ERROR --> TIMEOUT : age > timeout
    TIMEOUT --> VALID : message verified
```

### 3.3 State channel

```mermaid
sequenceDiagram
    participant W as Writer partition
    participant M as Shared area (writer owned)
    participant R as Reader partition
    Note over W: counter = counter + 1<br/>build header, CRC, optional MAC (private)
    W->>M: seqlock[inactive] = odd
    W->>M: header, MAC, payload into inactive slot
    W->>M: seqlock[inactive] = even
    W->>M: index = inactive slot (publish)
    R->>M: load index (single fetch, range check)
    R->>M: load seqlock (odd: retry)
    R->>M: copy header and payload to private memory
    R->>M: load index again, load seqlock again
    Note over R: unchanged: the copy was the published value<br/>changed: bounded retry, then SHM_E_BUSY
    Note over R: verify private copy: magic, dataId, length,<br/>CRC, MAC, flow signature, counter
    Note over R: SHM_E_OK and data, or error and erased buffer
```

Properties and their argument:

- **Writer is wait-free.** It only touches the slot that is not published; no reader can delay it.
- **No torn value.** The published slot is never written. A slot only changes after the index moved
  away from it, and every change alters its seqlock. The reader accepts a copy only if the index
  still names the slot *and afterwards* the seqlock still has the value seen before the copy. The
  later seqlock check proves that the content was unchanged up to and including the moment at which
  the slot was observed as published.
- **Values never go backwards.** The accepted copy was the published value at one instant inside the
  read call, and published counters only grow. (An earlier version of the protocol checked the
  seqlock only; the concurrency stress test found that a reader with a stale index could then
  accept a completed but not yet published slot and see the older published value afterwards.)
- **Reader is bounded.** At most `maxReadRetries` attempts, each O(length). A reader that preempts the
  writer on the same core always succeeds at the first attempt because the published slot is complete.
- **Dead writer.** If the writer stops inside a write, the published slot stays intact; readers keep
  getting "no new data" and the timeout supervision reports the loss.

### 3.4 Queue channel

```mermaid
sequenceDiagram
    participant W as Writer partition
    participant WA as Writer area (slots, head)
    participant RA as Reader area (tail)
    participant R as Reader partition
    W->>RA: load tail (single fetch)
    Note over W: used = head(private) - tail<br/>used > depth: SHM_E_PROTOCOL<br/>used == depth: SHM_E_FULL
    W->>WA: write slot[head mod depth]
    W->>WA: head = head + 1 (publish)
    R->>WA: load head (single fetch)
    Note over R: used = head - tail(private)<br/>used == 0: SHM_E_NO_NEW_DATA<br/>used > depth: SHM_E_PROTOCOL
    R->>WA: copy slot[tail mod depth] to private memory
    R->>RA: tail = tail + 1 (publish, slot consumed)
    Note over R: verify private copy, expected counter = last + 1
```

- Head and tail are free running 32-bit counters; "used" is computed modulo 2^32. A peer index that
  is corrupted or manipulated gives `used > depth` and is reported; it is never used as an address.
- The slot address comes from the private index of the caller modulo the validated depth, so every
  access stays inside the area for every possible content of shared memory.
- Counter and ring position advance in lock step. Each consumed slot advances the expected counter
  by one whatever it contained, so a lost, corrupted, duplicated or replayed message costs exactly
  one error and the stream continues.
- The lock step is an invariant that every service checks: the ring position equals the low 32 bits
  of the message number. The two values are stored one after the other. A service that is
  terminated in between (timing protection of the OS, partition stopped) leaves them exactly one
  step apart; the next service of the endpoint completes the step, reports `SHM_EVT_CTRL_SCRUB` and
  continues without losing or repeating a message. Any other difference is a corruption and leads
  to the FAULT state (SSR-018).
- The depth is a power of two. Only then `position mod depth` continues without a jump when the
  32-bit position wraps, so the ring keeps its order for any number of messages.
- A manipulated tail can make the queue look full or empty. This only affects the channel of the
  manipulating partition itself and never blocks the writer (it returns immediately).

### 3.5 Initialisation and supervision

`ShM_Init` (privileged, before the partitions start):

1. refuse if the context is not trusted,
2. check all configuration rules (`ShM_CfgChk_Validate`), touch nothing if one fails,
3. fetch the initialisation epoch (monotonic over the life of the ECU) and use it as the upper
   24 bits of all counters,
4. per channel: clear areas, write guard words, reset contexts, apply the memory protection grants,
5. per partition: store the configuration signature and set `RUN` (or `FAULT` if a grant failed
   or no valid epoch is available).

`ShM_MainFunction` (cyclic, in every partition, for its own endpoints only):

| Check | Reaction |
|---|---|
| configuration signature equals the stored reference | FAULT |
| redundancy and range of writer / reader contexts | FAULT |
| guard words of owned areas | event `GUARD` |
| published index equals the private index | repair, event `CTRL_SCRUB` |
| effective memory protection equals the configured grants | event `MEMPROT` |
| age of last valid reception | reception state `TIMEOUT`, event `TIMEOUT` |

## 4 Interfaces

### 4.1 API (`include/ShM.h`)

| Function | Caller | Purpose |
|---|---|---|
| `ShM_Init(void)` | trusted start-up code | validate, clear, protect, start |
| `ShM_DeInit(void)` | trusted shut-down code | stop and zeroise |
| `ShM_Write(channel, data, length)` | writer of the channel | publish state / enqueue message |
| `ShM_Read(channel, buffer, bufferSize, &length)` | reader of the channel | fetch and verify |
| `ShM_GetChannelState(channel, &state)` | reader of the channel | NO_DATA / VALID / TIMEOUT / ERROR |
| `ShM_GetState(void)` | any partition | UNINIT / RUN / FAULT |
| `ShM_EnterSafeState(void)` | any partition, for itself | latched FAULT: no data published or delivered until `ShM_Init` |
| `ShM_MainFunction(void)` | every partition, cyclic | supervision |

Return codes are listed in `include/ShM_Types.h`; the behaviour of the output buffer for each code
is specified at `ShM_Read`.

### 4.2 Port interface (`include/ShM_Port.h`)

The column "AUTOSAR mapping" is the general idea. The realisation for AURIX TC3xx differs in three
places for the reasons given in [07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md),
chapter 2: trusted context from the processor status word, tick from the system timer register,
and events latched instead of a direct call into Dem and IdsM.

| Function | Typical AUTOSAR mapping | Required integrity |
|---|---|---|
| `ShM_Port_GetCallerPartition` | `GetApplicationID()` | ASIL D, security relevant |
| `ShM_Port_IsTrustedContext` | start-up phase flag / trusted OS-Application | ASIL D, security relevant |
| `ShM_Port_GetTick` | `GetCounterValue()` | ASIL D |
| `ShM_Port_GetEpoch` | monotonic counter of the HSM or tamper protected boot counter in NVM | security relevant |
| `ShM_Port_AtomicLoad32` / `Store32` | compiler intrinsics with full barrier | ASIL D |
| `ShM_Port_MacGenerate` / `MacVerify` | `Csm_MacGenerate` / `Csm_MacVerify` (HSM) | security relevant, QM for safety (D5) |
| `ShM_Port_MemProtApply` / `MemProtVerify` | OS memory protection / MPU driver with register read-back | ASIL D, security relevant |
| `ShM_Port_ReportEvent` | `Dem_SetEventStatus`, `IdsM_SetSecurityEvent` | ASIL D (must not block) |

### 4.3 Configuration (`include/ShM_CfgTypes.h`)

| Parameter | Range | Meaning |
|---|---|---|
| `dataId` | 1 … 2^32-1, unique | channel identity inside CRC and MAC |
| `kind` | `SHM_KIND_STATE`, `SHM_KIND_QUEUE` | transport semantics |
| `sec` | `SHM_SEC_CRC`, `SHM_SEC_MAC` | protection level |
| `maxLen` | 1 … 4000 | payload capacity in bytes |
| `depth` | state: 2, queue: 1 … 1024, a power of two | number of slots |
| `timeoutTicks` | 0 = off | reception timeout |
| `maxDeltaCounter` | 0 = unlimited | state channel: tolerated counter gap |
| `maxReadRetries` | 1 … 16 | state channel: snapshot attempts |
| `keyId` | – | key slot of the crypto service |
| `writer`, `readers[]` | partition ids | access matrix |
| `writerCtx`, `readers[].ctx` | – | private context objects |
| `writerArea`, `readerArea` | – | shared areas |

## 5 Resource and timing properties

| Service | Complexity | Shared memory accesses | Loops |
|---|---|---|---|
| `ShM_Write` | O(length): 1 CRC pass over header + payload, 1 MAC if configured | 4 atomic stores, 1 atomic load (queue), length bytes | bounded by `maxLen` |
| `ShM_Read` state | O(retries × length) | 4 atomic loads per attempt | bounded by `maxReadRetries`, `maxLen` |
| `ShM_Read` queue | O(length) | 1 atomic load, 1 atomic store | bounded by `maxLen` |
| `ShM_MainFunction` | O(channels × readers) | 2–4 atomic loads per owned endpoint | bounded by configuration limits |
| `ShM_Init` | O(channels² × readers² + area size) | – | bounded by configuration limits |

Stack usage (GCC 13, x86-64, `-O2`, indicative): `ShM_Read` 160 bytes, `ShM_Chan_Write` 144 bytes,
`ShM_MainFunction` 96 bytes. No large local buffers exist; the payload is copied directly between
shared memory and the caller buffer.

Worst case execution time, stack usage and code size must be measured on the target
(ISO 26262-6 Table 7, resource usage evaluation), see [06_Verification_Report.md](06_Verification_Report.md).

## 6 Compliance with architectural design principles (ISO 26262-6 Table 3, ASIL D)

| Principle | Realisation |
|---|---|
| Appropriate hierarchical structure | five units in three layers, strictly downward dependencies (chapter 2) |
| Restricted size and complexity of components | largest unit 590 NLOC, maximum cyclomatic complexity 15 |
| Restricted size of interfaces | 7 API functions, 11 port functions |
| Strong cohesion within components | one responsibility per unit (table 2.1) |
| Loose coupling between components | units interact through `ShM_Prv.h` only, no global variables in the stack |
| Appropriate scheduling properties | non-blocking, statically bounded, no cross-partition lock |
| Restricted use of interrupts | none used, no interrupt lock taken |
| Appropriate spatial isolation | single-owner areas, MPU enforced, private contexts per partition |
| Appropriate management of shared resources | lock-free protocols with a proof argument and stress test (chapter 3) |
