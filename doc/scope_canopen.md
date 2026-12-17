# Using the scope over CANopen

How a CANopen client (PC) records signals with the scope and reads the data.

The object indices and sub-indices depend on your object dictionary, so this
document uses the names of the objects. The sub-indices below are a suggestion.

## 1. Objects

All elements are `uint32`.

| Object | Sub | Element | Access | Values |
|---|---|---|---|---|
| trigger | 0 | | R/W | 1 = disarm, 2 = arm, 3 = force |
| triggerSettings | 1 | channel | R/W | 1 to 16 |
| | 2 | level | R/W | raw bits in the type of the channel, see step 1 |
| | 3 | edge | R/W | 0 = rising, 1 = falling, 2 = both |
| triggerState | 0 | | R | 1 = idle, 2 = armed, 3 = triggered (recording) |
| channelSettings | 1 | channel | R/W | 1 to 16, the channel that the next two belong to |
| | 2 | enable | R/W | 0 or 1 |
| | 3 | downSampleFactor | R/W | 0 to 65535, 0 = 1 |
| numberOfSlices | 0 | | R | size of the memory in slices, 256 today |
| dataIndex | 0 | | R/W | 0 to numberOfSlices - 1 |
| dataSlice | 1 to 16 | value[0] to value[15] | R | 8 records of 2 values |

Channels with a probe in `LabPSU_CPU01`, all `float32`, sampled every 0.1 ms:

| Channel | Signal |
|---|---|
| 1 | current reference |
| 2 | current measurement |
| 3 | voltage reference |
| 4 | voltage measurement |

## 2. Sequence for the client

### Step 1: set the triggerSettings

Write `channel`, `level` and `edge`. Skip this step if you only use force.

`level` has the type of the channel. For a `float32` channel, send the bits of
the float: 0.5 is `0x3F000000`, not 0 or 1.

The trigger fires when the value **crosses** the level. If the value is already
above the level when you arm, a rising edge comes only after it has been below.

### Step 2: set the channelSettings of every channel

There is one channelSettings object for all 16 channels. For each channel that
you want to record, write in this order:

1. `channel`
2. `enable` = 1
3. `downSampleFactor`

Also write `enable` = 0 for channels that you recorded before and no longer want.
Settings are kept until the next reset.

- The channel of the trigger must be enabled, otherwise arm is rejected.
- Only channels with a probe can be enabled.
- The downsample factor makes the recording longer. All channels cover the same
  time span and share the memory.

With the same factor on all channels, the recorded time is:

```
time = numberOfSlices * 8 / enabled channels * downSampleFactor * 0.1 ms
```

Example: 256 slices, 4 channels and factor 1 give 51 ms. Factor 100 gives 5.1 s.

### Step 3: set the trigger

Write `trigger` = 2 (arm) to wait for the trigger condition, or 3 (force) to
start recording at once. This applies the settings of steps 1 and 2 and **clears
the old data**.

### Step 4: wait until done

Read `triggerState` regularly, for example every 50 ms, until it is 1 (idle).

| triggerState | Meaning |
|---|---|
| 2 | armed, waits for the trigger condition |
| 3 | triggered, recording |
| 1 | done, the data can be read |

Use a timeout, because the trigger condition may never occur. After the timeout,
write `trigger` = 3 to record anyway, or 1 to stop.

### Step 5: read the data

1. Read `numberOfSlices` once.
2. For each index from 0 to `numberOfSlices - 1`:
   1. Write `dataIndex`. This loads the slice.
   2. Wait until the firmware has loaded the slice, for example 10 ms. This is
      only needed if the write is confirmed before the firmware has handled it.
   3. Read all 16 values of `dataSlice`.
   4. Stop if a record has ID 0. Everything after it is empty.

The data stays in the memory until the next arm or force, so it can be read again.

### Example

Record channels 3 and 4, triggered when the voltage measurement rises above 0.5:

