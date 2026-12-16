"""Simulated CPU2 that answers like the firmware should (doc/sci_protocol.md).

Stands in for serial.Serial, so the GUI and the link can be used without
hardware. The limits below are simulator assumptions, not the real ratings
(§9, still open).
"""

from __future__ import annotations

import math
import random
import threading
import time

from labpsu_sci.protocol import (
    KEYS_BY_CODE,
    Command,
    Frame,
    FrameAssembler,
    ValueType,
    decode_value,
    encode_value,
)
from labpsu_sci.transport import SerialConfig

LIMITS = {
    0x0001: (0.0, 30.0),  # VOLTAGE_SETPOINT [V]
    0x0002: (0.0, 5.0),  # CURRENT_SETPOINT [A]
    0x0003: (0, 1),  # ENABLE
    0x0004: (0, 0xFFFF),  # OPMODE, others = don't care
}
LOAD_OHM = 10.0

SCOPE_KEYS = range(0x0200, 0x0300)


class SimulatedScope:
    """Transient recorder (scope/): same object, limits and buffer layout as the
    firmware. The recorded values are sine waves and every edge is found."""

    RECORDS = 2048
    PROBES = (1, 2, 3, 4)
    ARMED_SECONDS = 0.05
    RECORDING_SECONDS = 0.05
    TICKS_PER_SAMPLE = 78  # 100 us

    def __init__(self) -> None:
        self._trigger = 0
        self._trigger_settings = {1: 0, 2: 0, 3: 0}  # channel, level, edge
        self._selected = 1
        self._enabled: set[int] = set()
        self._downsample = {ch: 1 for ch in range(1, 17)}
        self._index = 0
        self._slice = [0] * 16
        self._buffer = [0] * (2 * self.RECORDS)
        self._triggered_at = 0.0
        self._done_at = 0.0

    def state(self) -> int:
        now = time.monotonic()
        if now >= self._done_at:
            return 1
        return 2 if now < self._triggered_at else 3

    def read(self, key: int) -> tuple[int, int]:
        """Returns (error code, value)."""
        obj, sub = (key >> 4) & 0xF, key & 0xF
        if obj == 1 and sub in self._trigger_settings:
            return 0, self._trigger_settings[sub]
        if obj == 3 and 1 <= sub <= 3:
            ch = self._selected
            return 0, (ch, int(ch in self._enabled), self._downsample[ch])[sub - 1]
        if obj == 5:
            return 0, self._slice[sub]
        values = {0: self._trigger, 2: self.state(), 4: self._index}
        if sub == 0 and obj in values:
            return 0, values[obj]
        return 2, 0

    def write(self, key: int, value: int) -> int:
        """Returns the error code, 0 = ok."""
        obj, sub = (key >> 4) & 0xF, key & 0xF
        if obj == 5 or (obj, sub) == (2, 0):
            return 3
        if (obj, sub) == (0, 0):
            return self._command(value)
        if (obj, sub) == (4, 0):
            return self._select_slice(value)
        if obj == 1 and sub in self._trigger_settings:
            if (sub == 1 and not 1 <= value <= 16) or (sub == 3 and value > 2):
                return 4
            self._trigger_settings[sub] = value
            return 0
        if obj == 3 and 1 <= sub <= 3:
            return self._set_channel(sub, value)
        return 2

    def _set_channel(self, sub: int, value: int) -> int:
        if sub == 1:
            if not 1 <= value <= 16:
                return 4
            self._selected = value
        elif sub == 2:
            if value > 1:
                return 4
            if value and self._selected not in self.PROBES:
                return 5
            (self._enabled.add if value else self._enabled.discard)(self._selected)
        else:
            if value > 0xFFFF:
                return 4
            self._downsample[self._selected] = value
        return 0

    def _command(self, value: int) -> int:
        now = time.monotonic()
        if value == 1:
            self._triggered_at = self._done_at = now
        elif value == 2:
            if self._trigger_settings[1] not in self._enabled:
                return 5
            self._record()
            self._triggered_at = now + self.ARMED_SECONDS
            self._done_at = self._triggered_at + self.RECORDING_SECONDS
        elif value == 3:
            state = self.state()
            if state == 1:
                if not self._enabled:
                    return 5
                self._record()
            if state != 3:
                self._triggered_at = now
                self._done_at = now + self.RECORDING_SECONDS
        else:
            return 4
        self._trigger = value
        return 0

    def _select_slice(self, value: int) -> int:
        if value >= self.RECORDS // 8:
            return 4
        if self.state() != 1:
            return 5
        self._index = value
        self._slice = self._buffer[16 * value : 16 * (value + 1)]
        return 0

    def _record(self) -> None:
        share = self.RECORDS // len(self._enabled)
        free = dict.fromkeys(sorted(self._enabled), share)
        words: list[int] = []
        sample = 0
        start = 0xFFFF00  # the time stamp wraps during the recording
        while any(free.values()):
            stamp = (start + sample * self.TICKS_PER_SAMPLE) & 0xFFFFFF
            for ch, left in free.items():
                if left and sample % max(1, self._downsample[ch]) == 0:
                    value = ch * math.sin(2 * math.pi * sample / 200)
                    words += [(ch << 24) | stamp, encode_value(ValueType.FLOAT32, value)]
                    free[ch] -= 1
            sample += 1
        self._buffer = words + [0] * (2 * self.RECORDS - len(words))


