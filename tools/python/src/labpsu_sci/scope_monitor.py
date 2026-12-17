"""ScopeMonitor: controls the transient recorder and downloads its data.

The ScopeServer object is reached through the SCI keys 0x0200 to 0x025F, see
doc/sci_protocol.md. Example:

    with ScopeMonitor.connect("COM5") as scope:
        scope.set_channel(1)
        scope.set_channel(2, downsample=2)
        scope.set_trigger(1, level=2.5, edge=Edge.RISING)
        scope.arm()
        scope.wait_until_idle(timeout=10)
        records = scope.download()
"""

from __future__ import annotations

import argparse
import csv
import queue
import sys
import time
from dataclasses import dataclass
from enum import IntEnum
from typing import Callable, Iterable, Iterator

from labpsu_sci.protocol import NACK_ERRORS, Command, Frame, ValueType, decode_value, encode_value
from labpsu_sci.transport import ConnectionEvent, Link, Port, ResultEvent, SerialConfig, Status, open_serial

KEY_TRIGGER = 0x0200
KEY_TRIGGER_CHANNEL = 0x0211
KEY_TRIGGER_LEVEL = 0x0212
KEY_TRIGGER_EDGE = 0x0213
KEY_TRIGGER_STATE = 0x0220
KEY_CHANNEL = 0x0231
KEY_CHANNEL_ENABLE = 0x0232
KEY_CHANNEL_DOWNSAMPLE = 0x0233
KEY_DATA_INDEX = 0x0240
KEY_DATA_SLICE = 0x0250
KEY_NUMBER_OF_SLICES = 0x0260

SLICE_WORDS = 16
NUM_CHANNELS = 16
SLICES_PER_BATCH = 8
TICK_SECONDS = 256 / 200e6  # time stamp: IPC counter (200 MHz) >> 8
TICK_MODULO = 1 << 24


class Trigger(IntEnum):
    DISARM = 1
    ARM = 2
    FORCE = 3


class TriggerState(IntEnum):
    IDLE = 1
    ARMED = 2
    TRIGGERED = 3


class Edge(IntEnum):
    RISING = 0
    FALLING = 1
    BOTH = 2


class ScopeError(Exception):
    """No answer from CPU2, or a NACK."""


@dataclass(frozen=True)
class Record:
    channel: int
    time: float  # seconds since the first record
    value: float | int


