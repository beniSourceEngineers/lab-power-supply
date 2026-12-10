# Transient recorder (draft v0.2)

Status: **draft for review**. Items marked **[OPEN]** need a decision; the
proposed default is given so implementation can start.

A "scope in the firmware": record a few signals at the rate of the fastest
control ISR for about 1 s, started from outside (CANopen later, SCI now), then
upload the frozen buffer to a host GUI and plot it.

## 1. Data path

```
 CPU1                                  CPU2                      Host
 ┌───────────────────────────┐  IPC   ┌─────────────────────┐   ┌──────────┐
 │ control ISR (10 kHz)      │ status │ comm task (1 ms)    │   │ GUI      │
 │  Transient Recorder block │───────▶│ object dictionary   │◀─▶│  start   │
 │   capture → trecBuffer    │ (1 ms) │ REC_* keys / OD     │SCI│  status  │
 │                           │◀───────│                     │CAN│  upload  │
 │  command (start/abort)    │command │ REC_DATA: reads the │   │  plot    │
 └────────────┬──────────────┘        │ buffer directly ────┼─┐ └──────────┘
              │ trecBuffer in GSx RAM └─────────────────────┘ │
              └──────── owned by CPU1, read-only for CPU2 ◀────┘
```

1. The host writes **START**. CPU2 forwards it to CPU1 in `com2ctrl.rec`.
2. The recorder (in the control ISR) records `Depth` samples of `N` channels
   into its buffer and goes to **DONE**. The buffer is now frozen.
3. The host polls the state. When it is DONE, the host reads the metadata
   (channels, depth, sample period, storage type, full scale) and uploads the
   buffer.
4. **Only management goes over IPC** (decided 2026-12-10): command, state,
   metadata and the buffer address. The data itself does not: the buffer is in
   GSx RAM owned by CPU1, and CPU2 reads it **directly** at the address that
   CPU1 reports (`ctrl2com.rec.bufferAddress`). The non-owner core of a GSx
   block has read access (no write, no fetch), so CPU2 needs no copy and no
   chunk protocol.

Why it is safe without a seqlock: CPU2 reads only in DONE, when CPU1 no longer
writes the buffer. A START during an upload makes the data inconsistent; the
host reads REC_STATE before and after the upload (§4).

## 2. The component

One reusable block, **Transient Recorder**, in the Simulink library
`control/subsystems/TransientRecorderLib.slx` (built by
`control/scripts/build_transient_recorder_lib.m`). It runs inside the ISR that
produces the signals, so recording is sample-exact with the control loop.

| Port | Direction | Type | Description |
|---|---|---|---|
| `signals` | in | `single[N]` | Signals to record, in physical units |
| `command` | in | `Bus: TrecCommand` | From CPU2 via IPC |
| `status` | out | `Bus: TrecStatus` | To CPU2 via IPC (management only) |

Inside: a Data Store Memory `trecBuffer` (uint16 words, local to the block, so
several instances are possible) and the MATLAB Function `trecStep`. In
generated code `trecStep` takes the buffer address once through
`trec_address()` from `control/subsystems/trec_gsram.h`.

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
```

CPU1 executes `cmd` once when `cmdSeq` changes. The value seen at the first
ISR call after reset is taken as "already done", so a stale command in message
RAM does not start a recording.

### 2.3 Status (management)

```
TrecStatus                          (words)
  state         uint16               1
  numChannels   uint16               1
  storageType   uint16               1   0 = int16, 1 = single
  sampleCount   uint32               2   samples per channel recorded so far
  depth         uint32               2
  samplePeriod  single               2   s, = CallPeriod * Decimation
  fullScale     single[8]           16   per channel, unused entries 0
  bufferAddress uint32               2   address of trecBuffer (0 in simulation)
  bufferWords   uint32               2   buffer size in 16-bit words
                                   ---
                                    29 words (+ alignment)
