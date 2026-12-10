# Transient recorder (draft v0.1)

Status: **draft for review**. Items marked **[OPEN]** need a decision; the
proposed default is given so implementation can start.

A "scope in the firmware": record a few signals at the rate of the fastest
control ISR for about 1 s, started from outside (CANopen later, SCI now), then
upload the frozen buffer to a host GUI and plot it.

## 1. Data path

```
 CPU1                                            CPU2                    Host
 ┌──────────────────────────────┐   IPC         ┌───────────────────┐   ┌───────────┐
 │ control ISR (10 kHz)         │  ctrl2com.rec │ comm task (1 ms)  │   │ GUI       │
 │  Transient Recorder block    │──────────────▶│  object dictionary│◀─▶│  start    │
 │   capture  → buffer (int16)  │   (1 ms)      │  REC_* keys / OD  │SCI│  status   │
 │   readout  → chunk[64]       │               │                   │CAN│  upload   │
 │                              │◀──────────────│                   │   │  plot     │
 │  command (start/abort/offset)│  com2ctrl.rec └───────────────────┘   └───────────┘
 └──────────────────────────────┘
```

1. The host writes **START**. CPU2 forwards it to CPU1 in `com2ctrl.rec`.
2. The recorder (in the control ISR) records `Depth` samples of `N` channels
   and goes to **DONE**. The buffer is now frozen.
3. The host polls the state. When it is DONE, the host reads the metadata
   (channels, depth, sample period, full scale) and uploads the buffer.
4. Upload is **pulled by the host**: CPU2 asks CPU1 for the chunk at a word
   offset (`com2ctrl.rec.readOffset`), CPU1 copies 64 words of the buffer into
   `ctrl2com.rec.chunk`, CPU2 answers the host from that chunk. CPU2 never
   holds the whole buffer.

This follows the requested path ISR → main loop → IPC → comm → host: the ISR
fills the buffer and the chunk, the 1 ms task on CPU1 posts the chunk over IPC
(same `Interprocess Data Write` as the rest of `ctrl2com`).

Alternative **[OPEN]**: put the buffer in a GSx RAM block that CPU2 can read
directly (the non-owner core has read access to GSx), and send only the state
over IPC. This needs no chunk copy and is faster, but it needs a custom linker
file and a fixed address in both projects. Proposal: start with the chunk path,
it works with the existing IPC blocks and the default blockset linker file.

## 2. The component

One reusable block, **Transient Recorder**, in the Simulink library
`control/subsystems/TransientRecorderLib.slx` (built by
`control/scripts/build_transient_recorder_lib.m`). It runs inside the ISR that
produces the signals, so recording is sample-exact with the control loop.

| Port | Direction | Type | Description |
|---|---|---|---|
| `signals` | in | `single[N]` | Signals to record, in physical units |
| `command` | in | `Bus: TrecCommand` | From CPU2 via IPC |
| `status` | out | `Bus: TrecStatus` | To CPU2 via IPC |

Mask parameters (not tunable, they size the buffer):

| Parameter | Default (voltage loop) | Description |
|---|---|---|
| `NumChannels` | 2 | `N`, 1..8 |
| `Depth` | 10000 | Samples per channel |
| `Decimation` | 1 | Record every k-th call (longer window, same memory) |
| `StorageType` | `int16` | `int16` (1 word, scaled by `FullScale`) or `single` (2 words, IEEE float) |
| `FullScale` | `[50 20]` | Physical value per channel that maps to int16 32767 (int16 only) |
| `CallPeriod` | `VoltageControl_ts` | Period of the calling ISR, s (only for metadata) |

Window length = `Depth * Decimation * CallPeriod` = 10000 × 1 × 100 µs = 1.0 s.

### 2.1 States

| Value | State | Meaning |
|---|---|---|
| 0 | IDLE | After reset or ABORT. Buffer content undefined. |
| 1 | RECORDING | Writing samples; `sampleCount` counts up. |
| 2 | DONE | `Depth` samples recorded, buffer frozen, upload allowed. |

- START in any state starts a new recording (count = 0).
- ABORT in any state → IDLE.
- Recording does not depend on the output being on: the host can record a
  switch-on transient by sending START and then ENABLE.
- **[OPEN]** Pre-trigger and internal triggers (e.g. a protection trip or a
  level crossing). The design allows them later: an ARMED state that records
  into the buffer as a ring, and a trigger that stops it after the post-trigger
  samples. Not in this draft.

### 2.2 Commands over a latest-value channel

`com2ctrl` is a latest-value IPC channel, so a command is an edge, not a level:

```
TrecCommand
  cmd        uint16   0 = none, 1 = START, 2 = ABORT
  cmdSeq     uint16   CPU2 increments it for every new command
  readOffset uint32   word offset of the requested chunk (multiple of 64)
```

