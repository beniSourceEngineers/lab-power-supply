"""Host side of the transient recorder (doc/transient_recorder.md).

Transport independent: `RecorderClient` only needs a function that sends one
request frame and returns its result, so the same code can later sit on a
CANopen SDO client.
"""

from __future__ import annotations

import csv
import struct
import time
from dataclasses import dataclass
from enum import IntEnum
from typing import Callable, Sequence

from labpsu_sci.protocol import (
    REC_DATA,
    REC_FULL_SCALE_BASE,
    Command,
    Frame,
    ValueType,
    decode_value,
)
from labpsu_sci.transport import ResultEvent, Status

REC_CONTROL = 0x0010
REC_READ_OFFSET = 0x0011
REC_STATE = 0x0110
REC_SAMPLE_COUNT = 0x0111
REC_NUM_CHANNELS = 0x0112
REC_DEPTH = 0x0113
REC_SAMPLE_PERIOD = 0x0114

NACK_BUSY = 6
INT16_FULL_SCALE = 32767


class RecState(IntEnum):
    IDLE = 0
    RECORDING = 1
    DONE = 2


class RecorderError(RuntimeError):
    pass


@dataclass(frozen=True)
class RecInfo:
    num_channels: int
    depth: int
    sample_period: float  # s
    full_scale: tuple[float, ...]  # per channel

    @property
    def total_words(self) -> int:
        return self.num_channels * self.depth


@dataclass(frozen=True)
class Recording:
    info: RecInfo
    channels: tuple[tuple[float, ...], ...]  # physical values, one tuple per channel

    @property
    def time(self) -> list[float]:
        return [i * self.info.sample_period for i in range(self.info.depth)]

    def to_csv(self, path: str, names: Sequence[str] | None = None) -> None:
        names = list(names or [f"ch{c}" for c in range(self.info.num_channels)])
        with open(path, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["t_s", *names])
            for i, t in enumerate(self.time):
                w.writerow([f"{t:.7g}", *(f"{ch[i]:.7g}" for ch in self.channels)])


def split_words(value: int) -> tuple[int, int]:
    """REC_DATA value -> (word k, word k+1) as signed int16."""
    return struct.unpack("<hh", struct.pack("<I", value))


def deinterleave(words: Sequence[int], info: RecInfo) -> tuple[tuple[float, ...], ...]:
    """Interleaved int16 buffer words -> physical values per channel."""
    n = info.num_channels
    if len(words) < info.total_words:
        raise ValueError(f"need {info.total_words} words, got {len(words)}")
    return tuple(
        tuple(w * info.full_scale[c] / INT16_FULL_SCALE for w in words[c : info.total_words : n])
        for c in range(n)
    )


RequestFn = Callable[[Frame], ResultEvent]


class RecorderClient:
    def __init__(self, request: RequestFn, busy_retries: int = 50, busy_delay: float = 0.002) -> None:
        self._request = request
        self._busy_retries = busy_retries
        self._busy_delay = busy_delay

    def _transact(self, frame: Frame) -> int:
        result = self._request(frame)
        if result.status is Status.ACK:
            return result.response.value
        if result.status is Status.NACK:
            raise RecorderError(f"key 0x{frame.key:04X}: NACK {result.response.value}")
        raise RecorderError(f"key 0x{frame.key:04X}: {result.status.value}")

    def _read(self, key: int) -> int:
        return self._transact(Frame(Command.READ, key))

    def _write(self, key: int, value: int) -> None:
        self._transact(Frame(Command.WRITE, key, value))

    def start(self) -> None:
        self._write(REC_CONTROL, 1)

    def abort(self) -> None:
        self._write(REC_CONTROL, 2)

    def state(self) -> tuple[RecState, int]:
        """(state, samples recorded per channel)"""
        return RecState(self._read(REC_STATE)), self._read(REC_SAMPLE_COUNT)

    def info(self) -> RecInfo:
        n = self._read(REC_NUM_CHANNELS)
        return RecInfo(
            num_channels=n,
            depth=self._read(REC_DEPTH),
            sample_period=decode_value(ValueType.FLOAT32, self._read(REC_SAMPLE_PERIOD)),
            full_scale=tuple(
                decode_value(ValueType.FLOAT32, self._read(REC_FULL_SCALE_BASE + c)) for c in range(n)
            ),
        )

    def upload(
        self,
        progress: Callable[[int, int], None] | None = None,
        cancelled: Callable[[], bool] | None = None,
    ) -> Recording:
        """Read the frozen buffer (state must be DONE). progress(words_read, total)."""
        state, _ = self.state()
        if state is not RecState.DONE:
            raise RecorderError(f"recorder is {state.name}, not DONE")
        info = self.info()
        total = info.total_words
        self._write(REC_READ_OFFSET, 0)
        words: list[int] = []
        while len(words) < total:
            if cancelled and cancelled():
                raise RecorderError("upload cancelled")
            words.extend(split_words(self._read_data()))
            if progress:
                progress(min(len(words), total), total)
        return Recording(info, deinterleave(words[:total], info))

    def _read_data(self) -> int:
        frame = Frame(Command.READ, REC_DATA)
        for _ in range(self._busy_retries):
            result = self._request(frame)
            if result.status is Status.NACK and result.response.value == NACK_BUSY:
                time.sleep(self._busy_delay)  # CPU2 is fetching the next chunk from CPU1
                continue
            if result.status is Status.ACK:
                return result.response.value
            break
        detail = result.response.value if result.status is Status.NACK else result.status.value
        raise RecorderError(f"REC_DATA failed: {detail}")
