# LabPSU SCI tool

PC tool for the CPU2 SCI protocol in [`doc/sci_protocol.md`](../../doc/sci_protocol.md):
12-byte frames `A5 5A | command | key | value | 5A A5`, little-endian.

- UART settings: port, baud rate, data bits, parity, stop bits, response
  timeout and retries.
- Key table: read/write every key from §5, shows the last value and the
  acknowledge (READ_RESP / WRITE_ACK / NACK with error text / TIMEOUT).
- Raw frame: send any command/key/value, with a hex preview.
- Log: timestamped TX/RX frames with decoded text and hex bytes, plus
  timeouts, unexpected frames and discarded bytes.
- Polling of the measurement keys at a fixed interval.
- Built-in simulator (`<simulator>` port) that answers like CPU2, for trying
  the tool without hardware.

## Run

Needs [uv](https://docs.astral.sh/uv/). From this folder:

```sh
uv run labpsu-sci                       # pick the port in the GUI
uv run labpsu-sci --port /dev/ttyACM0   # preselect a port (COM5 on Windows)
uv run labpsu-sci --sim                 # preselect the simulator
```

On Linux the user needs access to the serial device (group `dialout` or
`uucp`, depending on the distribution).

## Transient recorder

`labpsu-scope` (class `ScopeMonitor`) sets up the recorder, waits for the
recording, fetches the data slices one by one and writes a CSV file:

```sh
uv run labpsu-scope --port COM5 --channel 1 --channel 2/2 --trigger 1 --level 2.5
uv run labpsu-scope --sim --channel 1     # no trigger: record at once
```

`2/2` is channel 2 with downsample factor 2. The serial port can only be used by
one program, so disconnect the GUI first.

`scope_plot.py` plots a recording in Jupyter with zoom and pan. It needs
`matplotlib` and nothing else from this package, so it can be copied next to a
notebook and used with data read over CANopen (`doc/scope_canopen.md`):

```python
%matplotlib tk
import scope_plot
fig = scope_plot.plot(words, names={1: "DC link voltage"})
```

`%matplotlib tk` opens a window. `%matplotlib widget` (needs `ipympl`) does the
same inside the notebook.

## Tests

```sh
uv run pytest
```

## Layout

| File | Contents |
|---|---|
| `src/labpsu_sci/protocol.py` | Frame, commands, keys, value encoding, frame assembler (sliding window, §7.2) |
| `src/labpsu_sci/transport.py` | Serial link thread: one request at a time, waits for the matching response |
| `src/labpsu_sci/simulator.py` | Simulated CPU2 behind a `serial.Serial`-like interface |
| `src/labpsu_sci/scope_monitor.py` | `ScopeMonitor`: control and download of the transient recorder |
| `src/labpsu_sci/scope_plot.py` | Plot of a recording for Jupyter |
| `src/labpsu_sci/gui.py` | Dear PyGui front end |

When keys or commands change in `doc/sci_protocol.md`, update `KEYS` /
`Command` in `protocol.py`. The simulator limits (30 V, 5 A, 10 Ω load) are
placeholders until §9 defines the real ones.
