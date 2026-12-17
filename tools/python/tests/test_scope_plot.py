import struct

import pytest

from labpsu_sci.scope_plot import TICK_SECONDS, decode, plot


def record(channel, stamp, value):
    raw = value if isinstance(value, int) else struct.unpack("<I", struct.pack("<f", value))[0]
    return [(channel << 24) | (stamp % (1 << 24)), raw]


def test_sorts_by_channel_and_unwraps_the_time():
    words = record(2, 0xFFFFFE, 1.5) + record(1, 0xFFFFFF, 7) + record(2, 2, -2.0) + [0, 0] * 5
    data = decode(words, uint32_channels={1})
    assert list(data) == [1, 2]
    assert data[1] == ([pytest.approx(TICK_SECONDS)], [7])
    assert data[2] == ([0.0, pytest.approx(4 * TICK_SECONDS)], [1.5, -2.0])


def test_old_record_at_the_start_of_a_slice_is_an_error():
    words = sum((record(3, 90 * i, 1.0) for i in range(16)), [])
    words[16:18] = words[0:2]
    with pytest.raises(ValueError, match="slice 1 has old data"):
        decode(words)


def test_empty_record_before_data_is_an_error():
    with pytest.raises(ValueError, match="slice 0 has old data"):
        decode([0, 1195551288] + record(2, 90, 1.0))


@pytest.fixture
def no_window():
    pytest.importorskip("matplotlib").use("Agg")
    yield
    import matplotlib.pyplot as plt

    plt.close("all")


def test_plot_has_one_row_for_each_channel(no_window):
    fig = plot(record(1, 0, 1.0) + record(4, 1, 2.0), names={4: "Voltage"})
    assert [ax.get_title() for ax in fig.axes] == ["Channel 1", "4: Voltage"]
    assert list(fig.axes[1].lines[0].get_ydata()) == [2.0]


def test_plot_of_an_empty_recording_is_an_error(no_window):
    with pytest.raises(ValueError, match="empty"):
        plot([0] * 16)