class ScopeMonitor:
    def __init__(self, link: Link, events: queue.Queue) -> None:
        """Uses an open link. Nothing else may read `events` or use the link."""
        self._link = link
        self._events = events
        self._types: dict[int, ValueType] = {}

    @classmethod
    def connect(cls, port: str, baudrate: int = 115200,
                port_factory: Callable[[SerialConfig], Port] = open_serial) -> ScopeMonitor:
        events: queue.Queue = queue.Queue()
        link = Link(events, port_factory)
        link.open(SerialConfig(port=port, baudrate=baudrate, retries=2))
        return cls(link, events)

    def close(self) -> None:
        self._link.close()

    def __enter__(self) -> ScopeMonitor:
        return self

    def __exit__(self, *_exc: object) -> None:
        self.close()

    # Settings. They take effect with the next arm() or force().

    def set_channel(self, channel: int, enable: bool = True, downsample: int = 1,
                    vtype: ValueType = ValueType.FLOAT32) -> None:
        """`vtype` is the type of the probe: SCOPE_probeSampleF32 or SCOPE_probeSampleU32."""
        self._write(KEY_CHANNEL, channel)
        self._write(KEY_CHANNEL_ENABLE, int(enable))
        self._write(KEY_CHANNEL_DOWNSAMPLE, downsample)
        self._types[channel] = vtype

    def set_trigger(self, channel: int, level: float | int, edge: Edge = Edge.RISING) -> None:
        self._write(KEY_TRIGGER_CHANNEL, channel)
        self._write(KEY_TRIGGER_LEVEL, encode_value(self._type(channel), level))
        self._write(KEY_TRIGGER_EDGE, edge)

    # Control

    def arm(self) -> None:
        self._write(KEY_TRIGGER, Trigger.ARM)

    def force(self) -> None:
        self._write(KEY_TRIGGER, Trigger.FORCE)

    def disarm(self) -> None:
        self._write(KEY_TRIGGER, Trigger.DISARM)

    def state(self) -> TriggerState:
        return TriggerState(self._read(KEY_TRIGGER_STATE))

    def wait_until_idle(self, timeout: float, poll: float = 0.05) -> None:
        """Wait for the end of the recording. Raises TimeoutError."""
        deadline = time.monotonic() + timeout
        while (state := self.state()) is not TriggerState.IDLE:
            if time.monotonic() > deadline:
                raise TimeoutError(f"still {state.name} after {timeout} s")
            time.sleep(poll)

    # Data. Stays available until the next arm() or force().

    def read_slice(self, index: int) -> list[int]:
        """One data slice: 16 words, 8 pairs of ID/time stamp and value."""
        return self._read_slices([index])[0]

    def number_of_slices(self) -> int:
        """Size of the buffer in slices, depends on the memory of the firmware."""
        return self._read(KEY_NUMBER_OF_SLICES)

    def slices(self) -> Iterator[list[int]]:
        """All slices with data, one by one. The buffer is filled from the start."""
        count = self.number_of_slices()
        for first in range(0, count, SLICES_PER_BATCH):
            for words in self._read_slices(range(first, min(first + SLICES_PER_BATCH, count))):
                if words[0] >> 24 == 0:
                    return
                yield words

    def download(self, progress: Callable[[int], None] | None = None) -> list[Record]:
        words: list[int] = []
        for count, part in enumerate(self.slices(), start=1):
            words += part
            if progress is not None:
                progress(count)
        return self.decode(words)

    def decode(self, words: list[int]) -> list[Record]:
        records: list[Record] = []
        ticks = 0
        last = None
        for head, raw in zip(words[::2], words[1::2]):
            channel = head >> 24
            if channel == 0:
                break
            stamp = head % TICK_MODULO
            if last is not None:
                ticks += (stamp - last) % TICK_MODULO  # wraps every 21 s
            last = stamp
            records.append(Record(channel, ticks * TICK_SECONDS, decode_value(self._type(channel), raw)))
        return records

    def _read_slices(self, indices: Iterable[int]) -> list[list[int]]:
        """Sends the requests of several slices without waiting for each response."""
        requests = []
        for index in indices:
            requests.append(Frame(Command.WRITE, KEY_DATA_INDEX, index))
            requests += [Frame(Command.READ, KEY_DATA_SLICE + i) for i in range(SLICE_WORDS)]
        self._check_link()
        self._link.submit_batch(requests)
        values = [self._result(request) for request in requests]
        size = SLICE_WORDS + 1
        return [values[i + 1 : i + size] for i in range(0, len(values), size)]

    def _type(self, channel: int) -> ValueType:
        return self._types.get(channel, ValueType.FLOAT32)

    def _read(self, key: int) -> int:
        return self._transact(Frame(Command.READ, key))

    def _write(self, key: int, value: int) -> None:
        self._transact(Frame(Command.WRITE, key, int(value)))

    def _transact(self, request: Frame) -> int:
        self._check_link()
        self._link.submit(request)
        return self._result(request)

    def _check_link(self) -> None:
        if not self._link.is_open:
            raise ScopeError("not connected")

    def _result(self, request: Frame) -> int:
        while True:
            event = self._events.get()
            if isinstance(event, ConnectionEvent) and not event.connected:
                raise ScopeError(event.text)
            if isinstance(event, ResultEvent) and event.request is request:
                break
        if event.response is None:
            raise ScopeError(f"no response to {request.describe()}")
        if event.status is not Status.ACK:
            error = NACK_ERRORS.get(event.response.value, f"error {event.response.value}")
            raise ScopeError(f"{request.describe()}: {error}")
        return event.response.value


def write_csv(records: list[Record], file) -> None:
    writer = csv.writer(file)
    writer.writerow(["time_s", "channel", "value"])
    for r in records:
        writer.writerow([f"{r.time:.6f}", r.channel, r.value])


def _channel(text: str) -> tuple[int, int]:
    channel, _, factor = text.partition("/")
    return int(channel), int(factor or 1)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="labpsu-scope", description="Record a transient and save it as CSV")
    where = parser.add_mutually_exclusive_group(required=True)
    where.add_argument("--port", help="serial port, e.g. COM5")
    where.add_argument("--sim", action="store_true", help="use the simulator")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--channel", type=_channel, action="append", required=True, metavar="ID[/FACTOR]",
                        help="channel and optional downsample factor, can be repeated")
    parser.add_argument("--trigger", type=int, metavar="ID", help="trigger channel; without it, record at once")
    parser.add_argument("--level", type=float, default=0.0)
    parser.add_argument("--edge", choices=[e.name.lower() for e in Edge], default="rising")
    parser.add_argument("--timeout", type=float, default=30.0, help="seconds to wait for the recording")
    parser.add_argument("-o", "--output", default="scope.csv")
    args = parser.parse_args(argv)

    factory = open_serial
    if args.sim:
        from labpsu_sci.simulator import SimulatedPort as factory
    enabled = dict(args.channel)
    try:
        with ScopeMonitor.connect(args.port or "sim", args.baud, factory) as scope:
            scope.disarm()
            for channel in range(1, NUM_CHANNELS + 1):
                if channel in enabled:
                    scope.set_channel(channel, downsample=enabled[channel])
                else:
                    scope.set_channel(channel, enable=False)
            if args.trigger is None:
                scope.force()
            else:
                scope.set_trigger(args.trigger, args.level, Edge[args.edge.upper()])
                scope.arm()
            try:
                scope.wait_until_idle(args.timeout)
            except TimeoutError:
                scope.disarm()
                raise
            records = scope.download(lambda n: print(f"\r{n} slices", end="", file=sys.stderr))
            print(file=sys.stderr)
    except (ScopeError, TimeoutError, OSError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    with open(args.output, "w", newline="") as file:
        write_csv(records, file)
    print(f"{len(records)} records written to {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