```
write triggerSettings.channel          = 4
write triggerSettings.level            = 0x3F000000      (0.5)
write triggerSettings.edge             = 0               (rising)

write channelSettings.channel          = 3
write channelSettings.enable           = 1
write channelSettings.downSampleFactor = 1
write channelSettings.channel          = 4
write channelSettings.enable           = 1
write channelSettings.downSampleFactor = 1

write trigger = 2                                        (arm)

repeat every 50 ms: read triggerState, until it is 1

read numberOfSlices
for index = 0 to numberOfSlices - 1:
    write dataIndex = index
    read  dataSlice, 16 values
    stop if a record has ID 0
```

## 3. Decoding the data

A slice has 8 records. Each record is two values:

| Value | Content |
|---|---|
| value[0], [2], ... [14] | bits 31 to 24: channel ID, bits 23 to 0: time stamp |
| value[1], [3], ... [15] | the sample, raw bits in the type of the channel |

- The records of all channels are mixed, in the order of recording. Sort them by ID.
- One tick of the time stamp is 1.28 µs. It wraps about every 21 s, so add up the
  differences from record to record modulo 2^24.
- With arm, record 0 is the sample that fired the trigger.

`tools/python/src/labpsu_sci/scope_plot.py` decodes the data, checks it for old
records and plots it in Jupyter. The decoding in short:

```python
import struct

def decode(words):
    """words: the values of all slices in one list. Returns (channel, seconds, value)."""
    records, ticks, last = [], 0, None
    for head, raw in zip(words[::2], words[1::2]):
        channel, stamp = head >> 24, head & 0xFFFFFF
        if channel == 0:
            break
        if last is not None:
            ticks += (stamp - last) % (1 << 24)
        last = stamp
        value = struct.unpack("<f", struct.pack("<I", raw))[0]  # float32 channels
        records.append((channel, ticks * 1.28e-6, value))
    return records
```

## 4. Firmware side

Which function of `scope/ScopeServer.h` belongs to which object, on CPU2:

| Client access | Function |
|---|---|
| writes triggerSettings | `SCOPE_writeTriggerSettings(channel, level, edge)` |
| writes channelSettings | `SCOPE_writeChannelSettings(channel, enable, downsampleValue)` |
| writes trigger | `SCOPE_writeTrigger(value)` |
| reads triggerState | `SCOPE_readTriggerState(&value)` |
| reads numberOfSlices | `SCOPE_readNumberOfSlices(&value)` |
| writes dataIndex | `SCOPE_writeDataIndex(value)` |
| reads dataSlice | `SCOPE_readDataSlice(value)`, `value` has 16 elements |

- **Call `SCOPE_writeTrigger` only once for each write of the client, not in every
  step.** Each call with 2 or 3 starts again and clears the data.
- Call `SCOPE_writeChannelSettings` after each write to channelSettings. If it runs
  only once after several channels were written, only the last channel is set.
- After `SCOPE_writeDataIndex`, call `SCOPE_readDataSlice` before the client can
  read `dataSlice`. Otherwise it gets the previous slice.
- `SCOPE_step` must run cyclically, because it exchanges the data with CPU1.

### Errors

The write functions return 0 if the value was accepted. On an error nothing is
changed. Pass the error on to the client as an SDO abort, so that it notices.

| Return value | Meaning | Suggested SDO abort code |
|---|---|---|
| 0 | OK | |
| 4 | value out of range | `0x06090030` |
| 5 | not allowed in the current state | `0x08000022` |

Error 5 occurs in these cases:

- arm, and the trigger channel is not set or not enabled
- force while idle, and no channel is enabled
- enabling a channel without a probe
- writing dataIndex while the state is not idle

While the client writes channelSettings one element at a time, the new `channel`
is first combined with the old `enable`. This can give error 5 for a channel
without a probe, although the client wants to disable it. Writing `enable` = 0
next then works.