class SimulatedPort:
    def __init__(self, cfg: SerialConfig | None = None) -> None:
        self._rx = bytearray()
        self._lock = threading.Lock()
        self._assembler = FrameAssembler()
        self._params = {
            0x0001: encode_value(ValueType.FLOAT32, 0.0),
            0x0002: encode_value(ValueType.FLOAT32, 0.0),
            0x0003: 0,
            0x0004: 1,
        }
        self._scope = SimulatedScope()

    @property
    def in_waiting(self) -> int:
        with self._lock:
            return len(self._rx)

    def read(self, size: int = 1) -> bytes:
        with self._lock:
            data = bytes(self._rx[:size])
            del self._rx[:size]
        if not data:
            time.sleep(0.01)  # behave like a serial read timeout
        return data

    def write(self, data: bytes) -> int:
        for frame in self._assembler.feed(data):
            response = self._handle(frame).encode()
            with self._lock:
                self._rx += response
        return len(data)

    def close(self) -> None:
        pass

    def _handle(self, req: Frame) -> Frame:
        kd = KEYS_BY_CODE.get(req.key)
        if req.command not in (Command.READ, Command.WRITE):
            return Frame(Command.NACK, req.key, 1)
        if req.key in SCOPE_KEYS:
            return self._handle_scope(req)
        if kd is None:
            return Frame(Command.NACK, req.key, 2)
        if req.command == Command.READ:
            return Frame(Command.READ_RESP, req.key, self._read(req.key))
        if not kd.writable:
            return Frame(Command.NACK, req.key, 3)
        lo, hi = LIMITS[req.key]
        if not lo <= decode_value(kd.vtype, req.value) <= hi:
            return Frame(Command.NACK, req.key, 4)
        self._params[req.key] = req.value
        return Frame(Command.WRITE_ACK, req.key, req.value)

    def _handle_scope(self, req: Frame) -> Frame:
        if req.command == Command.READ:
            error, value = self._scope.read(req.key)
            response = Command.READ_RESP
        else:
            error, value = self._scope.write(req.key, req.value), req.value
            response = Command.WRITE_ACK
        return Frame(Command.NACK, req.key, error) if error else Frame(response, req.key, value)

    def _read(self, key: int) -> int:
        if key in self._params:
            return self._params[key]
        enabled = self._params[0x0003] == 1
        u_set = decode_value(ValueType.FLOAT32, self._params[0x0001])
        i_set = decode_value(ValueType.FLOAT32, self._params[0x0002])
        # CV until the load would draw more than the current setpoint, then CC.
        u = min(u_set, i_set * LOAD_OHM) if enabled else 0.0
        noise = random.uniform(-0.002, 0.002) if enabled else 0.0
        if key == 0x0101:
            return encode_value(ValueType.FLOAT32, u + noise)
        if key == 0x0102:
            return encode_value(ValueType.FLOAT32, u / LOAD_OHM + noise)
        cc = enabled and i_set * LOAD_OHM < u_set
        return int(enabled) | (int(cc) << 1)  # STATUS: bit0 enabled, bit1 CC (sim only)