```

- Buffer layout: interleaved by sample, value `i*N + c` = sample `i` of
  channel `c`; the buffer is raw 16-bit words.
  - int16: one word per value. Physical value = `raw / 32767 * fullScale[c]`,
    saturated to ±32767.
  - single: two words per value, low word first (IEEE float32 little-endian,
    as on the C28x and the host). Offsets are in words.

### 2.4 Memory and timing on the F28379D (Project A)

- Buffer: `N * Depth * words per value` words, in the model's DWork (`.ebss`). The blockset
  linker file puts `.ebss` in `RAMGS_DATA`, which is 0x7000 = 28672 words for
  a flash build of CPU1 (0x5000 for a RAM build). 2 × 10000 = 20000 words fit
  next to the rest of the model data: the CPU1 build of this branch uses
  0x5102 = 20738 of 28672 words of `RAMGS_DATA`. 3 channels for 1 s at 10 kHz
  (30000 words) do not fit without a custom linker file.
- `RAMGS_DATA` of CPU1 is 0xE000–0x14FFF (GS2–GS8), owned by CPU1 (GSxMSEL
  default), so CPU2 can read the buffer. CPU2 checks that the reported buffer
  lies in GS0–GS15 (0xC000–0x1BFFF) and answers NACK 6 otherwise. If a future
  linker file puts `.ebss` into LSx or Dx RAM (private to CPU1), the upload
  fails with NACK 6 instead of returning wrong data.
- **[OPEN]** Explicit placement: a fixed GSx block for the buffer with its own
  section would make the address independent of the rest of `.ebss`. It needs
  a custom linker file for Project A; not needed while the address is sent
  over IPC.
- `N * Depth` must be ≤ 32767: on the C28x `int` has 16 bits and the
  generated code indexes the buffer with it. The mask checks this. A larger
  buffer needs a custom linker file anyway.
- Storage type per instance. int16 with a full scale per channel halves the
  memory compared with `single`; the ADC has 12 bits, so int16 loses nothing
  for measured signals. `single` stores the values unchanged (no full scale
  to choose) but needs 2 words per value: with the default linker file
  2 channels fit for 0.5 s at 10 kHz, or 1 s with Decimation 2.
  **[OPEN]** Which one for the voltage loop instance (int16 for now), or a
  custom linker file that gives CPU1 more GSx RAM for single at 1 s / 10 kHz.
- ISR load per call: N float→int16 conversions (scale, clamp, round) or N
  float stores, plus the small status bus. No copy for the readout. To be
  measured on target (ISR time, Phase 8).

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
| `0x0120` | REC_DATA | R | uint32 | Two raw buffer words at REC_READ_OFFSET (low half = word k, high half = word k+1), read by CPU2 directly from CPU1's GSx RAM. int16 storage: two values; single storage: one float32 value. Advances REC_READ_OFFSET by 2. |

NACK codes: 4 = REC_DATA past the end, 5 = not allowed in this state
(REC_DATA while not DONE), 6 = buffer not readable by CPU2 (not in GSx RAM).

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
  for int16, `N * Depth * 4` bytes for single, little-endian, interleaved). The
  stack's domain read callback reads the words directly from the buffer
  address (as REC_DATA does). Expected
  ~30–50 KB/s at 1 Mbit/s, i.e. about 1 s for 40 KB.

## 4. Host GUI

`tools/python` (labpsu_sci) gets a recorder panel:

1. **Start** → WRITE REC_CONTROL = 1.
2. Poll REC_STATE / REC_SAMPLE_COUNT (progress bar).
3. On DONE: read REC_NUM_CHANNELS, REC_DEPTH, REC_SAMPLE_PERIOD,
   REC_STORAGE_TYPE, REC_FULL_SCALE_c; WRITE REC_READ_OFFSET = 0; READ
   REC_DATA until all buffer words are read.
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
  as a static array with `#pragma DATA_SECTION(".trec_buffer")` in a GSx block
  owned by CPU1, address published over IPC like in Project A.
- `TrecCommand`/`TrecStatus` as PODs in `ccs/common/shared_types/` with
  `STATIC_ASSERT_SIZE_WORDS`, carried by `ipc::Mailbox` (management only).
- Mock and host unit tests per AGENTS.md §5.

## 7. Open points (summary)

1. Storage type of the voltage loop instance: int16 at 1 s (now), single at
   0.5 s, single at 1 s with Decimation 2, or single at 1 s / 10 kHz with a
   custom linker file (§2.4).
2. Fixed GSx block for the buffer with a custom linker file (§2.4).
3. Pre-trigger and internal triggers (later).
4. Time-exact start via RPDO/SYNC on CANopen.

Decided (2026-12-10): only management over IPC; CPU2 reads the buffer
directly from CPU1's GSx RAM (§1). The block supports int16 and single
storage.

Decided (2026-12-10): voltage loop instance records Vout and the current
reference (§5); SCI upload speed (~20 s for 1 s of data) is acceptable.
