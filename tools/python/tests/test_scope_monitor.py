import csv

import pytest

from labpsu_sci.protocol import ValueType, encode_value
from labpsu_sci.scope_monitor import (
    TICK_SECONDS,
    Edge,
    ScopeError,
    ScopeMonitor,
    TriggerState,
    main,
)
from labpsu_sci.simulator import SimulatedPort, SimulatedScope


@pytest.fixture
def scope():
    with ScopeMonitor.connect("sim", port_factory=SimulatedPort) as monitor:
        yield monitor


def test_record_and_download_twice(scope):
    scope.set_channel(1)
    scope.set_channel(2, downsample=2)
    scope.set_trigger(1, level=0.5, edge=Edge.RISING)
    scope.arm()
    assert scope.state() is not TriggerState.IDLE
    scope.wait_until_idle(timeout=2.0)

    records = scope.download()
    assert scope.download() == records
    ch1 = [r for r in records if r.channel == 1]
    ch2 = [r for r in records if r.channel == 2]
    assert (len(ch1), len(ch2)) == (1365, 683)
    assert records[0].time == 0.0
    # The time stamp wraps in this recording.
    assert ch1[-1].time == pytest.approx(1364 * 78 * TICK_SECONDS)
    assert ch2[-1].time == ch1[-1].time


def test_recording_fills_the_buffer(scope):
    for channel in (1, 2, 3):
        scope.set_channel(channel)
    scope.force()
    scope.wait_until_idle(timeout=2.0)
    assert len(scope.download()) == 2048


@pytest.mark.parametrize("records", [2048, 1024, 96])
def test_download_reads_the_number_of_slices_from_the_firmware(scope, monkeypatch, records):
    monkeypatch.setattr(SimulatedScope, "RECORDS", records)
    scope.set_channel(1)
    scope.force()
    scope.wait_until_idle(timeout=2.0)
    assert scope.number_of_slices() == records // 8
    assert len(scope.download()) == records


def test_download_stops_at_the_first_empty_slice(scope):
    assert list(scope.slices()) == []


def test_data_is_refused_while_armed(scope):
    scope.set_channel(1)
    scope.set_trigger(1, 0.0)
    scope.arm()
    with pytest.raises(ScopeError, match="Not allowed"):
        scope.read_slice(0)


def test_channel_without_probe_is_refused(scope):
    with pytest.raises(ScopeError, match="Not allowed"):
        scope.set_channel(16)


def test_timeout_names_the_state(scope):
    scope.set_channel(1)
    scope.set_trigger(1, 0.0)
    scope.arm()
    with pytest.raises(TimeoutError, match="ARMED"):
        scope.wait_until_idle(timeout=0.0, poll=0.0)


def test_decode_uses_the_type_of_the_channel(scope):
    scope.set_channel(1, vtype=ValueType.UINT32)
    raw = encode_value(ValueType.FLOAT32, 1.5)
    records = scope.decode([1 << 24, 7, 2 << 24 | 100, raw, 0, 0])
    assert [(r.channel, r.value) for r in records] == [(1, 7), (2, 1.5)]
    assert records[1].time == pytest.approx(100 * TICK_SECONDS)


def test_command_line_writes_csv(tmp_path):
    path = tmp_path / "out.csv"
    assert main(["--sim", "--channel", "1", "--channel", "3/4", "-o", str(path)]) == 0
    rows = list(csv.DictReader(path.open()))
    assert len(rows) == 2048
    assert {r["channel"] for r in rows} == {"1", "3"}
