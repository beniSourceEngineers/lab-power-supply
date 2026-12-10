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
    REC_DATA,
    REC_FULL_SCALE_BASE,
    REC_MAX_CHANNELS,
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

# Transient recorder as in the voltage loop instance (doc/transient_recorder.md §5):
# Vout and current reference, 10000 samples at 10 kHz.
REC_FULL_SCALE = (50.0, 20.0)
REC_DEPTH = 10000
REC_PERIOD = 1e-4
REC_CHUNK = 64


def _recorded_words(u_set: float) -> list[int]:
    """Interleaved int16 words of a simulated switch-on transient."""
    words = []
    for i in range(REC_DEPTH):
        t = i * REC_PERIOD
        # second-order step response, 5 ms time constant, some ringing
        u = u_set * (1.0 - math.exp(-t / 5e-3) * (math.cos(2 * math.pi * 150 * t) + 0.2 * math.sin(2 * math.pi * 150 * t)))
        i_ref = u / LOAD_OHM + 0.5 * math.exp(-t / 5e-3) * math.cos(2 * math.pi * 150 * t)
        for value, fs in zip((u, i_ref), REC_FULL_SCALE):
            words.append(max(-32767, min(32767, round(value * 32767 / fs))))
    return words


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
            0x0010: 0,  # REC_CONTROL
            0x0011: 0,  # REC_READ_OFFSET
        }
        self._rec_start: float | None = None  # time of START, None = IDLE
        self._rec_words: list[int] = []
        self._rec_fetched_chunk = -1  # chunk "on CPU2"; others answer NACK 6 once

    @property
    def in_waiting(self) -> int:
        with self._lock:
            return len(self._rx)

    def read(self, size: int = 1) -> bytes:
        with self._lock:
            data = bytes(self._rx[:size])
            del self._rx[:size]
        if not data:
            time.sleep(0.001)  # behave like a (short) serial read timeout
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
        if kd is None:
            return Frame(Command.NACK, req.key, 2)
        if req.command == Command.READ:
            if req.key == REC_DATA:
                return self._read_rec_data()
            return Frame(Command.READ_RESP, req.key, self._read(req.key))
        if not kd.writable:
            return Frame(Command.NACK, req.key, 3)
        if req.key in (0x0010, 0x0011):
            return self._write_rec(req)
        lo, hi = LIMITS[req.key]
        if not lo <= decode_value(kd.vtype, req.value) <= hi:
            return Frame(Command.NACK, req.key, 4)
        self._params[req.key] = req.value
        return Frame(Command.WRITE_ACK, req.key, req.value)

    # ------------------------------------------------------------ recorder

    def _rec_count(self) -> int:
        if self._rec_start is None:
            return 0
        return min(REC_DEPTH, int((time.monotonic() - self._rec_start) / REC_PERIOD))

    def _rec_state(self) -> int:
        if self._rec_start is None:
            return 0
        return 2 if self._rec_count() >= REC_DEPTH else 1

    def _write_rec(self, req: Frame) -> Frame:
        if req.key == 0x0010:
            if req.value == 1:
                u_set = decode_value(ValueType.FLOAT32, self._params[0x0001]) or 12.0
                self._rec_words = _recorded_words(u_set)
                self._rec_start = time.monotonic()
            elif req.value == 2:
                self._rec_start = None
            else:
                return Frame(Command.NACK, req.key, 4)
        elif req.value % 2:
            return Frame(Command.NACK, req.key, 4)  # REC_READ_OFFSET must be even
        self._params[req.key] = req.value
        self._rec_fetched_chunk = -1
        return Frame(Command.WRITE_ACK, req.key, req.value)

    def _read_rec_data(self) -> Frame:
        offset = self._params[0x0011]
        if self._rec_state() != 2:
            return Frame(Command.NACK, REC_DATA, 5)
        if offset >= len(self._rec_words):
            return Frame(Command.NACK, REC_DATA, 4)
        chunk = offset // REC_CHUNK
        if chunk != self._rec_fetched_chunk:
            self._rec_fetched_chunk = chunk  # like CPU2: ask CPU1, answer busy
            return Frame(Command.NACK, REC_DATA, 6)
        lo, hi = self._rec_words[offset], self._rec_words[offset + 1]  # signed int16
        self._params[0x0011] = offset + 2
        return Frame(Command.READ_RESP, REC_DATA, (lo & 0xFFFF) | ((hi & 0xFFFF) << 16))

    def _read_rec(self, key: int) -> int:
        if key == 0x0110:
            return self._rec_state()
        if key == 0x0111:
            return self._rec_count()
        if key == 0x0112:
            return len(REC_FULL_SCALE)
        if key == 0x0113:
            return REC_DEPTH
        if key == 0x0114:
            return encode_value(ValueType.FLOAT32, REC_PERIOD)
        if key == 0x0115:
            return 0  # int16 storage
        c = key - REC_FULL_SCALE_BASE
        fs = REC_FULL_SCALE[c] if c < len(REC_FULL_SCALE) else 0.0
        return encode_value(ValueType.FLOAT32, fs)

    # ------------------------------------------------------------ measurements

    def _read(self, key: int) -> int:
        if key in self._params:
            return self._params[key]
        if 0x0110 <= key < REC_FULL_SCALE_BASE + REC_MAX_CHANNELS:
            return self._read_rec(key)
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
