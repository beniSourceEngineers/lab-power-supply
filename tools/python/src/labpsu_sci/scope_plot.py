"""Plot of a scope recording for Jupyter, with matplotlib.

Independent of the connection (SCI, CANopen) and of the rest of this package, so
this file can be copied next to a notebook. Needs matplotlib.

    %matplotlib tk
    import scope_plot
    fig = scope_plot.plot(words, names={1: "DC link voltage"})

`%matplotlib tk` opens a window with zoom and pan. `%matplotlib widget` does the
same inside the notebook, but needs ipympl. `%matplotlib inline` is a still image.

`words` are the values of all data slices in one list, see doc/scope_canopen.md.
"""

from __future__ import annotations

import struct
from collections.abc import Collection, Mapping, Sequence

SLICE_WORDS = 16
TICK_SECONDS = 1.28e-6
TICK_MODULO = 1 << 24
LINE_COLOR = "#2a78d6"


def decode(words: Sequence[int], uint32_channels: Collection[int] = ()) -> dict[int, tuple[list[float], list[float]]]:
    """Returns {channel: (times in s, values)}. Time 0 is the first record.

    Raises ValueError if a record is older than the one before it. This happens
    when dataSlice is read before the firmware has loaded the new slice."""
    channels: dict[int, tuple[list[float], list[float]]] = {}
    heads = words[::2]
    ticks = 0
    last = None
    for i, (head, raw) in enumerate(zip(heads, words[1::2])):
        channel, stamp = head >> 24, head % TICK_MODULO
        if channel == 0:
            if any(heads[i:]):
                raise _stale(i)
            break
        if last is not None:
            step = (stamp - last) % TICK_MODULO  # the time stamp wraps every 21 s
            if step > TICK_MODULO // 2:
                raise _stale(i)
            ticks += step
        last = stamp
        value = raw if channel in uint32_channels else struct.unpack("<f", struct.pack("<I", raw))[0]
        times, values = channels.setdefault(channel, ([], []))
        times.append(ticks * TICK_SECONDS)
        values.append(value)
    return dict(sorted(channels.items()))


def _stale(record: int) -> ValueError:
    return ValueError(
        f"slice {2 * record // SLICE_WORDS} has old data: wait longer between writing dataIndex and reading dataSlice"
    )


def plot(words: Sequence[int], names: Mapping[int, str] | None = None, uint32_channels: Collection[int] = ()):
    """Returns a matplotlib figure with one plot for each channel. Zooming in time
    applies to all of them."""
    import matplotlib.pyplot as plt

    channels = decode(words, uint32_channels)
    if not channels:
        raise ValueError("the recording is empty")
    names = names or {}
    rows = len(channels)
    fig, axes = plt.subplots(rows, 1, sharex=True, squeeze=False, figsize=(10, 1 + 2 * rows), layout="constrained")
    for ax, (channel, (times, values)) in zip(axes[:, 0], channels.items()):
        ax.plot([t * 1e3 for t in times], values, color=LINE_COLOR, linewidth=1.5, marker=".", markersize=3)
        ax.set_title(f"{channel}: {names[channel]}" if channel in names else f"Channel {channel}", fontsize=10)
        ax.ticklabel_format(axis="y", useOffset=False)
        ax.grid(color="#e1e0d9", linewidth=0.8)
        ax.spines[["top", "right"]].set_visible(False)
    axes[-1, 0].set_xlabel("Time in ms")
    return fig