CPU1 executes `cmd` once when `cmdSeq` changes. The value seen at the first
ISR call after reset is taken as "already done", so a stale command in message
RAM does not start a recording.

### 2.3 Status and chunk

```
TrecStatus                          (words)
  state        uint16                1
  numChannels  uint16                1
  storageType  uint16                1   0 = int16, 1 = single
  sampleCount  uint32                2   samples per channel recorded so far
  depth        uint32                2
  samplePeriod single                2   s, = CallPeriod * Decimation
  fullScale    single[8]            16   per channel, unused entries 0
  chunkBegin   uint32                2   word offset of chunk, 0xFFFFFFFF = none
  chunk        uint16[64]           64   raw buffer words
  chunkEnd     uint32                2   same as chunkBegin when consistent
                                   ---
                                    93 words (+1 alignment)
```

- Buffer layout: interleaved by sample, value `i*N + c` = sample `i` of
  channel `c`; the buffer and the chunk are raw 16-bit words.
  - int16: one word per value. Physical value = `raw / 32767 * fullScale[c]`,
    saturated to ±32767.
  - single: two words per value, low word first (IEEE float32 little-endian,
    as on the C28x and the host). Offsets are in words, so a 64-word chunk
    holds 32 values.
- The ISR copies a chunk only in DONE and only when `readOffset` changes, so
  at most one 64-word copy per IPC period.
- **Consistency:** the chunk is written by the ISR and read by the lower
  priority 1 ms task (and then by CPU2) in address order. `chunkBegin` before
  and `chunkEnd` after the data work like a seqlock: CPU2 accepts a chunk only
  if `chunkBegin == chunkEnd == requested offset`, otherwise it asks again in
  the next period.
- Words beyond `N * Depth` in the last chunk are 0.

### 2.4 Memory and timing on the F28379D (Project A)

- Buffer: `N * Depth` int16 words, in the model's DWork (`.ebss`). The blockset
  linker file puts `.ebss` in `RAMGS_DATA`, which is 0x7000 = 28672 words for
  a flash build of CPU1 (0x5000 for a RAM build). 2 × 10000 = 20000 words fit
  next to the rest of the model data: the CPU1 build of this branch uses
  0x5102 = 20738 of 28672 words of `RAMGS_DATA`. 3 channels for 1 s at 10 kHz
  (30000 words) do not fit without a custom linker file.
- `N * Depth` must be ≤ 32767: on the C28x `int` has 16 bits and the
  generated code indexes the buffer with it. The mask checks this. A larger
  buffer needs a custom linker file anyway (and the GSx variant of §1).
- Storage type per instance. int16 with a full scale per channel halves the
  memory compared with `single`; the ADC has 12 bits, so int16 loses nothing
  for measured signals. `single` stores the values unchanged (no full scale
  to choose) but needs 2 words per value: with the default linker file
  2 channels fit for 0.5 s at 10 kHz, or 1 s with Decimation 2.
  **[OPEN]** Which one for the voltage loop instance (int16 for now), or a
  custom linker file that gives CPU1 more GSx RAM for single at 1 s / 10 kHz.
- ISR load per call: N float→int16 conversions (scale, clamp, round) and
  stores, plus copying the status bus (incl. the 64-word chunk) to the block
  output. The chunk copy (64 words) runs
  at most once per ms. To be measured on target (ISR time, Phase 8).

## 3. Communication (CPU2)

The recorder is reached through the same "object dictionary" key table as the
rest of the protocol (`doc/sci_protocol.md` §5), so SCI now and CANopen later
use the same entries.

### 3.1 SCI keys (now)

| Key | Name | Access | Type | Description |
|---|---|---|---|---|
| `0x0010` | REC_CONTROL | R/W | uint32 | Write 1 = START, 2 = ABORT. Read: last command. |
| `0x0011` | REC_READ_OFFSET | R/W | uint32 | Word offset for REC_DATA. Write 0 before an upload. |
| `0x0110` | REC_STATE | R | uint32 | 0 IDLE, 1 RECORDING, 2 DONE |
| `0x0111` | REC_SAMPLE_COUNT | R | uint32 | Samples per channel recorded |
| `0x0112` | REC_NUM_CHANNELS | R | uint32 | N |
| `0x0113` | REC_DEPTH | R | uint32 | Samples per channel |
| `0x0114` | REC_SAMPLE_PERIOD | R | float32 | s |
| `0x0115` | REC_STORAGE_TYPE | R | uint32 | 0 = int16, 1 = single |
| `0x0118`..`0x011F` | REC_FULL_SCALE_0..7 | R | float32 | Full scale of channel 0..7 |
| `0x0120` | REC_DATA | R | uint32 | Two raw buffer words at REC_READ_OFFSET (low half = word k, high half = word k+1). int16 storage: two values; single storage: one float32 value. Advances REC_READ_OFFSET by 2. |

