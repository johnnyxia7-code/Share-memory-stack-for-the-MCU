# ShM – Cybersecurity Concept

Covers ISO/SAE 21434:2021 clause 15 (threat analysis and risk assessment, at component level),
clause 9.5 (cybersecurity concept) and clause 10.4.1 (design) for the Shared Memory Manager.
ShM is developed as a component out of context (6.4.5); the assumptions in chapter 2 and in
[05_Safety_and_Security_Manual.md](05_Safety_and_Security_Manual.md) have to be validated by the
integrator against the item level TARA. Target assurance level: CAL 4.

## 1 Assets

| ID | Asset | Property to protect | Why it matters |
|---|---|---|---|
| A1 | Data in a channel (payload) | integrity, authenticity, freshness, availability; confidentiality where the data requires it | safety relevant commands and states cross partitions here |
| A2 | Shared control data (index, head, tail, sequence lock) | integrity, availability | steers what the peer reads or writes |
| A3 | Private contexts (counters, indices, reception state) | integrity | hold the replay and sequence reference |
| A4 | Configuration (access matrix, addresses, key slots, protection level) | integrity | defines who may do what |
| A5 | MAC keys | confidentiality, controlled use | basis of authenticity |
| A6 | ShM code and its control flow | integrity | performs every check |
| A7 | Safety and security events | integrity, availability | basis for detection and response (clause 8) |

## 2 Trust model and attacker model

Trust decreases from top to bottom. A component may rely on everything above it.

| Level | Component | Assumed |
|---|---|---|
| 0 | HSM, secure boot, protected debug interface | trusted (AoU-09, AoU-12) |
| 1 | Privileged code: OS kernel, MPU configuration, `ShM_Init` context | trusted, authenticated by secure boot |
| 2 | ASIL partitions without external interface | may be faulty, not assumed malicious |
| 3 | Partitions with external interfaces (connectivity, diagnostics) | may be fully compromised |

| Attacker | Capability | In scope |
|---|---|---|
| AT1 | Arbitrary code execution in one level 3 partition, unprivileged (remote exploit of a protocol stack). Can call the ShM API with any arguments and access memory as far as the MPU allows. | yes – primary |
| AT2 | As AT1, in a level 2 partition. | yes |
| AT3 | Can write to shared RAM outside the API and the MPU rules for a limited time: wrong MPU configuration, vulnerability in a privileged driver, DMA capable peripheral, debug access during development. | yes |
| AT4 | Physical access with fault injection (voltage or clock glitch) against the verification path. | partly – hardening only |
| AT5 | Persistent privileged control over the receiving partition, the OS or the HSM; key extraction from the HSM. | no – outside the component, covered at item level |

## 3 Threat scenarios and risk treatment

Impact is assumed for the worst channel (a safety relevant command, for example a torque request);
the integrator rates the impact per channel. Feasibility follows the attack potential approach of
ISO/SAE 21434 Annex G in four classes. "Before" is the feasibility with only the MPU in place.

