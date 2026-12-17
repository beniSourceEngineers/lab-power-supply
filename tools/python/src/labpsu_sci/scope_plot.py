"""Zoomable plot of a scope recording for Jupyter.

Independent of the connection (SCI, CANopen) and of the rest of this package, so
this file can be copied next to a notebook. Needs plotly.

    import scope_plot
    scope_plot.plot(words, names={1: "DC link voltage"}).show()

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
    """Returns a plotly figure with one plot for each channel and a common time axis.

    Drag to zoom, double-click to reset, hover to read values."""
    import plotly.graph_objects as go
    from plotly.subplots import make_subplots

    channels = decode(words, uint32_channels)
    if not channels:
        raise ValueError("the recording is empty")
    names = names or {}
    titles = [f"{ch}: {names[ch]}" if ch in names else f"Channel {ch}" for ch in channels]
    rows = len(channels)
    height = 120 + 200 * rows
    fig = make_subplots(rows=rows, cols=1, shared_xaxes=True, subplot_titles=titles,
                        vertical_spacing=min(0.2, 45 / height))
    for row, (title, (times, values)) in enumerate(zip(titles, channels.values()), start=1):
        fig.add_trace(
            go.Scatter(x=[t * 1e3 for t in times], y=values, name=title, mode="lines+markers",
                       line={"color": LINE_COLOR, "width": 2}, marker={"size": 4},
                       hovertemplate="%{x:.3f} ms: %{y:.6g}<extra></extra>"),
            row=row, col=1,
        )
    fig.update_xaxes(showspikes=True, spikemode="across", spikethickness=1)
    fig.update_xaxes(title_text="Time in ms", row=rows, col=1)
    fig.update_layout(height=height, showlegend=False, template="plotly_white", margin={"t": 50, "r": 20})
    return fig