New NACK codes: 5 = not allowed in this state (REC_DATA while not DONE),
6 = **busy, retry** (the chunk for this offset is not on CPU2 yet; CPU2 has
already asked CPU1 for it, retry after ~2 ms).

Throughput: one 12-byte request and response per 4 data bytes. At 115200 baud
that is about 2 KB/s, so 40 KB (2 × 10000 samples) take ~20 s. Good enough for
a debug interface. Decided (2026-12-10): ~20 s over SCI is acceptable, no
block-read command; CANopen will be the fast path.

### 3.2 CANopen mapping (later, AGENTS.md §3.5)

Manufacturer-specific objects, same meaning as the SCI keys:

| Index | Sub | Name | Type | Access |
|---|---|---|---|---|
| 0x2200 | 1 | Control | UNSIGNED16 | rw |
| 0x2200 | 2 | State | UNSIGNED16 | ro, TPDO-mappable |
| 0x2200 | 3 | SampleCount | UNSIGNED32 | ro |
| 0x2200 | 4 | NumChannels | UNSIGNED16 | ro |
| 0x2200 | 5 | Depth | UNSIGNED32 | ro |
| 0x2200 | 6 | SamplePeriod | REAL32 | ro |
| 0x2200 | 7 | StorageType | UNSIGNED16 | ro |
| 0x2201 | 1..8 | FullScale | REAL32 | ro |
| 0x2202 | 0 | Data | DOMAIN | ro, SDO block upload |

- START = SDO download of 1 to 0x2200:1 (or an RPDO, if the trigger must be
  time-exact with other nodes **[OPEN]**).
- State in a TPDO on change, so the host does not need to poll.
- Data: one SDO **block upload** of the whole buffer (`N * Depth * 2` bytes
  for int16, `N * Depth * 4` bytes for single, little-endian, interleaved). The stack's domain read callback pulls
  64-word chunks through the same `readOffset`/`chunk` mechanism. Expected
  ~30–50 KB/s at 1 Mbit/s, i.e. about 1 s for 40 KB.

## 4. Host GUI

`tools/python` (labpsu_sci) gets a recorder panel:

1. **Start** → WRITE REC_CONTROL = 1.
2. Poll REC_STATE / REC_SAMPLE_COUNT (progress bar).
3. On DONE: read REC_NUM_CHANNELS, REC_DEPTH, REC_SAMPLE_PERIOD,
   REC_FULL_SCALE_c; WRITE REC_READ_OFFSET = 0; READ REC_DATA until
   `N * Depth` words are read (retry on NACK 6).
4. Scale, de-interleave, plot over time (one trace per channel), export CSV.

The upload and scaling live in a transport-independent class
(`recorder.py`), so the CANopen host side reuses it with an SDO block upload.

## 5. Voltage loop instance (this branch)

`LabPSU_CPU01/Voltage Control` (10 kHz ISR) records:

| Ch | Signal | Full scale |
|---|---|---|
| 0 | Output voltage measurement (`measurement`, today from the simulated plant `simV`) | 50 V |
| 1 | Voltage loop output = current reference (`ctrlOut`) | 20 A |

Decided (2026-12-10): these two signals for now. With the default linker
file there is room for 2 channels at 1 s, or e.g. 4 channels at 0.5 s.

## 6. Project B (CCS, C++03), later

Same interface, so the host and CPU2 do not care which project runs:

- `app::TransientRecorder` (CPU1) behind `app::ITransientRecorder`
  (`record(const float*)`, `onCommand(const TrecCommand&)`, `status()`), buffer
  as a static array with `#pragma DATA_SECTION(".trec_buffer")` in GSx RAM.
- `TrecCommand`/`TrecStatus` as PODs in `ccs/common/shared_types/` with
  `STATIC_ASSERT_SIZE_WORDS`, carried by `ipc::Mailbox`.
- Mock and host unit tests per AGENTS.md §5.

## 7. Open points (summary)

1. Storage type of the voltage loop instance: int16 at 1 s (now), single at
   0.5 s, single at 1 s with Decimation 2, or single at 1 s / 10 kHz with a
   custom linker file (§2.4).
2. Pre-trigger and internal triggers (later).
3. Time-exact start via RPDO/SYNC on CANopen.

Decided (2026-12-10): chunks over the IPC blocks (§1), the direct GSx read
is not pursued for now. The block supports int16 and single storage.

Decided (2026-12-10): voltage loop instance records Vout and the current
reference (§5); SCI upload speed (~20 s for 1 s of data) is acceptable.