| ID | STRIDE | Threat scenario | Attacker | Impact (assumed) | Feasibility before | Controls | Feasibility after | Residual |
|---|---|---|---|---|---|---|---|---|
| T01 | S | Compromised partition calls `ShM_Write` on a channel it does not own | AT1 | severe (S) | high | SC-01, SC-02 | very low | none: rejected and reported |
| T02 | T | Message in a foreign writer area is modified in memory, CRC adjusted | AT3 | severe (S) | medium | SC-02, SC-03 (on `SHM_SEC_MAC` channels), SC-10 | very low on authenticated channels | CRC-only channels: accepted risk, to be limited to channels inside one trust level (AoU-16) |
| T03 | T | Authentic message recorded and written back later, in the same or a later power cycle | AT3 | severe (S) | medium | SC-04 (counter with epoch under the MAC) | very low | none |
| T04 | S/T | Compromised legitimate writer sends well-formed, authentic, malicious content | AT1 | major–severe | high | none in ShM; SC-10 for anomalies | high | **accepted at component level:** the reader application must check range and plausibility of content from a lower trust level (AoU-08) |
| T05 | T | Writer changes data between check and use in the reader (TOCTOU, double fetch) | AT1 | severe (S) | high | SC-05 | very low | none: single fetch, verification on private copy |
| T06 | T/E | Crafted length or index makes a higher-trust reader or writer overrun a buffer or access foreign memory | AT1 | severe (S) | high | SC-05, SC-06 | very low | none: all values bounded, addresses from private data |
| T07 | D | Writer toggles the sequence lock or publishes continuously so that readers never obtain a snapshot | AT1 | moderate (O) | high | SC-06, SC-10 | high (own channel only) | channel of the attacker becomes unavailable; detected by timeout; no effect on other channels or on execution time bounds |
| T08 | D | Reader of a queue manipulates the tail to block or confuse the writer | AT1 | moderate (O) | high | SC-06 | high (own channel only) | writer gets `SHM_E_FULL` / `SHM_E_PROTOCOL` immediately; never blocks |
| T09 | I | Partition without a reader role reads channel data; residual data of earlier use is read | AT1 | moderate (P/F) | medium | SC-02, SC-07 | very low | data is in clear text for authorised readers by design |
| T10 | E | Attacker re-initialises ShM to reset counters, clear data or change protection | AT1 | severe (S) | medium | SC-09, SC-04 (epoch) | very low | none |
| T11 | T/E | Access matrix or addresses are changed at run time; protection level of a channel is downgraded from MAC to CRC | AT3 | severe (S) | low | SC-12 (ROM, no negotiable field in the header: the receiver's configuration alone decides), secure boot (AoU-12) | very low | none |
| T12 | S | Non-writer partition asks the HSM to generate a tag for a channel | AT1 | severe (S) | high | SC-11 | very low | relies on the key usage policy of the HSM (AoU-09) |
| T13 | T | Glitch skips a verification step or flips a result so that a forged message is accepted | AT4 | severe (S) | low | SC-08 | very low | single-fault hardening only; multi-fault and laser attacks need hardware countermeasures |
| T14 | R | Attack attempts stay unnoticed | all | major | high | SC-10 | low | depends on IdsM integration and monitoring process |
| T15 | T | Counter is driven to its end to force a wrap and re-use of counter values | AT1 | major | very low | SC-04 (2^40 messages per epoch, stop at exhaustion; 2^24 epochs) | very low | none |
| T16 | I | Timing of the tag comparison leaks the correct tag byte by byte | AT1 | major | low | SC-08 (constant time comparison in the crypto service) | very low | port requirement (AoU-09) |
| T17 | T | Trip counter in data flash is set back, then messages of an earlier trip are replayed | AT3 who can also write the data flash: programming or debug interface, or code execution in the partition that runs Fee and the flash driver | severe (S) | low | records with CRC detect accidental change only; debug and flash access locked (AoU-12, AoU-T08); MAC key still needed to forge new content | low | accepted for the Fee based storage, see below. Removed by keeping the counter in the HSM |
| T18 | E | A partition uses the MAC job of another partition to generate tags | AT1 | severe (S) | medium | job bound to key, partition and direction in the port (IR-005); key slot policy of the HSM (AoU-T06) | very low | depends on the access restriction of the crypto stack |
| T19 | T | Data is changed in the PduR or its users after ShM verified it | AT1 in the PduR partition | per channel | medium | none in ShM: outside its protection boundary | medium | ASIL or security relevant data is read with `ShM_Read` directly or is end-to-end protected above the PduR (AoU-T11) |
| T20 | D | Provisioning routine is called in the field to disturb the counter | AT2 | moderate | low | provisioning refuses if a valid record exists (IR-014); access restricted (AoU-T08) | very low | none |
| T21 | D | A compromised partition asks for the safe state of the ECU at every start until the ECU is locked; with the copy of the history in non-volatile memory the lock outlasts the supply | AT1 in a partition with `ecuReaction` | major (availability; the direction is safe) | high | none against the request, which is the purpose of the mechanism; `ecuReaction` per partition; count and cause on record; the attacker cannot write the history or unlock | high for such a partition | accepted per partition: the alternative is a reset loop for as long as the attack lasts. Ends with a workshop erase (IR-038) |
| T22 | T | The history is erased, or its copy in the data flash destroyed or replaced by a record without reaction, to release a locked ECU without repair | tester with access to the diagnostic routine; AT3 who can also write the data flash | moderate: every run still ends in the safe state, the limit starts from zero | low | routine in a trusted context only, access control of the Dcm (AoU-T27), every erase reported as security event (IR-038); data flash access locked (AoU-T08, AoU-T26); a missing copy and a copy with a wrong MAC are told in the status, the second as security event (IR-039); with `nvFailClosed` a start without authentic copy is locked (IR-040) | low; very low for the data flash path with `nvFailClosed` | the example sets `nvFailClosed`, which closes the data flash path except for T24; without it a copy that is not authentic counts as no history, by design. The tester path remains with either setting |
| T23 | T, D | A record that says the reset limit is reached is written into the data flash to lock the ECU until a workshop visit | AT3 who can also write the data flash | major (availability; the direction is safe) | low | MAC of the HSM over the record with a key used for nothing else (IR-039): a record without the key is not used and reported; data flash access locked (AoU-T08) | very low for a forged record; low for the lock as such | with `nvFailClosed`, as in the example, the same attacker locks the ECU by destroying the block instead, without any key: accepted against T22. The direction is safe; it costs availability until the erase routine has run. The repetition of the read at the start (IR-042) gives no second try for a forged record: an answer "not authentic" of the HSM is final, only an error of the Csm or of the NVRAM Manager is repeated, and at most 7 times. The wait before a repetition (IR-043) is bounded as well (1000 ms): whoever can make the read or the HSM fail at a start delays that start by at most 7 s and does not block it |
| T24 | T | An older authentic record of the same ECU, read from the data flash before (for example count 0), is written back to release a lock; or a record of another ECU with the same key | AT3 who can read and write the data flash | moderate, as T22 | low | data flash access locked (AoU-T08); key individual per ECU (AoU-T28) | low | not closed: the MAC proves the origin of a record, not that it is the newest. Needs a monotonic counter in the HSM or storage of the record in the HSM |

With the controls in place no scenario remains with both severe impact and medium or higher
feasibility, except T04, which no transport mechanism can solve and which is handed over as an
explicit requirement to the receiving application, and T19 for data that is routed through the
PduR, which is handed over in the same way (AoU-T11). T17 … T24 belong to the integration for AURIX
TC3xx and AUTOSAR ([07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md)).

## 4 Cybersecurity controls

| ID | Control | Implementation | Requirements |
|---|---|---|---|
| SC-01 | Caller identification by the OS and access matrix check in every service | `ShM_Prv_Enter`, `ShM_Prv_FindReader`, `ShM_Port_GetCallerPartition` | CSR-001 |
| SC-02 | Hardware enforced least privilege: writer R/W, readers R, default deny; supervised cyclically | `ShM_Prv_MemProt`, `ShM_Port_MemProtApply/Verify` | CSR-002 |
| SC-03 | AES-128 CMAC, 128-bit tag, over data id, length, counter and payload, computed in the HSM, one key per channel | `ShM_Proto_Protect/Verify`, `ShM_Port_MacGenerate/Verify` | CSR-003 |
| SC-04 | Anti-replay: 64-bit counter under the MAC = monotonic epoch (24 bit) + message number (40 bit); strictly increasing per reader; no start without a valid epoch; stop at exhaustion | `ShM_Prv_CheckCounter`, `ShM_Init`, `ShM_Port_GetEpoch` | CSR-004 |
| SC-05 | Untrusted input handling: single fetch, bounds check, copy to private memory, verify the copy | `ShM_Chan_Fetch*`, `ShM_Proto_LoadHeader` | CSR-005, CSR-006 |
| SC-06 | Bounded execution and memory safety independent of shared memory content; no cross-partition lock | `ShM_Chan`, configuration limits | CSR-007 |
| SC-07 | Zeroisation of shared areas at init and de-init, of the output buffer on rejection | `ShM_Prv_ResetArea`, `ShM_Prv_Accept` | CSR-008 |
| SC-08 | Fault injection hardening: result and state codes with Hamming distance ≥ 12, flow signature before a positive result is released, redundant private state, constant time tag comparison | `ShM_Types.h`, `ShM_Proto_Verify`, port | CSR-011 |
| SC-09 | Privileged life cycle: init and de-init only from a trusted context | `ShM_Init`, `ShM_DeInit`, `ShM_Port_IsTrustedContext` | CSR-010 |
| SC-10 | Security event reporting with channel and class | `ShM_Port_ReportEvent` | CSR-012 |
| SC-11 | Keys only inside the HSM; key usage policy binds "generate" to the writer and "verify" to the readers | port / HSM configuration | CSR-009 |
| SC-12 | Immutable link-time configuration in ROM, covered by secure boot, validated at start, signature checked cyclically | `ShM_Lcfg`, `ShM_CfgChk` | CSR-013 |

### 4.1 Choosing the protection level of a channel

| Channel crosses … | Example | Level |
|---|---|---|
| no trust boundary (both ends level 2, same supplier and integrity) | ASIL D monitor ↔ ASIL D control | `SHM_SEC_CRC` is sufficient for safety; `SHM_SEC_MAC` if AT3 is relevant for the item |
| a trust boundary, higher trust reads | connectivity → safety | `SHM_SEC_MAC`, plus content validation in the reader (T04) |
| a trust boundary, lower trust reads | safety → connectivity | `SHM_SEC_CRC`; `SHM_SEC_MAC` if the reader forwards the data as authentic |
| carries a safety relevant command | torque request | `SHM_SEC_MAC` |

### 4.2 Security events

| ShM event | Meaning for security monitoring | Suggested IdsM handling |
|---|---|---|
| `SHM_EVT_ACCESS_VIOLATION` | a partition tried an operation outside its role, or init from an untrusted context | report immediately, no filter |
| `SHM_EVT_AUTH_FAIL` | forged or modified message on an authenticated channel | report immediately |
| `SHM_EVT_REPLAY` | old message presented again | report immediately |
| `SHM_EVT_PROTOCOL` | manipulated index | report, threshold 1 |
| `SHM_EVT_INTEGRITY`, `SHM_EVT_SEQUENCE` | corruption or loss; may be random hardware faults | aggregate with threshold, also Dem |
| `SHM_EVT_MEMPROT`, `SHM_EVT_GUARD`, `SHM_EVT_CTRL_SCRUB` | isolation weakened or memory overwritten | report immediately, also Dem |
| `SHM_EVT_TIMEOUT`, `SHM_EVT_CRYPTO` | possible denial of service | aggregate, also Dem |
| `SHM_EVT_INTERNAL_FAULT` | internal inconsistency, possible fault injection | report immediately, also Dem |

The integration for AURIX TC3xx raises two security events of its own from trusted code:
`ShM_HistoryErased` for every accepted erase of the history of the ECU reaction (IR-038), and
`ShM_HistoryForged`, once per start, for a stored history record with a wrong MAC (IR-039).

## 5 Key management concept

- One AES-128 key per authenticated channel. Keys are never shared between channels or directions.
- Keys are stored and used only inside the HSM. ShM passes a key slot number, never key material.
- Key usage policy: the writer partition may generate, reader partitions may verify. This removes
  the weakness of a symmetric scheme in which every verifier could also forge (T12).
- Keys are ECU individual, provisioned in the secured production environment and replaceable through
  the key management of the vehicle manufacturer. ShM needs no change for key updates.
- The initialisation epoch comes from a monotonic counter that an attacker of class AT1–AT3 cannot
  reset (HSM counter or authenticated NVM). The integration for AURIX TC3xx stores it as a trip
  counter in data flash through Fee, in the structure of the AUTOSAR SecOC freshness counters. The
  records are not authenticated: an attacker with write access to the data flash (T17) can set
  the counter back. This is acceptable only together with locked debug and programming access
  and a memory stack that level 3 partitions cannot use for these blocks (AoU-T08).
  2^24 initialisations are available; at exhaustion ShM refuses to start, which must be handled as an end-of-life condition of the counter.
- The copy of the history of the ECU reaction (TC3xx integration) has a key of its own, used
  by two jobs only: generation by the trusted task of the monitor, verification by the start-up
  code. No partition of level 2 or 3 may use the generate job. The key is ECU individual, so
  that a record of one ECU is not authentic in another one (T24).
- NIST SP 800-38B recommends not to process more than 2^48 message blocks with one AES key. A
  1 kHz channel with 64-byte messages uses about 2^38 blocks in 8000 operating hours; the
  integrator checks this budget for its rates and sizes and plans a key update if it can be
  exceeded.

## 6 Design rules against common weaknesses

| Weakness (CWE) | Rule in ShM |
|---|---|
| CWE-119/125/787 out-of-bounds access | lengths and indices from outside are bounded before use; slot addresses from private indices modulo the validated depth |
| CWE-367 time-of-check time-of-use, CWE-1037 double fetch | every shared word is loaded once; checks run on the private copy |
| CWE-294 capture-replay | counter with epoch under the MAC |
| CWE-345 insufficient verification of authenticity | MAC covers channel identity, length, counter and payload |
| CWE-667/833 locking problems, deadlock | no lock exists |
| CWE-400/835 resource exhaustion, infinite loop | all loops statically bounded |
| CWE-226 sensitive information not removed | zeroisation at init, de-init and on rejection |
| CWE-208 timing discrepancy | constant time tag comparison |
| CWE-1319/1332 fault injection | distance coded results, flow signature, redundant state |
| CWE-269 improper privilege management | init / de-init need a trusted context; services run unprivileged |

## 7 Open points for the item level

- Confirm the assumed impact ratings and the attacker model in the item TARA and rate each channel.
- Confidentiality by encryption is not provided. If a channel carries secrets that authorised
  readers of the same area must not all see, split the channel or encrypt in the application.
- Vulnerability management and incident response (clauses 8 and 13) are organisational processes of
  the integrator; ShM supplies events and a software bill of materials consisting of this
  repository only (no third party code in the stack).
- Penetration testing and fuzzing on the target are not yet done, see
  [06_Verification_Report.md](06_Verification_Report.md).
