import queue
import struct
import time

import pytest

from labpsu_sci import simulator
from labpsu_sci.protocol import Command, Frame
from labpsu_sci.recorder import (
    RecInfo,
    RecorderClient,
    RecorderError,
    RecState,
    StorageType,
    deinterleave,
    split_words,
)
from labpsu_sci.simulator import SimulatedPort
from labpsu_sci.transport import Link, ResultEvent, SerialConfig, Status


def test_split_words_low_word_first():
    assert split_words(0xFFFF_0001) == (0x0001, 0xFFFF)


def raw(*signed):
    return [w & 0xFFFF for w in signed]


def test_deinterleave_scales_per_channel():
    info = RecInfo(num_channels=2, depth=2, sample_period=1e-4, full_scale=(50.0, 20.0))
    ch = deinterleave(raw(32767, -32767, 0, 16384), info)
    assert ch[0] == pytest.approx((50.0, 0.0))
    assert ch[1] == pytest.approx((-20.0, 16384 * 20.0 / 32767))


def test_deinterleave_single_storage():
    info = RecInfo(2, 2, 1e-4, (0.0, 0.0), StorageType.SINGLE)
    values = (1.5, -2.25, 12.0, 0.1)
    words = list(struct.unpack("<8H", struct.pack("<4f", *values)))
    ch = deinterleave(words, info)
    assert ch[0] == pytest.approx((1.5, 12.0))
    assert ch[1] == pytest.approx((-2.25, 0.1))


def test_deinterleave_needs_all_words():
    info = RecInfo(num_channels=2, depth=2, sample_period=1e-4, full_scale=(1.0, 1.0))
    with pytest.raises(ValueError):
        deinterleave([0, 0, 0], info)


@pytest.fixture
def client(monkeypatch):
    monkeypatch.setattr(simulator, "REC_PERIOD", 1e-6)  # record in a few ms
    monkeypatch.setattr(simulator, "REC_DEPTH", 500)
    link = Link(queue.Queue(), port_factory=SimulatedPort)
    link.open(SerialConfig(port="sim"))
    yield RecorderClient(link.request, busy_delay=0.0)
    link.close()


def wait_done(client, timeout=2.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        state, count = client.state()
        if state is RecState.DONE:
            return count
        time.sleep(0.01)
    raise AssertionError("recorder not DONE")


def test_upload_before_done_fails(client):
    with pytest.raises(RecorderError):
        client.upload()


def test_record_and_upload(client):
    client.start()
    assert wait_done(client) == simulator.REC_DEPTH
    info = client.info()
    assert info.num_channels == 2
    assert info.full_scale == pytest.approx(simulator.REC_FULL_SCALE)

    seen = []
    rec = client.upload(progress=lambda n, total: seen.append((n, total)))
    expected = deinterleave(simulator._recorded_words(12.0), info)
    assert rec.channels == expected
    assert seen[-1] == (info.total_words, info.total_words)
    assert len(rec.time) == info.depth


def test_abort_returns_to_idle(client):
    client.start()
    client.abort()
    assert client.state()[0] is RecState.IDLE


def test_busy_is_retried_then_fails():
    calls = []

    def always_busy(frame):
        calls.append(frame)
        return ResultEvent(frame, Frame(Command.NACK, frame.key, 6), Status.NACK)

    c = RecorderClient(always_busy, busy_retries=3, busy_delay=0.0)
    with pytest.raises(RecorderError):
        c._read_data()
    assert len(calls) == 3
