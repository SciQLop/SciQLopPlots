# SciQLopPlots user guide

SciQLopPlots draws scientific plots in Qt applications. It is fast with big data: millions of points pan and zoom smoothly, because a background thread downsamples what you see.

It is a normal Qt widget library. Use it from Python (PySide6) in a script, a notebook-launched window, or your own application.

This guide goes from a first plot to live data, multi-plot panels, overlays and export. Every Python snippet in it is run by the test suite (`tests/integration/test_user_guide.py`), so it matches the installed library.

- [Install](#install)
- [Your first plot](#your-first-plot)
- [Put a plot in your own window](#put-a-plot-in-your-own-window)
- [Plot types](#plot-types)
- [Live data: plot a function](#live-data-plot-a-function)
- [Time series](#time-series)
- [Several plots in a panel](#several-plots-in-a-panel)
- [Axes](#axes)
- [Colours, names and themes](#colours-names-and-themes)
- [Legends](#legends)
- [Messages on a plot](#messages-on-a-plot)
- [Overlays: spans, lines and text](#overlays-spans-lines-and-text)
- [Interval timelines](#interval-timelines)
- [Reactive pipelines](#reactive-pipelines)
- [N-D projections](#n-d-projections)
- [Signal processing](#signal-processing)
- [Export](#export)
- [Building an application](#building-an-application)
- [Threads](#threads)
- [Performance tips](#performance-tips)
- [Troubleshooting](#troubleshooting)
- [Changes in 0.53](#changes-in-053)

## Install

```bash
pip install SciQLopPlots
```

This pulls in NumPy and PySide6. PySide6 is pinned to an exact version, so installing replaces any other PySide6 in the environment.
Wheels exist for Python 3.12 to 3.14, on Linux, macOS and Windows, x86-64 and ARM64.
To plot in a web page instead, see [JavaScript (WebAssembly)](javascript.md).

## Your first plot

```python
import sys
import numpy as np
from PySide6.QtWidgets import QApplication
from SciQLopPlots import SciQLopPlot

app = QApplication(sys.argv)

x = np.linspace(0, 10, 1000)
plot = SciQLopPlot()
plot.plot(x, np.sin(x), labels=["sin"])
plot.show()

app.exec()
```

![A sine wave on a single plot](images/first-plot.png)

Three things to know:

1. **A `QApplication` must exist first.** Create it once, before any plot. Qt needs it for every widget.
2. **`plot()` returns a graph object.** Keep it if you want to change the data or style later.
3. **`app.exec()` runs the window** until you close it. In an application you already have, skip it.

Mouse controls:

| Action | Effect |
|---|---|
| Drag | pan |
| Wheel | scroll along x |
| Ctrl + wheel | zoom x |
| Shift + wheel | zoom y |
| Ctrl + Shift + wheel | scroll along y |
| Wheel over an axis | zoom that axis only |
| Wheel over the colour scale | zoom the colour range |

## Put a plot in your own window

A plot is a `QWidget`. Put it in any layout, like a button or a label.

```python
import sys
import numpy as np
from PySide6.QtWidgets import QApplication, QMainWindow, QWidget, QVBoxLayout, QPushButton
from SciQLopPlots import SciQLopPlot

app = QApplication(sys.argv)

window = QMainWindow()
central = QWidget()
layout = QVBoxLayout(central)

plot = SciQLopPlot()
x = np.linspace(0, 10, 1000)
graph = plot.plot(x, np.sin(x), labels=["signal"])

button = QPushButton("Cosine")
button.clicked.connect(lambda: graph.set_data(x, np.cos(x)))

layout.addWidget(plot)
layout.addWidget(button)
window.setCentralWidget(central)
window.resize(800, 500)
window.show()

app.exec()
```

`graph.set_data(x, y)` replaces the data at any time. The plot redraws by itself.

### Who keeps a plot alive

Like any Qt widget, a plot belongs to its parent. Without a parent, it belongs to its Python object.

```python
from PySide6.QtWidgets import QWidget
from SciQLopPlots import SciQLopPlot

host = QWidget()
SciQLopPlot(host)        # kept: host owns it, no Python reference needed
plot = SciQLopPlot()     # no parent: dropping the last reference deletes it
plot.setParent(host)     # host owns it now
plot.setParent(None)     # Python owns it again
plot.deleteLater()       # delete a widget now, whoever owns it
```

Adding a plot to a panel or a layout gives it to that panel or layout's widget. The panel's
`remove_plot`, `remove_widget` and `remove_panel` delete what they remove.

What a plot draws belongs to the plot. That covers graphs, groups, text, pixmaps, ellipses, curved
lines, lines and spans. The plot's factories (`plot.plot`, `plot.text`, `plot.vertical_span` and
the others) hand you an object the plot owns. Dropping your Python reference does nothing.
`plot.remove(item)` deletes it now, and so does the plot's death.

```python
from PySide6.QtCore import QPointF
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
plot.text("peak", QPointF(20, 20))     # kept: the plot owns it, no reference needed
note = plot.text("later", QPointF(20, 40))
plot.remove(note)                      # deleted now; `note` is dead after this
```

## Plot types

`plot.plot(*args, graph_type=None, **kwargs)` picks the graph type from its arguments. Pass `graph_type=` to choose another one.

The kind comes from the shape of the arguments, then from `graph_type`:

- Two arrays make a line by default. `graph_type` turns them into a scatter, a parametric curve, a waterfall or a 2-D histogram.
- Three arrays make a colour map.
- One array with `graph_type=GraphType.Histogram` makes a histogram.
- A list of arrays `[t, d0, d1, ...]` makes a projection, on a panel or a projection plot only: a single plot raises `NotImplementedError`. `t, d0, d1, d2` (four arrays) and `t, values` (one column per dimension) do the same, but only with `plot_type=PlotType.Projections` on a panel or `graph_type=GraphType.ParametricCurve` on a projection plot.
- A function makes a line by default. `graph_type` picks another kind.

An unknown keyword raises `TypeError` and names the kind that owns the keywords. On a single plot, `plot_type` raises `TypeError`: it only means something on a panel, where it picks the kind of plot to create.

| You pass | You get | `graph_type` |
|---|---|---|
| `x, y` with `y` of shape `(n,)` or `(n, k)` | line graph, `k` lines | `GraphType.Line` (default) |
| `x, y` | markers only | `GraphType.Scatter` |
| `x, y, z` | colour map (spectrogram) | `GraphType.ColorMap` (implied) |
| `x, y` joined in the order they come (orbits, hodograms) | parametric curve | `GraphType.ParametricCurve` |
| `x, y` with `y` of shape `(n, k)` | `k` stacked traces | `GraphType.Waterfall` |
| `x, y` scatter points | 2-D histogram | `GraphType.Histogram2D` |

`x` must be `float64`. Values (`y`, `z`) can be any numeric dtype: `float32`, integers, etc. They are read in place, without a copy.

Lines and scatters draw their points by increasing `x`. If `x` comes in another order, the graph sorts a copy, and leaves out the points whose `x` is NaN; `graph.data()` still gives back your arrays, and colour values go with your samples in the order you gave them. Large arrays are sorted in the background: the window stays usable, and the graph is busy (`graph.busy()`) until the points show. To join the points in the order they come, use a parametric curve.

### Lines

```python
import numpy as np
from PySide6.QtGui import QColorConstants
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100_000)
y = np.column_stack([np.sin(x), np.cos(x), np.sin(2 * x)])  # 3 lines
graph = plot.plot(x, y, labels=["sin", "cos", "sin 2x"],
                  colors=[QColorConstants.Red, QColorConstants.Blue, QColorConstants.DarkGreen])
```

![Three lines with a legend](images/lines.png)

A 2-D `y` gives one line per column. `labels` names them in the legend, and `colors` sets their colours. Both are optional.

A step in `x` much longer than its neighbours is drawn as a data gap: the line breaks there. `graph.set_gap_threshold(f)` sets how much longer (default 1.5 times); `0` never breaks the line, for keys that are uneven on purpose. A NaN value always breaks it.

### Bands, fills and error bars

`plot.band(x, lower, upper)` shades the area between two curves. It draws no line of its own.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 10_000)
plot.band(x, np.sin(x) - 0.3, np.sin(x) + 0.3, name="sin +/- 0.3")
```

![A shaded band around a sine](images/band.png)

Fills are also available on any line graph, one column at a time. `set_fill_to_value` fills between a line and a constant. `set_fill_between` fills between two columns of the same graph.

```python
import numpy as np
from SciQLopPlots import GraphLineStyle, SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 10_000)
y = np.sin(x)
graph = plot.plot(x, np.column_stack([y, y - 0.3, y + 0.3]), labels=["y", "low", "high"])
graph.set_column_line_style(1, GraphLineStyle.NoLine)
graph.set_column_line_style(2, GraphLineStyle.NoLine)
graph.set_fill_between(1, 2)
graph.set_fill_to_value(0, 0.0)
```

![A sine filled to zero, with a band between its low and high columns](images/fills.png)

`graph.clear_fill(column)` removes a fill. `set_fill_color(column, color)` changes its colour.

Both columns must belong to the same graph. To shade between two spacecraft, build one virtual product that returns both curves as columns.

For an uncertainty around a curve, pass `[y, y - e, y + e]` and call `set_fill_between(1, 2)`, as above. Or let `plot.error_bars` do it:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 25)
plot.error_bars(x, np.sin(x), 0.1)
plot.error_bars(x, np.cos(x), 0.1, 0.3, name="asymmetric")
plot.x_axis().set_range(-0.5, 10.5)
```

![Symmetric and asymmetric error bars with caps](images/error-bars.png)

One error gives symmetric bars. Two give the lower and the upper error. Errors are a scalar or one value per point.

Bars are drawn while there is room for them. Zoom out, or pass many points, and they merge into a band:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 2000)
plot.error_bars(x, np.sin(x), 0.02 + 0.03 * x, name="dense")   # the error grows with x
```

![Error bars too dense to draw, shown as a band](images/error-bars-dense.png)

A band is downsampled like any line. Zoomed out, it spans between the drawn min/max lines, not between every raw point.

Both `band` and `error_bars` also accept a data function, as in the next sections. It returns arrays, not the `{"data", "color"}` form.

### Scatter

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, GraphType

plot = SciQLopPlot()
rng = np.random.default_rng(0)
x = np.sort(rng.uniform(0, 10, 500))
plot.plot(x, np.sin(x) + rng.normal(0, 0.1, 500), graph_type=GraphType.Scatter, labels=["noisy"])
```

![Noisy samples drawn as markers](images/scatter.png)

A scatter is a line graph with no lines and a marker: `plot.scatter(x, y)` makes the same `SciQLopLineGraph` as `plot.line(x, y, marker=...)` with its line style set to none, so every line-graph method applies.

### Line and marker style

A graph styles all its lines at once, or one column at a time. Each line is also a component you can style alone.

```python
import numpy as np
from PySide6.QtGui import QColor, QPen
from SciQLopPlots import GraphLineStyle, GraphMarkerShape, SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 60)
graph = plot.plot(x, np.column_stack([np.sin(x), np.cos(x), np.sin(2 * x)]), labels=["a", "b", "c"])

graph.set_marker_shape(GraphMarkerShape.Circle)               # every line
graph.set_marker_size(6)
graph.set_column_marker_shape(1, GraphMarkerShape.Triangle)   # column 1 only
graph.set_column_line_style(2, GraphLineStyle.StepLeft)       # a staircase
graph.set_column_in_legend(2, False)                          # no legend row for column 2

first = graph.component(0)                                    # one line, on its own
first.set_line_width(2.5)
first.set_pen(QPen(QColor("darkorange"), 2.5))
first.set_marker_pen(QColor("black"))
```

- Line styles (`GraphLineStyle`): `Line` (the default), `NoLine`, and the steps `StepLeft`, `StepRight` and `StepCenter`. A step holds each value until the next sample, after it or around it.
- Markers (`GraphMarkerShape`): `NoMarker` (the default for lines), `Dot`, `Circle`, `FilledCircle`, `Square`, `Triangle`, `InvertedTriangle`, `Diamond`, `Star`, `Plus`, `Cross`, and the combined `CrossedSquare`, `PlusSquare`, `CrossedCircle` and `PlusCircle`. `Custom` only reads back a shape set from C++ through NeoQCP: SciQLopPlots has no call that defines one.
- `plot.line(x, y, marker=GraphMarkerShape.Circle)` sets the marker when the graph is made.
- `graph.component(i)` is one line. It has the same setters as a whole graph (`set_line_style`, `set_marker_shape`, `set_marker_size`, `set_color`, `set_visible`, ...) plus `set_pen`, `set_line_width` and `set_marker_pen`.

### Colour maps (spectrograms)

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, ColorGradient

plot = SciQLopPlot()
x = np.linspace(0, 100, 400)          # e.g. time, shape (nx,)
y = np.logspace(0, 3, 64)             # e.g. energy, shape (ny,)
z = np.outer(np.sin(x / 10) + 2, 1 / y)   # shape (nx, ny): z[i, j] is at (x[i], y[j])

cmap = plot.plot(x, y, z, name="spectrogram")
cmap.set_gradient(ColorGradient.Viridis)
cmap.set_y_log_scale(True)
cmap.set_z_log_scale(True)
plot.set_title("Electron flux")
```

![A spectrogram on log y and colour scales](images/colormap.png)

`z` has one row per `x` value and one column per `y` value. `y` may also have `z`'s shape, when the y channels change over time (a varying energy table, for example).

On a log colour scale, pixels that cover several samples are averaged in log space. So zoomed-out spectrograms look like the zoomed-in ones.

When the colour range fits the data, a few extreme values can wash out the rest of the image. Fit it to percentiles of the visible values instead:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x, y = np.linspace(0, 100, 400), np.linspace(0, 1, 64)
z = np.random.default_rng(0).random((400, 64))
z[10, 10] = 1e6                            # one spike
cmap = plot.plot(x, y, z)
cmap.set_autoscale_percentile_low(1)       # ignore the lowest 1 %
cmap.set_autoscale_percentile_high(99)     # and the highest 1 %
plot.rescale_axes()                        # the colour range now spans about 0..1
```

The defaults, 0 and 100, fit the plain minimum and maximum. The inspector's colour map panel sets them too.

Contour lines go over a colour map, at given levels or a number of automatic ones, and can carry their level:

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x, y = np.linspace(-3, 3, 200), np.linspace(-2, 2, 150)
cmap = plot.colormap(x, y, np.exp(-(x[:, None] ** 2 + y[None, :] ** 2)))
cmap.set_contour_levels([0.2, 0.4, 0.6, 0.8])   # or cmap.set_auto_contour_levels(5)
cmap.set_contour_color(QColor("white"))
cmap.set_contour_labels_enabled(True)
```

2-D histograms take the same calls. With column normalization, their lines follow the column fractions the image shows.

A colour map's gradient and log scales are not its own copies: they are the state of the plot's axes. `cmap.set_gradient(g)` is `plot.set_z_gradient(g)`, `cmap.set_z_log_scale(b)` is `plot.z_axis().set_log(b)` and `cmap.set_y_log_scale(b)` is `cmap.y_axis().set_log(b)` (the plot's `y2_axis()`, on the right). Whichever is called last wins, and two colour maps on one plot share the gradient.

### Parametric curves

For data where `x` goes back and forth, like an orbit or a hodogram:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, GraphType

plot = SciQLopPlot()
t = np.linspace(0, 12 * np.pi, 5000)
r = np.exp(np.cos(t)) - 2 * np.cos(4 * t)
plot.plot(r * np.sin(t), r * np.cos(t), graph_type=GraphType.ParametricCurve, labels=["butterfly"])
plot.rescale_axes()
```

![A butterfly-shaped parametric curve](images/parametric-curve.png)

A curve can also carry the time of each point, to colour it from the first time to the last and to find where it was at a given time:

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import GraphType, SciQLopPlot

plot = SciQLopPlot()
t = np.linspace(0, 100, 500)
orbit = plot.plot(np.cos(t / 10), np.sin(t / 10), graph_type=GraphType.ParametricCurve)
orbit.set_time_values(t)                                       # one time per point
orbit.set_time_color_gradient(QColor("blue"), QColor("red"))   # first time .. last time
orbit.set_time_color_enabled(True)
print(orbit.position_at_time(50.0))                            # the point closest to t = 50
```

`position_at_time` gives `None` while the curve has no times. To colour by any other quantity, use `set_color_data` as for [lines](#colour-a-line-by-a-third-quantity).

### Waterfall

Stacks each column of `y` with an offset, for channel stacks or seismic-style record sections:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, GraphType

plot = SciQLopPlot()
t = np.linspace(0, 10, 2000)
y = np.column_stack([np.sin(2 * np.pi * (0.5 + 0.3 * i) * t) for i in range(8)])
wf = plot.plot(t, y, graph_type=GraphType.Waterfall,
               offsets=2.5,        # spacing between traces, or one offset per trace
               normalize=True,     # scale each trace to the same height
               gain=1.0,
               labels=[f"ch{i}" for i in range(8)])
wf.set_gain(2.0)   # change it later; the plot follows
```

![Eight stacked traces](images/waterfall.png)

The offsets have two modes. `WaterfallOffsetMode.Uniform` spaces the traces evenly, `set_uniform_spacing(s)` apart. `WaterfallOffsetMode.Custom` places each trace at its own offset, from `set_offsets([...])`. The two are separate settings: `set_offsets` keeps the list, and it shows once the mode is `Custom`. The `offsets=` argument of `plot()` sets both.

```python
import numpy as np
from SciQLopPlots import GraphType, SciQLopPlot, WaterfallOffsetMode

plot = SciQLopPlot()
t = np.linspace(0, 10, 2000)
wf = plot.plot(t, np.column_stack([np.sin(t + i) for i in range(4)]), graph_type=GraphType.Waterfall)
wf.set_offsets([0.0, 1.0, 3.0, 6.0])               # one per trace
wf.set_offset_mode(WaterfallOffsetMode.Custom)
wf.set_normalize(False)                            # keep the traces' own heights
print(wf.raw_value_at(2, 5.0))                     # trace 2's data value at the sample nearest t = 5
```

### 2-D histograms

Bins scattered points into a density map:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
rng = np.random.default_rng(42)
x, y = rng.normal(0, 1, 100_000), rng.normal(0, 0.5, 100_000)
hist = plot.add_histogram2d("density", 80, 80)   # name, x bins, y bins
hist.set_data(x, y)
plot.x_axis().set_range(-4, 4)
plot.y_axis().set_range(-2, 2)
```

`plot.plot(x, y, graph_type=GraphType.Histogram2D)` works too; `add_histogram2d` also sets the bin counts.

A callable `plot.histogram2d(callback)` on a plain plot fetches nothing until `plot.time_axis()` has a range, like the 1-D histograms below.

![A 2-D histogram](images/histogram2d.png)

`hist.set_normalization(Histogram2DNormalization.PerColumn)` divides each column by its total, so every column adds up to 1; `Count` (the default) shows raw counts. The old `set_normalization(1)` still works but is deprecated.

`hist.set_bins(x_bins, y_bins)` changes the bin counts later. `hist.set_x_bins_log(True)` and `set_y_bins_log(True)` make the bins of one axis equally wide in log space, for positive values.

Like colour maps, a 2-D histogram takes `set_auto_scale_y(True)`, which fits the y axis to the bins that hold counts, and contour lines with their labels (see [Colour maps](#colour-maps-spectrograms)).

### Histograms

`plot.histogram(values)` counts values into bins and draws the counts. The x axis holds the values. The y axis holds the counts.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
values = np.random.default_rng(42).normal(0, 1, 100_000)
hist = plot.histogram(values, bins=50, name="speed")
```

![A histogram of normal values drawn as bars](images/histogram.png)

One column of values is drawn as bars. Several columns are drawn as step outlines, one per column. Pass `style=HistogramStyle.Bars` or `style=HistogramStyle.Step` to choose. An explicit style always wins.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
rng = np.random.default_rng(42)
values = np.column_stack([rng.normal(0, 1, 50_000), rng.normal(1.5, 0.7, 50_000)])
hist = plot.histogram(values, bins=60, name="two populations")
```

![Two histograms drawn as step outlines](images/histogram-step.png)

`range=(lower, upper)` fixes the edges. Values outside the range are not counted.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
values = np.random.default_rng(42).normal(0, 1, 100_000)
hist = plot.histogram(values, bins=40, range=(-2.0, 2.0))
```

Without `range`, the edges follow the data. They only widen, so a bar never disappears when the data shrinks. `hist.reset_edges()` forgets the widest range and fits the data again.

`log_bins=True` makes the bins equally wide in log space. It also sets the x axis to log. Log bins need positive values.

```python
import numpy as np
from SciQLopPlots import HistogramNormalization, SciQLopPlot

plot = SciQLopPlot()
values = np.random.default_rng(42).lognormal(0, 1, 100_000)
hist = plot.histogram(values, bins=60, log_bins=True,
                      normalization=HistogramNormalization.Density)
```

`normalization` sets what the bars show:

- `HistogramNormalization.Count`: the number of values in each bin. This is the default.
- `HistogramNormalization.Density`: the count divided by the bin width. The area under the bars is 1.
- `HistogramNormalization.Probability`: the count divided by the total. The heights add up to 1.

Every argument can change later, and the histogram counts again:

```python
import numpy as np
from SciQLopPlots import HistogramNormalization, HistogramStyle, SciQLopPlot

plot = SciQLopPlot()
hist = plot.histogram(np.random.default_rng(42).normal(0, 1, 10_000), bins=50)
hist.set_bins(20)
hist.set_bin_range(-2.0, 2.0)          # like range=; clear_bin_range() follows the data again
hist.set_normalization(HistogramNormalization.Probability)
hist.set_style(HistogramStyle.Step)
edges = hist.bin_edges()               # 21 edges
heights = hist.bin_heights()           # one list of 20 heights per column
```

`set_log_bins(True)` is `log_bins=True`. `bin_edges()` and `bin_heights()` read back what is drawn, once the first data is binned. Before that they are empty lists.

Give `histogram` a function and it follows the time range. The function receives `(start, stop)` and returns `(t, values)` for that window, like any live data function.

```python
import numpy as np
from SciQLopPlots import SciQLopMultiPlotPanel

panel = SciQLopMultiPlotPanel(synchronize_x=False, synchronize_time=True)

def signal(start, stop):
    t = np.linspace(start, stop, 10_000)
    return t, np.sin(t) + np.random.default_rng(0).normal(0, 0.1, t.size)

line_plot, line = panel.plot(signal)
hist_plot, hist = panel.histogram(signal, bins=40)
panel.set_time_range(0.0, 100.0)
```

The histogram counts the values inside the panel's time range. The panel's x axis is the time. The histogram's own x axis is the value, so the panel does not drag it along.

A panel that holds only histograms has no line plot to set the time. Call `panel.set_time_range(start, stop)` yourself.

A histogram on a standalone plot fetches nothing at first. Set the time with `plot.time_axis().set_range(start, stop)` to start it.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()

def values(start, stop):
    t = np.linspace(start, stop, 5_000)
    return t, np.sin(t)

hist = plot.histogram(values, bins=30)
plot.time_axis().set_range(0.0, 50.0)
```

A `SciQLopTimeSeriesPlot` cannot hold a histogram: its x axis is the time. `histogram` and `bars` raise `NotImplementedError` there. Use a `SciQLopPlot`, or `panel.histogram`, which makes one.

Data that is already binned goes through `plot.bars(edges, heights)`. There must be one more edge than there are heights. A 2-D `heights` gives one step outline per column.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
edges = np.array([0.0, 1.0, 2.0, 5.0, 10.0])
heights = np.array([4.0, 9.0, 3.0, 1.0])
bars = plot.bars(edges, heights, name="pre-binned")
```

![Pre-binned bars with uneven widths](images/bars.png)

## Live data: plot a function

Instead of arrays, give `plot()` a function. It receives the visible range as `(start, stop)` and returns the data for it. On every pan or zoom, it is called again for the new range.

This is how you plot data that is too big to load at once, or that comes from a server.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

def get_data(start, stop):
    x = np.linspace(start, stop, 10_000)
    return x, np.column_stack([np.sin(x), np.cos(x)])

plot = SciQLopPlot()
graph = plot.plot(get_data, labels=["sin", "cos"])
plot.x_axis().set_range(0, 100)   # triggers a call with (0, 100)
```

![Two lines computed by a data function](images/data-function.png)

What the function may return:

- `x, y`: line graph data, as for static plots. Return `x, y, z` for a colour map (use `graph_type=GraphType.ColorMap`).
- `{"data": [x, y], "color": c}`: the same, plus one colour value per sample, to colour the line by a third quantity.
- `None` or empty arrays: nothing to show for that range.

Things to know:

- **It runs in a background thread**, so the window stays responsive while it works. Don't touch widgets from it; just compute and return arrays.
- **Calls are coalesced.** A fast drag does not queue up hundreds of calls; only the latest range is fetched.
- **`graph.busy()`** is true while a fetch is in flight. When it lasts more than half a second, the graph fades slightly as a hint. The theme sets the delay and the fade ([Colours, names and themes](#colours-names-and-themes)).
- **A function that raises**, or returns data the graph can't take, changes nothing on the plot. `graph.fetch_failed` carries the traceback or the reason, for example to show it with `plot.overlay()` ([Messages on a plot](#messages-on-a-plot)).
- **The same range is not fetched twice.** If your source changed (new parameters, fresh data), call `graph.invalidate_cache()` and the next request fetches again.

### Fetch a margin around the view

By default each request asks exactly for the visible range, so a small pan fetches everything again. If your function returns the same data for a range whatever the span asked (raw samples from a file or a server), let it fetch a margin:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

def raw_samples(start, stop):
    x = np.arange(np.floor(start), np.ceil(stop), 0.01)
    return x, np.sin(x)

plot = SciQLopPlot()
graph = plot.plot(raw_samples, labels=["raw"])
graph.set_prefetch_margin(0.5)   # fetch the view plus half its width on each side
```

Then pans and zooms that stay inside what was loaded cost nothing. Leave the margin at 0 for functions whose answer depends on the span: one that always returns 1000 points, for example, would stay coarse after a zoom-in.

### Colour a line by a third quantity

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, ColorGradient

plot = SciQLopPlot()
x = np.linspace(0, 10, 2000)
graph = plot.plot(x, np.sin(x), labels=["sin"])
graph.set_color_data(np.cos(x), ColorGradient.Plasma)   # one value per x sample
```

![A sine coloured by cosine, with its colour scale](images/color-data.png)

The plot shows a colour scale for it. `graph.clear_color_data()` (or an empty array) goes back to a plain line, and `graph.has_color_data()` tells whether the graph is coloured.

All the coloured lines and curves of a plot share that one scale, so equal values get equal colours. `plot.set_curve_color_scale_enabled(False)` lets each one colour itself over its own range instead, with no scale shown. A colour map keeps its own scale either way.

A data function can send the colour values with each batch:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, ColorGradient

def speed_coloured(start, stop):
    x = np.linspace(start, stop, 5000)
    return {"data": [x, np.sin(x)], "color": np.abs(np.cos(x))}

plot = SciQLopPlot()
graph = plot.plot(speed_coloured, labels=["position"])
graph.set_color_gradient(ColorGradient.Turbo)
plot.x_axis().set_range(0, 20)
```

## Time series

For time on the x axis, use seconds since 1970-01-01 UTC (Unix time) as `float64`, or dates (see below). Then ask for a time series plot: the x axis shows dates and times.

```python
from datetime import datetime, timezone
import numpy as np
from SciQLopPlots import SciQLopTimeSeriesPlot, SciQLopPlotRange

start = datetime(2025, 4, 12, tzinfo=timezone.utc).timestamp()
t = start + np.arange(0, 86400, 4.5)                       # one day, 4.5 s cadence
plot = SciQLopTimeSeriesPlot()
plot.x_axis().set_range(SciQLopPlotRange(start, start + 3 * 3600))   # first 3 hours
plot.plot(t, np.sin(2 * np.pi * (t - start) / 3600), labels=["hourly wave"])
```

![A time series plot with a date axis](images/time-series.png)

A time series plot never moves its time axis by itself: you choose the time range. It fits the y axis to the data in that range, so set the range first, or call `plot.y_axis().rescale()` after changing it.

Every time argument accepts the same kinds of value, and all of them mean UTC:

- seconds since 1970-01-01 UTC, as a number;
- `np.datetime64`, in any unit;
- `datetime` (one without a time zone counts as UTC, not local time) and `date`;
- an ISO 8601 string such as `"2025-04-12T06:00:00+02:00"`;
- `QDateTime`.

That covers ranges (`SciQLopPlotRange(start, stop)`, `axis.set_range`, `set_time_range` on time-series plots and panels), the position of a line, the crosshair key and the time marker. A `(start, stop)` tuple of any of them stands for a range wherever a `SciQLopPlotRange` is expected, for example `plot.span(key_range=("2025-04-12", "2025-04-13"))`.

Data takes them too: `x` may be a `datetime64` array, or an object array of `datetime`, `date` or ISO strings, and so may what a data callback returns. A `NaT` in data becomes a gap. A `NaT` or an unparsable string as a range or a position raises `ValueError`.

Some things keep plain numbers. The `position` property of the old line classes (`line.position = ...`) and their deprecated constructors take seconds only: use `set_position()` or the factories (`plot.vertical_line(...)`). A pandas `Series` is not a buffer: call `.to_numpy()` first. A `QDateTime` keeps Qt's meaning, so one without a time zone is local time, whereas a `datetime` without a time zone is UTC.

To convert yourself, `SciQLopPlots.to_epoch_seconds(value)` is the function all of this goes through. It returns a float for a scalar and a `float64` array for an array.

A `SciQLopPlotRange` keeps its ends in order: `SciQLopPlotRange(2, 1)` is `1 .. 2`. It also does the usual range arithmetic:

```python
from SciQLopPlots import SciQLopPlotRange

morning = SciQLopPlotRange("2025-04-12T00:00:00", "2025-04-12T06:00:00")
overlap = morning.intersection_with(SciQLopPlotRange("2025-04-12T03:00:00", "2025-04-12T09:00:00"))
both = morning.union_with(overlap)
print(overlap.start(), overlap.size())        # epoch seconds, and 3 hours in seconds
print(morning.start_date())                   # a QDateTime, in UTC
print(morning.datetime_start())               # 2025-04-12 00:00:00+00:00, a UTC-aware datetime
print(SciQLopPlotRange(5, 5).is_empty(), SciQLopPlotRange().is_null(), morning.is_valid())
```

`is_null()` means unset (NaN ends), `is_empty()` means zero length, and `is_valid()` means neither. Dates read back from a range are in UTC, like everything else: `datetime_start()` and `datetime_stop()` give aware `datetime` objects, and `start_date()` / `stop_date()` UTC `QDateTime`s.

## Several plots in a panel

`SciQLopMultiPlotPanel` stacks plots vertically and keeps their x (or time) axes in sync. It's the usual layout for comparing several quantities over the same time range.

```python
from datetime import datetime, timezone
import numpy as np
from SciQLopPlots import SciQLopMultiPlotPanel, PlotType

def magnetic_field(start, stop):
    t = np.arange(start, stop, 1.0)
    return t, np.column_stack([np.sin(t / 600), np.cos(t / 600), np.sin(t / 300)])

def density(start, stop):
    t = np.arange(start, stop, 4.0)
    return t, 5 + np.sin(t / 1800)

panel = SciQLopMultiPlotPanel(synchronize_x=False, synchronize_time=True)
b_plot, b_graph = panel.plot(magnetic_field, labels=["Bx", "By", "Bz"], plot_type=PlotType.TimeSeries)
n_plot, n_graph = panel.plot(density, labels=["N"], plot_type=PlotType.TimeSeries)

start = datetime(2025, 4, 12, tzinfo=timezone.utc).timestamp()
panel.set_time_range(start, start + 6 * 3600)   # every plot follows
```

![Two time series plots stacked in a panel](images/panel.png)

- On a panel, **`plot()` returns `(plot, graph)`**: the new plot and the graph in it, like matplotlib's `fig, ax = plt.subplots()`. On a plot, `plot()` creates no plot, so it returns the graph only.
- **`synchronize_time=True`** links the time axes of time series plots. **`synchronize_x=True`** links plain x axes instead.
- `panel.plot_at(i)`, `panel.plots()` and `panel.plot_count()` give access to the plots.
- `panel.set_time_range(start, stop)` and `panel.time_range()` drive and read the shared time, like on a time-series plot. `set_time_axis_range` and `time_axis_range` are the same methods under their older names.

To add a graph to an existing plot of the panel, call `plot()` on that plot instead of on the panel.

The panel's layout can change at any time:

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopMultiPlotPanel, SciQLopTimeSeriesPlot

panel = SciQLopMultiPlotPanel(synchronize_time=True)
x = np.linspace(0, 10, 100)
first, _ = panel.plot(x, np.sin(x), labels=["sin"])
second, _ = panel.plot(x, np.cos(x), labels=["cos"])

panel.move_plot(second, 0)                      # second is now on top
panel.insert_plot(1, SciQLopTimeSeriesPlot())   # an empty plot in the middle
panel.set_plot_stretch(first, 2)                # first is twice as tall
panel.set_color_palette([QColor("#1b9e77"), QColor("#d95f02"), QColor("#7570b3")])

inner = SciQLopMultiPlotPanel(synchronize_time=True)
inner.plot(x, x, labels=["ramp"])
panel.add_panel(inner)                          # a panel inside the panel
```

- `move_plot(plot_or_index, to)`, `insert_plot(index, plot)` and `remove_plot(plot)` arrange the plots. `plot_list_changed` follows them.
- `set_color_palette(colors)` gives the colours new graphs take, in order. A plot has its own `set_color_palette` too.
- `add_panel`, `insert_panel` and `move_panel` nest panels, to group plots that belong together.

### Drop data on a panel

A panel accepts drops from other widgets, such as a product list. Tell it which MIME type to accept, and what to do with it:

```python
import numpy as np
from SciQLopPlots import PlotDragNDropCallback, SciQLopMultiPlotPanel

class PlotDroppedNames(PlotDragNDropCallback):
    def __init__(self, parent):
        super().__init__("text/plain", True, parent)   # True: drop between plots makes a new one

    def call(self, plot, mime_data):
        name = mime_data.data("text/plain").data().decode()
        x = np.linspace(0, 10, 100)
        plot.plot(x, np.sin(x), labels=[name])

panel = SciQLopMultiPlotPanel()
panel.add_accepted_mime_type(PlotDroppedNames(panel))
```

`call` gets the plot under the drop and the dropped data. With the placeholder enabled, the panel also shows where a new plot would go, near the top or bottom edge of a plot. A drop there makes the new plot first and hands it to `call`. `tests/manual-tests/advanced/drag_and_drop.py` is a complete example.

### Other widgets in a panel

`WidgetPlot` puts any Qt widget in a panel, as a row of its own: a matplotlib figure, a Qt Graphs view, a Qt 3D scene. The row follows the panel's range: after every pan or zoom, `on_time_range(start, stop)` gets the new range, to redraw the widget.

```python
import numpy as np
from PySide6.QtWidgets import QLabel
from SciQLopPlots import PlotType, SciQLopMultiPlotPanel, WidgetPlot

t = 1.7e9 + np.linspace(0, 3600, 10_000)
bx = np.sin(t / 300)

panel = SciQLopMultiPlotPanel(synchronize_x=False, synchronize_time=True)
panel.set_time_range(t[0], t[-1])                 # before plotting: plots fit what is in view
panel.plot(t, bx, labels=["Bx"], plot_type=PlotType.TimeSeries)

label = QLabel()
def show_mean(start, stop):
    in_view = bx[(t >= start) & (t <= stop)]
    label.setText(f"mean Bx in view: {in_view.mean():.3f}")

panel.add_plot(WidgetPlot(label, on_time_range=show_mean))
```

Instead of passing `on_time_range`, a subclass of `WidgetPlot` can override the method. The row only hosts the widget: crosshairs, margin alignment and themes apply to the panel's own plots, not to it.

Three examples are ready to copy, in [`tests/manual-tests/advanced`](https://github.com/SciQLop/SciQLopPlots/tree/main/tests/manual-tests/advanced):

**`embed_matplotlib.py`**: a histogram of the values in view, redrawn by matplotlib after every pan or zoom.

![A time series above a matplotlib histogram of the values in view](images/embed-matplotlib.png)

**`embed_qtgraphs.py`**: the spectrogram in view as a Qt Graphs 3-D surface of time, energy and flux.

![A spectrogram above a Qt Graphs 3-D surface of the same data](images/embed-qtgraphs.png)

**`embed_qt3d.py`**: a Qt 3D scene, with the spacecraft where it is at the middle of the view.

![The spacecraft position components above a Qt 3D view of the Earth and the spacecraft](images/embed-qt3d.png)

Two lifetime rules, both handled and commented in the examples:

- **Qt 3D**: give each mesh, material and transform its entity as parent. `addComponent()` does not keep them alive, and Python would delete them: the scene stays black.
- **Qt Graphs**: delete the graph item (`Q3DSurfaceWidgetItem`, `Q3DBarsWidgetItem`, ...) before its `QQuickWidget`, for example on `QApplication.aboutToQuit`. Deleted after it, the item crashes the application on exit.

## Axes

Each plot has `x_axis()`, `y_axis()`, a second pair `x2_axis()` / `y2_axis()` (top and right), and `z_axis()` for colour scales.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(1, 1000, 1000)
plot.plot(x, x ** 2, labels=["x²"])

plot.x_axis().set_label("distance [km]")
plot.y_axis().set_label("area [km$^2$]")   # $...$ is rendered as LaTeX
plot.y_axis().set_log(True)
plot.x_axis().set_range(1, 1000)
plot.y_axis().rescale()                      # fit the data on this axis
r = plot.x_axis().range()
print(r.start(), r.stop(), r.size())
```

![Labelled axes, log y](images/axes.png)

- `plot.rescale_axes()` fits every axis to the data.
- A graph's first data fits the axes on its own. `plot.set_fit_first_data(False)` keeps the ranges you set instead; `rescale_axes()` still works. `plot.set_auto_scale(True)` goes further: every new batch of data fits the axes again.
- Rescaling leaves a 5% margin on each side of a value axis, so ticks at the data's ends (0/1 flags, enum levels) keep their labels. `axis.set_autoscale_margin(0.1)` changes it at runtime (0 to 0.5; in decades on a log axis), and so does the axis's inspector panel. Time axes, key axes and axes holding a colormap or histogram are never padded.
- `axis.set_min_range_size(s)` / `set_max_range_size(s)` limit how far a user can zoom.

```python
import numpy as np
from SciQLopPlots import AxisType, SciQLopPlot, SciQLopTimeSeriesPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
plot.plot(x, 1e6 * np.sin(x), labels=["signal"])
plot.y_axis().set_reversed(True)          # drawn from high to low; range() stays ordered
plot.y_axis().set_number_format("e", 2)   # "g" (shortest), "f" (fixed) or "e" (×10ⁿ), 2 digits
assert plot.axis(AxisType.YAxis2) is plot.y2_axis()
print([a.label() for a in plot.axes()])   # x, y, x2, y2 and the colour scale's z
print(plot.data_range().start(), plot.data_range().stop())   # the data's key range

ts = SciQLopTimeSeriesPlot()
ts.time_axis().set_date_format("yyyy-MM-dd hh:mm")   # a QDateTime format, in UTC
```

- `axis.set_reversed(True)` draws an axis from high to low, for depth or pressure; `range()` still reads `start < stop`.
- `axis.set_number_format(format, precision)` picks how numeric ticks read; time axes take `set_date_format(...)` instead. Labels set by hand ignore both.
- `plot.axes()` lists every axis, `plot.axis(AxisType.XAxis2)` (or `YAxis2`) reaches the top and right ones by type, and `plot.data_range()` is the union of the plottables' key ranges, invalid while none holds data.
- `plot.set_crosshair_enabled(True)` shows a crosshair that follows the mouse, also during a drag, with a tooltip of the values under it; `crosshair_enabled_changed` tells when it is turned on or off. `enable_cursor(...)` still works but is deprecated.

Axes take their own text and style, and can be limited or tied to another axis:

```python
import numpy as np
from PySide6.QtGui import QColor, QFont
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
plot.plot(x, np.round(np.sin(x)), labels=["state"])

y = plot.y_axis()
y.set_tick_labels({-1.0: "low", 0.0: "off", 1.0: "high"})   # text at these values only
y.set_label("mode")
y.set_label_font(QFont("Sans", 12))
y.set_label_color(QColor("darkblue"))
y.set_tick_label_color(QColor("gray"))

other = SciQLopPlot()
other.plot(x, np.cos(x), labels=["cos"])
plot.x_axis().couple_range_with(other.x_axis())   # each follows the other's range
plot.x_axis().set_range(2, 4)                     # other's x axis is now 2 .. 4 too
```

- `set_tick_labels({value: text})` puts fixed text at fixed values, for flags and enumerations. `clear_tick_labels()` goes back to numbers.
- `set_label_font`, `set_label_color`, `set_tick_label_font` and `set_tick_label_color` style the axis text. A theme sets the default colours.
- `axis.set_tick_labels_visible(False)` hides the tick text, and `axis.set_visible(False)` the whole axis.
- `couple_range_with(axis)` makes two axes, on any plots, follow each other. `decouple_range_from(axis)` undoes it. A panel does this for you along its shared x or time axis.
- `axis.clamp_range(range)` returns the range the axis would accept, within the zoom limits of `set_min_range_size` and `set_max_range_size`.
- `plot.set_scroll_factor(f)` sets how far one wheel step scrolls or zooms (1 by default).

Plots define no keyboard shortcuts, so they never clash with your application's. They expose the actions as methods to bind to your own keys:

```python
from PySide6.QtGui import QKeySequence, QShortcut
from SciQLopPlots import SciQLopMultiPlotPanel

panel = SciQLopMultiPlotPanel()
plot, _ = panel.plot(lambda start, stop: None, labels=["data"])
QShortcut(QKeySequence("M"), plot, plot.rescale_hovered_or_selected_axes)
QShortcut(QKeySequence("L"), plot, plot.toggle_log_scale_hovered_or_selected_axes)
QShortcut(QKeySequence("H"), plot, plot.toggle_selected_objects_visibility)
QShortcut(QKeySequence("O"), panel, panel.organize_plots)
QShortcut(QKeySequence("Escape"), plot, plot.deselect_all)
```

- `rescale_hovered_or_selected_axes()` fits the axis under the mouse, else the selected axes, else all of them. `plot.freeze_axis(axis)` keeps an axis out of it.
- `toggle_log_scale_hovered_or_selected_axes()` switches the same axes between linear and log.
- `toggle_selected_objects_visibility()` hides or shows what is selected.
- `panel.organize_plots()` evens out the plots' heights. A plot added later gets the mean height of the others, and they keep their proportions. `panel.set_plot_stretch(plot, n)` makes one plot `n` times taller than the others.

## Colours, names and themes

```python
import numpy as np
from PySide6.QtGui import QColorConstants
from SciQLopPlots import SciQLopPlot, SciQLopTheme, ColorGradient

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
graph = plot.plot(x, np.column_stack([np.sin(x), np.cos(x)]), labels=["a", "b"])

graph.set_labels(["sine", "cosine"])                   # legend names
graph.set_colors([QColorConstants.Magenta, QColorConstants.Cyan])
graph.set_name("trig")                                 # the graph's own name
plot.set_title("Trigonometry")                         # a title above the plot area ("" removes it)
plot.set_theme(SciQLopTheme.dark(plot))                # or SciQLopTheme.light(plot)
plot.set_z_gradient(ColorGradient.Cividis)             # gradient for colour-coded data
```

![A plot with the dark theme](images/dark-theme.png)

Available gradients (`ColorGradient`): Viridis, Cividis, Magma, Inferno, Plasma and Turbo (perceptually uniform, colour-blind friendly), Coolwarm (diverging), plus the classic Jet, Hot, Cold, Grayscale, Spectrum, Thermal, Polar, Hues, Candy, Ion, Night and Geography.

A theme is a set of colours you can change, starting from `light()` or `dark()`:

```python
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopPlot, SciQLopTheme

theme = SciQLopTheme.light()
theme.set_background(QColor("#fdf6e3"))      # plot background
theme.set_foreground(QColor("#073642"))      # axes, ticks and text
theme.set_grid(QColor("#e0dccc"))
theme.set_sub_grid(QColor("#eee8d5"))
theme.set_selection(QColor("#d33682"))       # selected objects
theme.set_legend_background(QColor(255, 255, 255, 200))
theme.set_legend_border(QColor("#93a1a1"))
theme.set_busy_indicator_symbol("⏳")       # in the legend while a fetch runs (default ⟳)
theme.set_busy_show_delay_ms(800)            # only for fetches longer than this (default 500)
theme.set_busy_fade_alpha(0.5)               # a busy graph's opacity (default 0.3)

plot = SciQLopPlot()
plot.set_theme(theme)
```

Every plot using the theme follows its changes. `set_busy_hide_delay_ms` keeps the indicator a moment after the fetch ends, so it does not flicker.

A panel takes a theme too: `panel.set_theme(SciQLopTheme.dark(panel))`. One theme can style several plots and panels. A theme made without a parent lives as long as one of them uses it. A theme you give a parent stays with that parent: when it goes, so does the theme, and `theme_changed` tells every plot and panel that used it. Projections and widget plots do not take themes.

### Visible, selected, name and colour

Everything drawn answers the same four questions, with the same signals. That covers graphs and
their components, colour maps, histograms, timelines, items, spans, groups and the legend.

```python
import numpy as np
from PySide6.QtCore import QPointF
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
graph = plot.plot(x, np.sin(x), labels=["sin"])
note = plot.text("peak", QPointF(20, 20))

note.visible_changed.connect(lambda visible: print("note visible:", visible))
note.set_visible(False)                         # visible / set_visible / visible_changed
note.set_selected(True)                         # selected / set_selected / selection_changed
note.set_name("marker")                         # name / set_name / name_changed
note.set_color(graph.component(0).color())      # color / set_color / color_changed
graph.set_name("sine")                          # plots, panels and plottables too
try:
    graph.color()                               # a graph has one colour per line
except NotImplementedError as error:
    print(error)                                # "... use colors()"
```

- A setter signals once per change and stays silent when the value is the same. Called from
  another thread, it runs on the GUI thread a moment later.
- A graph or group signals once all its lines or members have changed.
- A graph hidden or selected before its first data stays hidden or selected when the data comes.
- `color_changed` also fires when another setter moves the colour, such as `set_pen`.
- What a kind can't do raises `NotImplementedError` naming the class: a group's colour, a
  pixmap's colour, a panel line's selection.
- Deprecated names still work: `span.selectionChanged` (use `selection_changed`),
  `legend.is_visible()` and `legend.visibility_changed` (use `visible()` and `visible_changed`).
- C++ subclasses: override the protected hooks (`_visible`, `_set_visible`, ...), not the
  accessors, and without `noexcept`.

### Python properties instead of methods

The API is methods, like Qt's: `graph.name()`, `graph.set_name("B")`. PySide has a per-module switch
that turns Qt properties into Python properties, ours included:

```py
import PySide6
from __feature__ import true_property   # right after the PySide6 import; this module only

from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
graph = plot.plot(x, y)
graph.name = "B"              # was graph.set_name("B")
graph.visible = False         # was graph.set_visible(False)
print(plot.name, plot.objectName, graph.selected)
other.visible_changed.connect(graph.set_visible)   # setters stay, for connect
```

- It covers `name`, `visible` and `selected` on everything drawn, `name` and `selected` on plots and
  panels, and Qt's own properties (`objectName`, `windowTitle`, ...). Everything else stays a method.
- Qt-style `setXxx` setters disappear under the switch (PySide removes them), for example the
  panel's `setSelected`: use the snake_case ones (`set_selected`), which stay.
- The switch only changes the module that turns it on. The library and your other modules keep
  seeing methods.
- Without the switch, `graph.name = "B"` does not rename the graph: it sets a plain Python attribute
  that C++ never sees.

## Legends

Every graph gets a legend row. A parametric curve gets one per column, named after its `labels`, or after its name when it has none (`B[0]`, `B[1]`). Two calls keep a busy legend short.

A group shows several plottables as one row, under its own name. Double-clicking the row hides or shows them all:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
centre = plot.plot(x, np.sin(x), labels=["median"])
low = plot.plot(x, np.sin(x) - 0.2, labels=["min"])
high = plot.plot(x, np.sin(x) + 0.2, labels=["max"])

model = plot.group("model", [centre, low, high])   # one row: "model"
model.add(plot.plot(x, np.cos(x), labels=["extra"]))
model.set_visible(False)                           # hides the four members
model.set_visible(True)
plot.remove(model)                                 # the four rows come back

outline = plot.plot(x, 0 * x, labels=["zero"])
outline.set_in_legend(False)                       # a decoration: no row at all
print(plot.legend().row_labels())                  # ['median', 'min', 'max', 'extra']
```

- A group holds its members, it doesn't own them: deleting a member just takes it out of the group.
- `set_visible` acts on the members present now; a member added later keeps its own visibility.
- Members must belong to the plot that made the group, otherwise `ValueError`.
- `set_in_legend(False)` also holds after a member leaves its group.
- `legend.row_labels()` and `legend.row_rect(i)` tell what the legend shows and where, for tests.

A graph with several columns is one folded row. Unfold it to show the name and colour of each column, as a click on it does:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
field = plot.plot(x, np.column_stack([np.sin(x), np.cos(x)]), labels=["Bx", "By"], name="B")
field.set_legend_expanded(True)
```

Place the legend in a corner, at a point, or with its entries side by side:

```python
import numpy as np
from PySide6.QtCore import QPointF, Qt
from SciQLopPlots import SciQLopMultiPlotPanel, SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
for k in range(3):
    plot.plot(x, np.sin(x + k), labels=[f"phase {k}"])

plot.legend().set_alignment(Qt.AlignBottom | Qt.AlignLeft)   # a corner or an edge
plot.legend().set_position(QPointF(0.6, 0.1))   # top-left corner, in fractions of the plot area
plot.legend().set_columns(3)                    # entries side by side

panel = SciQLopMultiPlotPanel()
panel.set_legend_visible(False)                 # every plot's legend, later ones too
```

![A legend with three entries side by side, placed inside the plot](images/legend-placement.png)

## Messages on a plot

Each plot has an overlay for a short message over its content: "no data for this range", a server error, a hint.

```python
from SciQLopPlots import OverlayLevel, OverlayPosition, OverlaySizeMode, SciQLopPlot

plot = SciQLopPlot()
overlay = plot.overlay()
overlay.show_message("No data between these dates", OverlayLevel.Warning)
overlay.show_message("Server error 503:\nretrying in 10 s", OverlayLevel.Error,
                     OverlaySizeMode.FitContent, OverlayPosition.Bottom)
overlay.set_collapsible(True)       # a handle folds it to its first line
overlay.clear_message()
```

- The level (`Info`, `Warning`, `Error`) sets the colour.
- The size: `Compact` (the default) is a one-line bar along an edge, `FitContent` grows to show the whole text, and `FullWidget` covers the plot.
- The position is the edge: `Top` (the default), `Bottom`, `Left` or `Right`.
- A new message replaces the old one. `message_changed` and `collapsed_changed` signal the changes. `set_opacity` and `set_font` style the overlay.

## Overlays: spans, lines and text

```python
import numpy as np
from PySide6.QtCore import QPointF, Qt
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopPlot, SciQLopMultiPlotPanel, SciQLopPlotRange, Coordinates

plot = SciQLopPlot()
x = np.linspace(0, 10, 1000)
plot.plot(x, np.sin(x), labels=["sin"])

# A shaded x interval the user can drag and resize
span = plot.vertical_span(SciQLopPlotRange(2.0, 4.0), QColor(100, 100, 220, 80),
                          read_only=False, visible=True, tooltip="event")
span.range_changed.connect(lambda r: print("span now", r.start(), r.stop()))

# A threshold line at y = 0.5
threshold = plot.horizontal_line(0.5)
same_line = plot.straight_line(0.5, Qt.Orientation.Horizontal)

# A box bounded on both axes
box = plot.span(key_range=SciQLopPlotRange(2.0, 4.0), value_range=SciQLopPlotRange(-0.5, 0.5))

# One span across every plot of a panel
panel = SciQLopMultiPlotPanel()
panel.plot(x, np.sin(x), labels=["sin"])
panel_span = panel.span(key_range=SciQLopPlotRange(2.0, 4.0))

# A text label placed in data coordinates
note = plot.text("peak", QPointF(1.57, 1.0), coordinates=Coordinates.Data)
```

![A span, a threshold line and a text label](images/overlays.png)

- A span bounds the key axis, the value axis or both: `plot.span(key_range=..., value_range=...)`. An axis left at `None` is unbounded, and `span.key_range()` / `span.value_range()` read `None` there. `plot.vertical_span(range)` and `plot.horizontal_span(range)` are the one-axis shorthands, with `span.range()`, `set_range()` and `range_changed` for the bounded axis. On a span bounding both axes, `range()` raises `ValueError`: use `key_range()` and `value_range()`.
- A line is vertical or horizontal: `plot.straight_line(position, Qt.Orientation.Vertical)`, or the shorthands `plot.vertical_line(position)` and `plot.horizontal_line(position)`. Lines are read-only, so the user can't drag them, unless you pass `read_only=False`. Spans are editable unless you pass `read_only=True`.
- `line.set_min_value(v)` and `line.set_max_value(v)` keep a draggable line between two data values, for a threshold the user may only move within limits. `clear_min_value()` and `clear_max_value()` lift them.
- `coordinates=Coordinates.Pixels` keeps a span or a line in place on screen, measured from the plot area's top-left corner. `set_coordinates()` switches later and leaves the object where it is. `span.pixel_range()` (`pixel_key_range()`, `pixel_value_range()`) reads a span's position in pixels in either mode. Those pixels count from the plot area, not the widget, and a panel span answers for its first plot. To find the key under a click, use `plot.key_at_pixel(x)`: it takes the plot widget's coordinates (those of its mouse and context menu events), works with the crosshair off, and handles log axes.
- On a panel, the same factories draw one span or line across every plot, including plots added later: `panel.span(...)`, `panel.vertical_span(...)`, `panel.straight_line(...)`, `panel.vertical_line(...)` and the horizontal ones, with the same arguments. That's handy for marking an event in time. A drag, a click or the Delete key on one plot reaches all of them, and the panel object signals once. A bool in the colour slot raises `TypeError`. Panels have no `rectangular_span`: use `panel.span(key_range=..., value_range=...)`.
- A panel span or line in `Coordinates.Pixels` takes its pixel numbers from the first plot. That is a known simplification: the plots are not asked to agree.
- Every span and line has `selected()`, `visible()`, `color()`, `tooltip()` and `read_only()`, with their `set_` methods and `_changed` signals (`selection_changed` for `selected`), and `delete_requested`, which fires when the user presses Delete on it. Nothing is deleted for you: connect `delete_requested` to `plot.remove(span)` or `panel.remove(span)` if that is what you want.
- The mouse moves or resizes a span only while the left button is held, and only once it has moved more than 3 pixels from the press: a shaky click leaves the range untouched. The span then catches up with the mouse. A right-click never drags. `span.clicked(pos, button)` fires for a press and release that did not drag (any button, read-only spans too), with `pos` in the clicked plot's widget coordinates, ready for `plot.key_at_pixel(pos.x())` or a menu at `plot.mapToGlobal(pos)`. A panel span's `clicked` does not say which plot was clicked: use `QCursor.pos()` for a menu there.
- A span also has `borders_color()`, `line_width()` and `line_style()`, with `set_` methods: they style the border, while `color()` is the fill. `span.pixel_value_range()` raises `ValueError` on a span that doesn't bound the value axis (and `pixel_key_range()` on one that doesn't bound the key axis); `pixel_range()` raises on a rectangular span.
- A span created through a `MultiPlotsVSpanCollection` is hidden while its range is outside the panel's time range, so `span.visible()` reads `False` until the range comes back. A span you hid yourself stays hidden when it returns.
- The other factories are `plot.ellipse(rect)`, `plot.pixmap(pixmap, rect)` and `plot.curved_line(start, stop)`. A pixmap is stretched to fill `rect`, and always drawn the right way up. `plot.rectangular_span(key_range, value_range)` still works but is deprecated: use `plot.span(key_range=..., value_range=...)`.
- The plot owns what its factories return. `plot.remove(item)` deletes one now. It raises `ValueError` for an object of another plot, for a panel-wide span or line (that one goes through `panel.remove`), for one plot's part of a panel-wide span or line, and for `None`, and `TypeError` for the legend or a graph component. `panel.remove(span_or_line)` deletes a panel-wide span or line and its parts now. `panel.remove(plot)` deletes the plot later, like `remove_plot`. `plot.clear()` removes everything `remove` takes, at once: graphs, groups, items, lines and spans. Axes, the legend and the parts of panel-wide objects stay.
- Text, ellipse and pixmap items have `selected()` / `set_selected()` and `name()` / `set_name()` too. Text, pixmap and curved-line tooltips work. Text, ellipse and pixmap items are read-only (not draggable) unless made with `read_only=False` or switched with `set_read_only(False)`, like spans and lines.

Text, ellipses and curved lines (arrows) are placed in pixels by default, from the plot area's top-left corner. Pass `coordinates=Coordinates.Data` to pin them to data values instead:

```python
from PySide6.QtCore import QPointF, QRectF
from PySide6.QtGui import QColor
from SciQLopPlots import Coordinates, LineTermination, SciQLopPlot

plot = SciQLopPlot()
label = plot.text("bow shock", QPointF(40, 20))
label.set_font_size(14)
label.set_font_color(QColor("darkred"))

arrow = plot.curved_line(QPointF(60, 40), QPointF(160, 120))   # an arrow head at the end
arrow.set_start_termination(LineTermination.Circle)
arrow.set_stop_termination(LineTermination.SpikeArrow)

region = plot.ellipse(QRectF(2.0, 0.5, 3.0, 1.0), QColor("navy"), 1.5, QColor(0, 0, 128, 40),
                      coordinates=Coordinates.Data)              # outline, width, fill
```

- Line ends (`LineTermination`): `NoneTermination`, `Arrow`, `SpikeArrow`, `LineArrow`, `Circle`, `Square`, `Diamond`, `Bar`, `HalfBar` and `SkewedBar`.
- A curved line bends towards its two direction points, `set_start_dir_position` and `set_stop_dir_position`. By default it is straight.
- Text also takes `set_text`, `set_font` and `set_font_family`. Ellipses take `set_brush`, `set_line_style` and `set_line_width`.

`panel.vertical_line(position)` draws one vertical line across every plot of a panel, including plots added later. It makes a good time cursor:

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopMultiPlotPanel

panel = SciQLopMultiPlotPanel()
x = np.linspace(0, 10, 1000)
panel.plot(x, np.sin(x), labels=["sin"])
panel.plot(x, np.cos(x), labels=["cos"])

cursor = panel.vertical_line(2.0, read_only=False, tooltip="cursor")
cursor.position_changed.connect(lambda t: print("cursor at", t))
cursor.set_position(5.0)          # moves it on every plot
cursor.set_color(QColor("red"))   # also set_line_width, set_visible, set_read_only, set_tooltip
```

![A red cursor line across two plots](images/panel-cursor.png)

Dragging the line on any plot moves it on all of them, and `position_changed` fires once per move. Lines are read-only by default: `read_only=False` lets the user drag one.

## Interval timelines

A timeline shows intervals — events, instrument modes, catalog entries — as coloured bars on named lanes. `panel.add_timeline()` gives a compact, dedicated plot for them:

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopMultiPlotPanel

panel = SciQLopMultiPlotPanel(synchronize_time=True)
plot, tl = panel.add_timeline()

start = np.array([0, 3600, 9000], dtype=np.float64)
stop = np.array([1800, 7200, 10800], dtype=np.float64)
tl.set_intervals(start, stop, lane=["MSA", "MGF", "MSA"],
                 category=["LM", "survey", "burst"],
                 label=["low mass", "survey mode", "burst mode"])
tl.set_category_colors({"LM": QColor("#f59e0b"), "survey": QColor("#3b82f6")})
panel.set_time_range(0, 12000)
```

![An interval timeline with two lanes](images/timeline.png)

- `panel.add_timeline()` returns `(plot, timeline)`: a time-series plot sized to its lanes, and the timeline plottable to feed. `lane_height` (22 px by default) is a minimum: make the plot taller and the lanes grow with it. `panel.organize_plots()` gives timeline plots their natural height and shares the rest.
- `set_intervals(start, stop, lane=..., category=..., label=..., ids=...)` takes epoch seconds or `datetime64` arrays; a missing `stop` defaults to `start`. Lane and category names are kept in first-seen order.
- Timelines are drawn like a logic analyzer's wave view: bus-shaped bars with angled ends, an idle line through each lane, and every other lane shaded. Labels are centred in the visible part of each bar and shortened with "…" when they don't fit. `tl.set_style(TimelineStyle.Bars)` switches to plain bars (`TimelineStyle.Wave` is the default).
- `tl.lanes()` reads the displayed lanes; `tl.set_lanes([...])` reorders them or hides the ones left out. `tl.rename_lane(old, new)` renames one; `tl.count()` gives the number of intervals. Category colours are shared by every timeline: `tl.category_color("LM")` reads one back. The legend lists the categories in use, each with its colour.
- Overlapping intervals in one lane:
  - `tl.set_stack(TimelineStack.Off)` (the default) draws them over each other.
  - `tl.set_stack(TimelineStack.Time)` puts each in the first free sub-row; good for overlapping events.
  - `tl.set_stack(TimelineStack.Category)` gives each category its own fixed sub-row, named at its start, so an instrument's modes keep their rows from one orbit to the next. `tl.set_category_order(["BASE", "HKM", "LM"])` sets the row order; categories left out follow, first seen first.
  - Each sub-row is a full `lane_height`, so a lane with 4 modes is 4 rows tall. For about 70 rows on a 1080 px screen, use `lane_height=14`; below about 12 px, labels no longer fit in their bars.
  - `tl.set_forbid_overlap(True)` makes edits stop at the neighbouring block in the same row, so they never overlap: the same lane, or the same lane and category with `TimelineStack.Category`. A move of several selected blocks is limited by the tightest one, and a block moves to another lane only if it fits where it is dropped.
- Style, stacking and edit modes are members of `TimelineStyle`, `TimelineStack` and `TimelineEditMode`: `tl.stack()` is `TimelineStack.Off`, not `None`, and `tl.edit_modes()` is a list of `TimelineEditMode`, in enum order. Each setting has its signal (`style_changed`, `stack_changed`, `category_order_changed`, `forbid_overlap_changed`, `editable_changed`, `edit_modes_changed`, `lanes_changed`), so `.on` pipelines work with them. With `from __feature__ import true_property` they are Python properties too (`tl.style = TimelineStyle.Bars`).
- Until 0.53 these were Python properties. Without `true_property`, an old assignment like `tl.style = ...` still sets the value, with a deprecation warning, and old strings like `"wave"` still work there, deprecated too. Reading `tl.style` without calling it now gives the method, so `tl.style == TimelineStyle.Bars` is always false: write `tl.style()`.
- Timelines show up in the inspector, as "timeline" or their name (`tl.set_name(...)`). Their properties panel sets the style, stacking, forbidden overlaps, lane height, editing and snapping.

A timeline also works as a strip on a regular plot, stacked next to the data:

```python
import numpy as np
from SciQLopPlots import SciQLopTimeSeriesPlot

plot = SciQLopTimeSeriesPlot()
plot.x_axis().set_range(0, 10000)
t = np.linspace(0, 10000, 2000)
plot.plot(t, np.sin(t / 500), labels=["signal"])

strip = plot.add_timeline(lane_height=12)
strip.set_intervals([500, 4000], [3000, 6000], lane=["quiet", "quiet"], category=["ok", "ok"])
```

![A timeline strip under a signal](images/timeline-strip.png)

In a strip, lanes keep their `lane_height` and the lane names sit on a small background chip, so the data and the bars never cover them. A line graph added to a timeline plot goes to the right y axis automatically, so the lane names on the left stay readable.

Make a timeline editable to build or adjust a plan by hand, and write edits back into your own data:

```python
import numpy as np
from SciQLopPlots import SciQLopTimeSeriesPlot, TimelineEditMode

plot = SciQLopTimeSeriesPlot()
tl = plot.add_timeline()

plan = {"start": np.array([0.0, 3600.0]), "stop": np.array([1800.0, 7200.0]),
        "lane": ["A", "B"], "ids": np.array([1, 2])}
tl.set_intervals(**plan)

tl.set_editable(True)
tl.set_edit_modes([TimelineEditMode.Move, TimelineEditMode.Resize, TimelineEditMode.ChangeLane])
tl.set_snap_to(60)   # snap drags to the nearest minute; also "edges", a list of times, or None

def apply_edits(edits):
    by_id = {i: (new_start, new_stop, new_lane) for i, new_start, new_stop, new_lane in edits}
    for row, interval_id in enumerate(plan["ids"]):
        if interval_id in by_id:
            plan["start"][row], plan["stop"][row], plan["lane"][row] = by_id[interval_id]
    tl.set_intervals(**plan)   # the single source of truth stays in sync

tl.intervals_changed.connect(apply_edits)
```

- `tl.set_editable(True)` turns on mouse editing. `set_edit_modes([...])` picks which gestures are allowed (default `[TimelineEditMode.Move, TimelineEditMode.Resize]`); add `ChangeLane` to let a drag move an interval to another lane, `Create` to draw new ones on empty lane space, `Delete` to wire the Delete key to `delete_requested`.
- Drag a block's end to resize it. A block too narrow to grab is resized from just outside its ends; pressing inside it moves it. Instant events (start == stop) only move.
- Shift+drag on empty lane space makes a rubber-band selection; Ctrl-click toggles one interval; arrow keys nudge the selection; Escape cancels a drag in progress.
- `tl.intervals_changed` fires with every edited interval as `[id, start, stop, lane_name]` — the pattern above folds them back into the arrays and calls `set_intervals` again. `tl.interval_created` fires with `(start, stop, lane_name)` when an interval is drawn on empty lane space, and `tl.interval_created_in` with `(start, stop, lane_name, category)`: the category of the row it was drawn in with `TimelineStack.Category`, else `""` (prefer it in new code: it says everything `interval_created` says, which stays for existing slots; one signal cannot take both forms in Python); `tl.delete_requested` fires with the list of selected ids when Delete or Backspace is pressed. Neither changes the data: add or drop the intervals in your arrays and call `set_intervals` again.
- `tl.set_snap_to([t1, t2, ...])` snaps dragged edges to those times only (epoch seconds or `datetime64`), e.g. orbit events. `set_snap_to` takes a step in seconds, `"edges"` (the other intervals' ends), a list of times, or `None` for no snapping, and `tl.snap_to()` reads it back the same way. The explicit forms are `set_snap_step(s)`, `set_snap_edges()`, `set_snap_times([...])` and `clear_snap()`, with `snap_mode()` giving `"step"`, `"edges"`, `"times"` or `"none"`.
- `tl.set_lane_height(px)` changes the lane height after creation, like `lane_height=`.
- `tl.pixel_of(t, lane)` gives the widget pixel of time `t` at the middle of a lane, to place a popup next to an interval. Its y is -1 for an unknown lane.
- `tl.hovered` fires with the hovered interval's id (or `-1` when the mouse leaves it), and `tl.interval(id)` gives its details as a dict: `id`, `start`, `stop`, `duration`, `lane`, `category` and `label` (`None` for an unknown id); `tl.selected_intervals_changed`, `tl.selected_ids()` and `tl.select_ids([...])` track and drive the selection.
- `tl.interval_at(x, y)` gives the id of the interval under a widget pixel, or `None`. The plot's crosshair tooltip lists the hovered interval: lane, label (category), start → stop; `plot.crosshair_text()` returns that tooltip's text.

## Reactive pipelines

Plot objects expose some properties under `.on`. Connect them with `>>` to build live links, optionally through a function.

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopPlot, SciQLopPlotRange

plot = SciQLopPlot()
x = np.linspace(0, 10, 1000)
plot.plot(x, np.sin(x), labels=["sin"])
span = plot.vertical_span(SciQLopPlotRange(2.0, 4.0), QColor(100, 200, 100, 80),
                          read_only=False, visible=True, tooltip="")

def describe(event):
    r = event.value
    return f"{r.start():.2f} .. {r.stop():.2f}"

span.on.range >> describe >> span.on.tooltip        # tooltip follows the span

zoomed = SciQLopPlot()
zoomed.plot(x, np.sin(x), labels=["zoom"])
span.on.range >> zoomed.x_axis().on.range           # second plot shows the span's interval
```

The function receives an event whose `.value` is the new value, and returns what to send on; returning `None` sends nothing. Every property `x` that has a getter `x` (a method taking no argument, or an attribute) and a setter `set_x` and/or a signal `x_changed` is available as `obj.on.x`, on plots, panels, axes, graphs, items and spans. For example:

- `plot.on.title`, `plot.on.auto_scale`
- `axis.on.range`, `axis.on.log`, `axis.on.label`
- `graph.on.data`, `graph.on.visible`, `graph.on.name`
- `span.on.range`, `span.on.key_range`, `span.on.read_only`, `span.on.coordinates`, `line.on.position`
- the waterfall settings: `offset_mode`, `offsets`, `normalize`, `gain`

Without a setter the property can only be observed. Without a signal it can be read and written, but it cannot start a pipeline: `>>` raises `ValueError`. A name with no getter is not exposed. A name the class does not support raises when used, for example `color` on a multi-column graph or `selected` on the legend. Deprecated method aliases are hidden: `line.on.movable` raises `AttributeError`, use `line.on.read_only`.

A function runs where the signal fires, usually the GUI thread, so a slow one freezes the window. `.threaded()` runs it on a worker thread of its own:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, dsp

plot = SciQLopPlot()
x = np.linspace(0, 100, 200_000)
raw = plot.plot(x, np.sin(x) + np.random.default_rng(0).normal(0, 0.3, x.size), labels=["raw"])
smooth = plot.plot(x, np.zeros_like(x), labels=["smoothed"])

def smoothed(event):
    t, y = (np.asarray(a) for a in event.value)
    return dsp.rolling_mean(t, y, 101)

link = (raw.on.data >> smoothed >> smooth.on.data).threaded()
```

- The value is read where the signal fires. The function and the target's setter then run on the worker. The library's setters are safe there: they move to the GUI thread, or, for data, run where they are called by design ([Threads](#threads)). So any `.on` target of a plot, axis, graph or item works. A property you add yourself with `register_property` must be safe to set from another thread.
- While the worker is busy, only the latest value waits. Older ones are skipped, like the fetches of a data function. A run already started finishes.
- `link.disconnect()` stops the link, and a result still being computed is dropped.
- Nothing is threaded unless you ask: a link that ends in `data` runs where the signal fires too.

`register_property(cls, name, signal_name, getter_name, setter_name, property_type)` adds a property to `.on` for a class of your own, such as a Python subclass, when it does not follow the naming convention.

On spans, `span.on.range` resolves on every span and raises `ValueError` when used on one that bounds both axes. `span.on.key_range` and `span.on.value_range` read `None` on an axis the span does not bound, and raise when written there.

A few names do not follow the convention and are kept by hand:

- `data`: the signal is `data_changed()` without arguments, and `set_data(x, y)` takes several arguments.
- `range` on axes: `set_range(start, stop)` takes two arguments.
- `selected`: the signal is `selection_changed`.
- `spacing` on waterfalls: the accessors are `uniform_spacing`.

## N-D projections

`SciQLopNDProjectionPlot` shows a trajectory in several dimensions as side-by-side 2-D projections (X-Y, Y-Z, Z-X for 3 dimensions):

```python
import numpy as np
from SciQLopPlots import SciQLopNDProjectionPlot

t = np.linspace(1.7e9, 1.7e9 + 86400, 5000)            # time, seconds
phase = np.linspace(0, 4 * np.pi, t.size)
x, y, z = np.cos(phase), np.sin(phase), 0.3 * np.sin(2 * phase)

proj = SciQLopNDProjectionPlot(3)
orbit = proj.reference_curve([t, x, y, z], label="orbit")   # [time, dims...]
proj.set_axis_labels(["X", "Y", "Z"])
```

![Three 2-D projections of an orbit](images/nd-projection.png)

When the time comes first, the curves are coloured by time, and a time marker can follow a cursor on another plot. Pass only the dimensions (`[x, y, z]`) to skip that.

```python
import numpy as np
from PySide6.QtGui import QColor
from SciQLopPlots import SciQLopNDProjectionPlot, SciQLopPlotRange

t = np.linspace(1.7e9, 1.7e9 + 86400, 5000)
phase = np.linspace(0, 4 * np.pi, t.size)

proj = SciQLopNDProjectionPlot(3)
proj.reference_curve([t, np.cos(phase), np.sin(phase), 0.3 * np.sin(2 * phase)], label="orbit")
proj.set_time_color_gradient(QColor("navy"), QColor("gold"))   # first time .. last time
proj.set_time_marker(t[2500])                  # a dot where the orbit is at that time
proj.time_marker_changed.connect(lambda when: print("marker at", when))

def model(start, stop):                        # follows the plot's time range
    tt = np.linspace(start, stop, 500)
    p = np.linspace(0, 2 * np.pi, tt.size)
    return [tt, 1.2 * np.cos(p), 1.2 * np.sin(p), np.zeros(tt.size)]

model_curve = proj.model_curve(model, label="model")
proj.time_axis().set_range(SciQLopPlotRange(t[0], t[-1]))
```

- `set_time_marker(t)` marks the point at time `t` in every pane, and `clear_time_marker()` removes it. Connect a panel's cursor line to it, `line.position_changed.connect(proj.set_time_marker)`, to see on the orbit where the cursor is.
- `set_time_color_enabled(False)` draws plain curves. `set_time_color_gradient(start, end)` picks the time colours. The plot has one colour scale for every pane: `set_z_gradient(ColorGradient.Viridis)` or `set_z_gradient_colors(start, end)` sets it, for curves coloured by a value and by time alike.
- `model_curve(function)` is a curve computed for the time range, like a [data function](#live-data-plot-a-function). It returns `[t, d0, d1, ...]`. It fetches nothing until `proj.time_axis()` has a range.
- `set_linked_crosshairs(True)` turns the crosshair on in every pane.

A projection needs at least 2 panes. On a 1-pane projection, `reference_curve` raises `ValueError`. A model or callback curve reports each batch through its `fetch_failed` signal instead.

`proj.set_dimension_pairs([(0, 1), (0, 2), (1, 2)])` picks the dimensions each pane shows, as (x, y) indices: here X-Y, X-Z, Y-Z, the usual magnetospheric layout. Call it before adding curves.

`proj.set_axis_linking(...)` sets how the axes follow each other:

- `ProjectionAxisLinking.ByDimension`, the default: axes showing the same dimension move together.
- `ProjectionAxisLinking.Independent`: nothing is linked (`proj.set_linked_axes(False)` does the same).
- `ProjectionAxisLinking.SameScale`: also, every axis has the same span, each around its own centre, and the panes stay square. One data unit is then the same length everywhere, and a circle stays round.

```python
from SciQLopPlots import ProjectionAxisLinking, SciQLopNDProjectionPlot

proj = SciQLopNDProjectionPlot(3)
proj.set_axis_linking(ProjectionAxisLinking.SameScale)
assert proj.equal_aspect_ratio()      # square panes come with the same scale
```

`proj.set_equal_aspect_ratio(True)` keeps the panes square on their own.

In the inspector, a projection plot has a properties panel for these settings, and its panes are listed under it, each with its axes and its own plot properties.

Panes are named after their axis labels ("X-Y"). With long labels, give them short names; they stay when the labels or pairs change:

```python
import numpy as np
from SciQLopPlots import GraphType, SciQLopNDProjectionPlot

proj = SciQLopNDProjectionPlot(3)
proj.set_axis_labels(["X GSM [R_E]", "Y GSM [R_E]", "Z GSM [R_E]"])
proj.set_pane_names(["XY", "YZ", "ZX"])

# One boundary drawn in every pane, shown once in the legend.
proj.set_shared_legend(True)
phi = np.linspace(0, 2 * np.pi, 100)
pieces = [proj.subplot(i).plot(10 * np.cos(phi), 12 * np.sin(phi), labels=["bow shock"],
                               graph_type=GraphType.ParametricCurve)
          for i in range(proj.subplot_count())]
proj.group("bow shock", pieces)
```

A group on a projection plot can hold curves from any pane, or whole trajectories. Grouping one pane's piece of a trajectory raises `ValueError`: group the trajectory instead.

## Signal processing

`SciQLopPlots.dsp` filters, transforms and summarises time series. It works on plain NumPy arrays and needs no plot and no `QApplication`.

It is built for real measurements:

- **Gaps are handled for you.** Data is split where samples are missing, and each piece is processed on its own.
- **It is fast.** The work runs in C++, on several threads, with Python's global lock released. Other Python threads keep running meanwhile.
- **Types are kept.** `float32` data gives `float32` results.

```python
import numpy as np
from SciQLopPlots import dsp

t = np.arange(0, 600, 0.5)                          # seconds, one sample every 0.5 s
b = np.column_stack([np.sin(t / 30), np.cos(t / 30), 0.2 * np.sin(t / 5)])   # 3 components

t_out, magnitude = dsp.reduce(t, b, "norm")         # |B| at each time
assert magnitude.shape == t.shape
```

### Arrays in, arrays out

Every function takes the same two arrays:

- **`x`**: the sample times, a 1-D array of seconds. It is converted to `float64`. It must increase.
- **`y`**: the values. Either 1-D, or 2-D with one row per time and one column per component: shape `(n, k)`, like the `plot()` functions take.

![x is a 1-D array of n times, y has n rows and k columns; reduce turns y into one value per row](images/dsp-layout.svg)

`y` keeps its type when it is `float64`, `float32` or `int32`. Other integer and float types, `int64` included, are computed as `float64`, and the result is `float64`.

`datetime64` times are not converted for you either. Use seconds: `x = times.astype("datetime64[ns]").astype(np.int64) / 1e9`.

Most functions return a new `(x, y)` pair. The spectral ones return one result per segment (see [Spectra](#spectra)).

### Gaps

Instruments miss samples: a telemetry drop, a calibration pause, a data hole. A filter or a rolling window that runs straight across such a hole mixes data from both sides. That gives values that never existed.

So the functions first look for gaps:

1. They take the median time step of `x`.
2. A step longer than `gap_factor` times the median (3 by default) is a gap.
3. The data is split there into segments, and each segment is processed on its own.
4. The results are joined back, with one row of NaN at each gap, stamped at the middle of the gap. A plot breaks its line on a NaN, so the hole stays visible.

![Gap handling: samples split at a gap, each segment processed alone, outputs joined with a NaN row](images/dsp-gaps.svg)

```python
import numpy as np
from SciQLopPlots import dsp

t = np.r_[np.arange(0, 100.0), np.arange(200, 300.0)]   # a 100 s hole in 1 s data
y = np.sin(t / 10)

assert dsp.split_segments(t, y) == [(0, 100), (100, 200)]   # [start, end) row ranges

t_out, smooth = dsp.rolling_mean(t, y, 5)
assert len(t_out) == len(t) + 1                     # one extra row: the NaN at the gap
assert t_out[100] == 149.5 and np.isnan(smooth[100])
```

Two parameters control this:

- **`gap_factor`** (default 3): how many median steps make a gap. Raise it for jittery sampling, lower it to catch shorter holes.
- **`has_gaps=False`**: skip the search and treat the data as one segment. Use it when you know the sampling is regular: it saves time on large arrays, and no NaN row is added.

`int32` values have no NaN. Their gap rows hold 0 instead.

### Filters

Four filters, in two pairs:

| Function | Filter | Phase |
|---|---|---|
| `fir_filter(x, y, coeffs)` | FIR, from its taps | causal: delays the signal |
| `filtfilt(x, y, coeffs)` | FIR, run forward then backward | zero phase: no delay |
| `iir_sos(x, y, sos)` | IIR, as second-order sections | causal: delays the signal |
| `sosfiltfilt(x, y, sos)` | IIR, run forward then backward | zero phase: no delay |

`filtfilt` and `sosfiltfilt` give the same results as `scipy.signal.filtfilt` and `scipy.signal.sosfiltfilt`, edges included. Use them to clean data you then look at. Use the causal pair when the output must only depend on the past, as in a real-time filter.

The coefficients must have the same type as `y`. With `float32` data, pass `coeffs.astype(np.float32)`.

Here a 0.5 Hz wave is buried in noise. A 101-tap low-pass FIR, built with NumPy alone, removes the noise. `fir_filter` lags by half the filter, 50 samples (0.5 s). `filtfilt` does not lag.

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, dsp

fs = 100.0                                          # samples per second
t = np.arange(0, 20, 1 / fs)
rng = np.random.default_rng(0)
raw = np.sin(2 * np.pi * 0.5 * t) + 0.5 * rng.standard_normal(t.size)

taps = 101                                          # windowed-sinc low-pass at 2 Hz
n = np.arange(taps) - (taps - 1) / 2
coeffs = np.sinc(2 * 2.0 / fs * n) * np.hamming(taps)
coeffs /= coeffs.sum()

_, causal = dsp.fir_filter(t, raw, coeffs)
_, zero_phase = dsp.filtfilt(t, raw, coeffs)

plot = SciQLopPlot()
plot.plot(t, raw, labels=["raw"])
plot.plot(t, causal, labels=["fir_filter: delayed"])
plot.plot(t, zero_phase, labels=["filtfilt: aligned"])
plot.x_axis().set_range(2, 8)
plot.y_axis().set_range(-2.5, 2.5)
```

![A noisy wave, its causal FIR output lagging behind, and its zero-phase output on top of the wave](images/dsp-filters.png)

For IIR filters, design the sections with SciPy:

```python
import numpy as np
from scipy import signal
from SciQLopPlots import dsp

t = np.arange(0, 20, 0.01)
raw = np.sin(2 * np.pi * 0.5 * t) + 0.3 * np.sin(2 * np.pi * 20 * t)

sos = signal.butter(4, 2.0, fs=100, output="sos")   # 4th-order low-pass at 2 Hz
_, smooth = dsp.sosfiltfilt(t, raw, sos)
```

`sos` has one row per section, `[b0, b1, b2, a0, a1, a2]`: the format SciPy returns.

### Spectra

`fft` and `spectrogram` turn time into frequency. Frequencies are in hertz when `x` is in seconds: the sampling rate comes from the median time step.

They return a **list, with one result per segment**. A spectrum across a gap would be meaningless, so each segment gets its own.

```python
import numpy as np
from SciQLopPlots import dsp

t = np.arange(0, 10, 0.01)                          # 100 Hz
y = 2 * np.sin(2 * np.pi * 5 * t)                   # amplitude 2, at 5 Hz

[(freqs, magnitude)] = dsp.fft(t, y, window="rectangular")    # one segment, one result
assert np.isclose(freqs[magnitude.argmax()], 5.0)
assert np.isclose(magnitude.max(), 1.0)             # amplitude / 2
```

The magnitude is `|FFT| / N`, one-sided. A sine of amplitude A peaks at A/2 with `window="rectangular"`, and lower with a tapered window: A/4 with `"hann"`, the default. The windows are `"hann"`, `"hamming"`, `"blackman"`, `"flattop"` and `"rectangular"`. For 2-D `y`, `magnitude` has one column per component.

`spectrogram` cuts one column of `y` (`col`, 0 by default) into windows of `window_size` samples. Each window gives one power spectrum, stamped at the time of its centre sample.

![Spectrogram windows of window_size samples, overlapping by overlap samples, each giving one spectrum](images/dsp-spectrogram-windows.svg)

`overlap` is how many samples two neighbouring windows share. 0 means windows that touch without overlapping. The default, `None`, means half a window. The power is `|FFT / N|²`.

Each result is `(t, f, power)`, and `power` has shape `(len(t), len(f))`. That is what a colour map takes, so it plots directly:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, ColorGradient, dsp

fs = 100.0
t = np.arange(0, 120, 1 / fs)
rng = np.random.default_rng(1)
y = np.sin(2 * np.pi * (1 + 0.15 * t) * t) + 0.3 * rng.standard_normal(t.size)   # rising tone

[(st, f, power)] = dsp.spectrogram(t, y, window_size=256, overlap=192)

plot = SciQLopPlot()
spectrum = plot.plot(st, f, power, name="power")
spectrum.set_gradient(ColorGradient.Viridis)
spectrum.set_z_log_scale(True)
```

![A spectrogram of a tone rising from 1 Hz to over 30 Hz](images/dsp-spectrogram.png)

A segment shorter than `window_size` gives empty arrays.

### Rolling statistics

`rolling_mean`, `rolling_std` and `rolling_percentile` slide a window along the time axis. `window` counts **samples**, not seconds: with one sample every 4 s, `window=15` covers one minute.

The window is centred on each sample. It shrinks near the ends of each segment instead of padding, and it never crosses a gap. NaN samples inside it are skipped.

![A rolling window centred on a sample, shrinking at the edges, stopping at a gap, skipping NaN samples](images/dsp-rolling-window.svg)

The output has the input's times, plus the gap rows. `rolling_std` is the sample standard deviation (divided by n − 1).

`rolling_percentile` with `q=50`, the rolling median, ignores spikes that drag a mean away:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot, dsp

t = np.arange(0, 600, 1.0)
rng = np.random.default_rng(2)
y = np.sin(t / 60) + 0.1 * rng.standard_normal(t.size)
y[rng.choice(t.size, 25, replace=False)] += 4       # spikes

_, mean = dsp.rolling_mean(t, y, 31)
_, median = dsp.rolling_percentile(t, y, 31, q=50)

plot = SciQLopPlot()
plot.plot(t, y, labels=["data with spikes"])
plot.plot(t, mean, labels=["rolling mean"])
plot.plot(t, median, labels=["rolling median"])
plot.x_axis().set_range(0, 600)
plot.y_axis().set_range(-1.5, 5.5)
```

![Spiky data, its rolling mean pulled up by the spikes, its rolling median following the signal](images/dsp-rolling.png)

When a window holds only NaN, all three give NaN. `rolling_std` also gives NaN when only one value is left, like `np.nanstd(..., ddof=1)`.

### Reductions

`reduce(x, y, op)` combines the columns of each row into one value. `op` is `"sum"`, `"mean"`, `"min"`, `"max"` or `"norm"` (the square root of the sum of squares). NaN values are skipped. A row of only NaN gives NaN for `"mean"`, `"min"` and `"max"`. It gives 0 for `"sum"` and `"norm"`, like `np.nansum`.

`reduce_axes` does the same for data whose columns hide several dimensions. A particle instrument, for example, may store 32 energies × 16 angles × 8 angles as 4096 columns per time. Give the shape, and the axes to reduce:

![reduce_axes: 12 columns read as 4 energies by 3 angles; summing over angles leaves 4 columns](images/dsp-reduce-axes.svg)

```python
import numpy as np
from SciQLopPlots import dsp

t = np.arange(10.0)
counts = np.ones((10, 32 * 16 * 8), dtype=np.float32)      # energy × theta × phi per row

_, energy_spectrum = dsp.reduce_axes(t, counts, shape=(32, 16, 8), axes=(1, 2), op="sum")
assert energy_spectrum.shape == (10, 32)                   # one column per energy
assert energy_spectrum[0, 0] == 16 * 8
```

Columns are read in C order, NumPy's default: the last axis changes fastest. `reduce_axes` adds no gap rows.

`column_percentile(y, q)` goes the other way: it reduces **time** away and keeps the columns. It is a quick background estimate for a spectrogram:

```python
import numpy as np
from SciQLopPlots import dsp

rng = np.random.default_rng(3)
power = rng.exponential(1.0, size=(500, 64))        # 500 times × 64 frequencies
background = dsp.column_percentile(power, q=10)      # one value per frequency
cleaned = power - background                         # broadcasts over the rows
assert background.shape == (64,)
```

It skips NaN, and matches `np.nanpercentile`.

### Resampling and missing values

`resample(x, y, target_dt=...)` puts each segment on a regular grid, by linear interpolation. The grid starts at the segment's first sample. Without `target_dt`, the step is the median step of `x`.

`interpolate_nan(x, y, max_consecutive=1)` fills short runs of NaN by linear interpolation between their neighbours. Runs longer than `max_consecutive`, and runs at either end, stay NaN.

```python
import numpy as np
from SciQLopPlots import dsp

t = np.array([0.0, 1.0, 2.5, 4.0])
y = np.array([0.0, 1.0, 2.5, 4.0])
t_reg, y_reg = dsp.resample(t, y, target_dt=1.0)
assert list(t_reg) == [0.0, 1.0, 2.0, 3.0, 4.0]

y = np.array([1.0, np.nan, 3.0, np.nan, np.nan, 6.0])
filled = dsp.interpolate_nan(np.arange(6.0), y)                # runs of 1 only
assert np.isnan(filled[3]) and filled[1] == 2.0
```

### Good to know

- **Check names.** An unknown `window` or `op` raises `ValueError` and lists the valid ones.
- **Call it from a thread.** The functions release Python's global lock while they compute, so a worker thread can filter while the interface stays responsive.
- **Mind empty windows.** Over only NaN, sums and norms give 0, like `np.nansum`. Everything else gives NaN. With `int32` data, which has no NaN, those places hold 0.
- **Sort `x`.** The functions don't check that times increase. Unsorted times give wrong results, without an error.

## Export

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
x = np.linspace(0, 10, 1000)
plot.plot(x, np.sin(x), labels=["sin"])

plot.save("figure.png", 1200, 800)   # raster, width and height in pixels
plot.save("figure.pdf")              # vector, current size
plot.save("figure.svg", 800, 500)    # vector, for the web or to edit
plot.save("figure.out", format="png")  # format= wins over the extension
```

The format follows the extension: pdf, svg, png, jpg (or jpeg) and bmp. `format=` names it
instead, in any case (`"PNG"`, `".jpeg"`). Panels export all their plots together: `panel.save("panel.pdf")`.
A save that fails raises `OSError` (a missing folder, say), an unknown format or extension `ValueError`.

`plot.to_bytes("png", 800, 500)` returns the same image as bytes, without a file of yours, for a notebook, a web page or an e-mail. It takes the format first, then `save`'s width, height, scale and quality, on plots and panels alike.

## Building an application

SciQLopPlots also has the widgets SciQLop is built from: an inspector, a product browser, and graphs fed by another process. Use them to build your own application around the plots.

### The inspector

`PropertiesPanel` shows every panel, its plots and what they draw as a tree, with an editor for the selected object below it. Panels show up in it by themselves.

```python
from PySide6.QtCore import Qt
from PySide6.QtWidgets import QDockWidget, QMainWindow
from SciQLopPlots import PropertiesPanel, SciQLopMultiPlotPanel

window = QMainWindow()
window.setCentralWidget(SciQLopMultiPlotPanel())
dock = QDockWidget("Properties", window)
dock.setWidget(PropertiesPanel(dock))
window.addDockWidget(Qt.DockWidgetArea.RightDockWidgetArea, dock)
```

`InspectorView` is the tree alone. Selecting a row selects the object on its plot, and the Delete key removes it.

Add your own section to an object's editor with an `InspectorExtension`:

```python
import numpy as np
from PySide6.QtWidgets import QLabel
from SciQLopPlots import InspectorExtension, SciQLopPlot

class Provenance(InspectorExtension):
    def section_title(self):
        return "Provenance"

    def build_widget(self, parent):
        return QLabel("calibrated 2025-04-12, level 2", parent)

plot = SciQLopPlot()
x = np.linspace(0, 10, 100)
graph = plot.plot(x, np.sin(x), labels=["B"])
graph.add_inspector_extension(Provenance(graph))
```

Graphs, their components, plots, axes and panels take extensions. `priority()` orders the sections, lowest first. `remove_inspector_extension` takes one away.

### Metadata

Every graph keeps a dictionary of your own, for example where its data comes from: `plot.plot(..., metadata={"product": "amda/b_gse"})`, then `graph.metadata()` and `graph.set_metadata({...})`. The library does not read it.

### The product browser

`ProductsView` is a searchable tree of data products. Fill it through `ProductsModel.instance()`, and drag products from it onto a panel:

```python
import numpy as np
from SciQLopPlots import (ParameterType, PlotDragNDropCallback, ProductsModel, ProductsModelNode,
                          ProductsModelNodeType, ProductsView, SciQLopMultiPlotPanel)

model = ProductsModel.instance()
model.add_node([], ProductsModelNode("ACE"))                    # a folder
model.add_node(["ACE"], ProductsModelNode(
    "B_gse", "my_provider", {"units": "nT"},
    ProductsModelNodeType.PARAMETER, ParameterType.Vector))      # a product in it

browser = ProductsView()

class PlotProducts(PlotDragNDropCallback):
    def __init__(self, parent):
        super().__init__(ProductsModel.mime_type(), True, parent)

    def call(self, plot, mime_data):
        for path in ProductsModel.decode_mime_data(mime_data):   # e.g. ["ACE", "B_gse"]
            x = np.linspace(0, 10, 100)
            plot.plot(x, np.sin(x), labels=["/".join(path)])

panel = SciQLopMultiPlotPanel()
panel.add_accepted_mime_type(PlotProducts(panel))
```

- The search box takes free text and `field:value` filters on the metadata.
- Search results are ranked. `set_external_scores` adds a ranking of your own, such as how often each product is used, and `set_signal_weight` and `set_score_merge_strategy` set how the rankings combine. The [API reference](api.md) lists them.
- `Icons.add_icon(name, icon)` registers an icon that nodes name in their `icon` argument.
- `tests/manual-tests/advanced/products.py` loads a whole inventory from JSON.

### Data from another process

A remote graph asks for data with a signal and takes it from a slot, so the data can come from another thread, process or machine:

```python
import numpy as np
from SciQLopPlots import SciQLopPlot

plot = SciQLopPlot()
graph = plot.add_remote_line_graph(["B"])
channel = graph.remote_channel()

def answer(requested):
    x = np.linspace(requested.start(), requested.stop(), 1000)
    channel.set_data(x, np.sin(x))     # or channel.request_done() when there is nothing

channel.data_requested.connect(answer)
plot.x_axis().set_range(0, 10)
```

- `add_remote_line_graph`, `add_remote_curve`, `add_remote_waterfall`, `add_remote_color_map` and `add_remote_histogram2d` make the remote kinds.
- `data_requested` fires with the range to fetch, with the same coalescing, cache and [prefetch margin](#fetch-a-margin-around-the-view) as a data function.
- Answer with `set_data(...)` (or `set_data_colored(data, color)`). If there is nothing to send, call `request_done()`, so the graph stops showing itself busy.

## Threads

Plots live on the GUI thread. You can still call them from another thread:

- **Setters queue themselves.** A setter called from another thread (`set_visible`, `set_title`,
  `set_range`, `add_plot`, ...) runs on the GUI thread a moment later and returns at once.
- **Bad arguments still raise in your thread.** A wrong value, a null object, a component filled
  against itself, an unknown edit mode: the setter checks these before it queues itself.
- **Mistakes that depend on the plot's state only warn.** The count of labels or colours, a column
  past the last, a fill whose component is in another graph, a bin range below zero with log bins:
  these are checked on the GUI thread, after earlier queued calls. From another thread they print
  a warning there and raise nothing.
- **Data setters run in your thread, on purpose.** `set_data`, `set_data_and_color`,
  `set_color_data`, `set_values`, `set_binned`, `set_time_values` and `set_color_values` read the
  arrays you pass while you still hold them, and `data_changed` fires before they return, in the
  order you called them.
- **Factories refuse other threads.** `plot()`, `create_plot()`, `plot.text()` and the other item factories
  hand an object back, so they raise `RuntimeError` off the GUI thread.
- **`set_x_axis` / `set_y_axis` run in the calling thread.** The plot calls them itself while it
  arranges its graphs, on the GUI thread. Call them there too.
- **Protected hooks are for subclasses.** `_visible()`, `_set_color()` and the other `_x` hooks are
  where a subclass plugs in. Called from Python on a library object, they run the base default
  (most raise `NotImplementedError`), not the class's own code. Call the public method instead.
- **Deleting from a slot.** A slot can delete a graph, an item, a span or a timeline from its own
  signal: `plot.remove(item)` from the item's own signal is safe. It must not delete the plot or panel that is emitting from inside its own mouse or
  keyboard event: `shiboken6.delete(plot)` in a selection slot triggered by a click crashes, as Qt
  forbids it. Use `plot.deleteLater()` or the panel's `remove_plot`.

## Performance tips

- **Give it everything.** Millions of points are fine: each graph is downsampled to the screen resolution in a background thread. Don't decimate yourself.
- **No need to convert.** `float32` values, integer values and `(n, k)` row-major arrays (NumPy's default) are read in place.
- **Keep data functions lean.** They hold Python's global lock while they run; slow pure-Python loops there slow down every other fetch. Do the heavy work in NumPy or a C extension, which release the lock.
- **Use a prefetch margin** for raw-data sources ([above](#fetch-a-margin-around-the-view)).
- **Profile with the built-in tracer** when something is slow:

```python
import os, tempfile
import numpy as np
from SciQLopPlots import SciQLopPlot, tracing

trace = os.path.join(tempfile.gettempdir(), "sciqlop-trace.json")
with tracing.session(trace):
    plot = SciQLopPlot()
    x = np.linspace(0, 10, 1_000_000)
    plot.plot(x, np.sin(x), labels=["big"])
# open the JSON file in https://ui.perfetto.dev
```

Or set `SCIQLOP_TRACE=/path/trace.json` in the environment to trace a whole run.

## Troubleshooting

**The window never appears, or Qt aborts at start.** Create the `QApplication` before any plot, and call `app.exec()` (or run inside an application that already has an event loop). On a headless machine, set `QT_QPA_PLATFORM=offscreen` for scripts that only export files.

**`Keys (x) must be float64`.** Convert `x` with `x.astype(np.float64)`. For `datetime64`, see [Time series](#time-series).

**The plot is empty.** Check that the axis range covers your data (`plot.rescale_axes()`). For a data function, check it returns arrays for the ranges it is asked, not `None`.

**A data function's changes don't show.** The same range is not fetched twice. Call `graph.invalidate_cache()` after changing what the function returns.

**`unsupported keyword 'metaData'`.** The keyword is `metadata=` now, like every other snake_case argument.

**`NotImplementedError: <kind> is not supported by <class>`.** That plot class cannot hold this kind of graph. For example, a time-series plot cannot hold a histogram. Use a `SciQLopPlot`, or call `plot()` on a panel, which creates a suitable plot.

**`TypeError` about `plot_type`, or `ValueError` on a panel.** `plot_type` is for panels only. On a panel, a list of arrays always makes a projection, so leave `plot_type` out or pass `PlotType.Projections`.

**A camelCase name works but isn't documented.** It has a snake_case twin, and the camelCase one is deprecated: on panels `set_selected`, `add_widget`, `remove_widget`, `index_of` and the `selection_changed` signal; on spans `selection_changed`; on `MultiPlotsVSpanCollection` `add_object`, `remove_object`. `addWidget`, `removeWidget`, `indexOf` and the legend's `is_visible` warn. The others cannot: `setSelected` and the signals are Qt connection targets, and a Python wrapper would cut those connections. `LineTermination.SPikeArrow` is `SpikeArrow`.

**Deprecated calls.** The item constructors (`SciQLopTextItem(plot, ...)`, `SciQLopVerticalSpan(plot, ...)`, `MultiPlotsVerticalSpan(panel, ...)` and the rest) work but warn: use `plot.text(...)`, `plot.vertical_span(...)`, `panel.vertical_span(...)` and the other factories. `remove_plottable(graph)` and `remove_group(group)` forward to `plot.remove(...)` and warn. The index and name forms of `remove_plottable` warn too: to remove by index or name, write `plot.remove(plot.plottable(i))` or `plot.remove(plot.plottable("name"))`. A missing index or name gives `None`, and `plot.remove(None)` raises `ValueError`, while the old call did nothing. `save_pdf`, `save_svg`, `save_png`, `save_jpg` and `save_bmp` work but warn: use `save(path, ...)`, which picks the format from the extension, or `save(path, format="png")`.

**Spans and lines.** The factories return two classes, `SciQLopSpan` and `SciQLopStraightLine`, for every kind of span and line and on plots and panels alike. Their accessors are methods.
- The old classes stay for code that uses them: `SciQLopVerticalSpan`, `SciQLopHorizontalSpan`, `SciQLopRectangularSpan`, `MultiPlotsVerticalSpan`, `SciQLopVerticalLine`, `SciQLopHorizontalLine` and `MultiPlotsVerticalLine`. Their constructors were already deprecated and still warn. `MultiPlotsVSpanCollection.create_span` and interactive span creation (`span_created`) still build them, with their old defaults.
- On the old panel classes the state is still read and written as attributes: `span.range`, `span.selected = True`, `line.position = 3.0`. On what the factories return, the same names are methods: `span.range()`, `span.set_selected(True)`, `line.set_position(3.0)`.
- Deprecated calls, each with a warning: `plot.rectangular_span(k, v)` (use `plot.span(key_range=k, value_range=v)`), `movable=` on the line factories (use `read_only=`, which means the opposite), and `movable()` / `set_movable()` on the old line classes (`SciQLopStraightLine`, `SciQLopVerticalLine`, `SciQLopHorizontalLine`) and on text, ellipse and pixmap items (use `read_only()` and `set_read_only()`). The text, pixmap and ellipse factories take `read_only=` (default True) where `movable` (default False) was: `movable=` warns, a positional bool raises `TypeError` rather than silently mean the opposite. `SciQLopStraightLine(plot, ...)` warns too: use `plot.straight_line(...)`.
- A `SciQLopStraightLine` built by the deprecated constructor now has `position()` as a method; the old property stays on `SciQLopVerticalLine` and `SciQLopHorizontalLine`.
- The plot line factories take the colour second and `read_only` third. A bool in the colour slot raises `TypeError` instead of becoming a colour, on plot and panel factories alike.
- The factory defaults are the same on plots and panels: spans are grey with alpha 100 and editable, lines are black and read-only. `panel.vertical_line` used to give a grey, draggable line: pass `color=QColor(100, 100, 100), read_only=False` to keep that.

**Something else.** Open an issue at https://github.com/SciQLop/SciQLopPlots/issues with a small script that shows it.

## Changes in 0.53

0.53 cleans up the API. Most old names still work and warn with `DeprecationWarning` ("... is deprecated: use ..."): run your code with `python -W error::DeprecationWarning` to find them. [Troubleshooting](#troubleshooting) lists them. These changes break code without a warning:

- **`name` is a method** on graphs, plots and panels: `x.name()` and `x.set_name(s)`. An old assignment (`x.name = "s"`) still renames and warns, but code that only tests or compares it, like `if plot.name:` or `plot.name == "x"`, now always sees a bound method: grep every `.name`.
- **Time values go through one conversion**: date strings must be ISO 8601, so `"2020-01-01 10:00:00 UTC"` now raises `ValueError` (drop the zone name, or write `+00:00`). An array of `dtype=object` must hold dates: an object array of numbers, as a mixed pandas column gives, raises `TypeError` (convert it with `.astype(float)`).
- **Timeline state is methods**, like the rest of the API: `tl.style()`, `tl.set_style(TimelineStyle.Bars)`, and the same for `stack`, `edit_modes`, `editable`, `lanes`, `forbid_overlap`, `category_order` and `snap_to`. An old assignment (`tl.style = ...`) still works and warns, but reading `tl.style` without calling it gives the method, so `tl.style == TimelineStyle.Bars` is always false. `edit_modes()` is a list, not a set, and `set_style` / `set_stack` take only the enum members: a string raises `TypeError`.
- **PySide6 6.12.0**: the wheel requires exactly PySide6 and shiboken6 6.12.0, the version PySide6-QtAds 5.1.1.1 requires. An environment that pins 6.11 cannot install it.
- **Python 3.12 or later**: PySide6 6.12.0 crashes Python 3.11 (it drops a reference to `None` on every call that returns nothing, [PYSIDE-3474](https://bugreports.qt.io/browse/PYSIDE-3474)), so 0.53 has no wheel for 3.11. It comes back once PySide fixes the bug.
- **`SciQLopPlotRange.datetime_start()` and `datetime_stop()` return UTC-aware datetimes.** They used to return naive datetimes in the machine's local time, which shifted a range by the UTC offset when fed back in. Compared with a naive datetime, `==` is now always false and `<` raises `TypeError`: compare with aware ones, such as `datetime(..., tzinfo=timezone.utc)`.
- **Keywords are all snake_case**: `add_remote_line_graph(..., metadata=...)` and the other `add_remote_*` take `metadata=`, not `metaData=`, like `plot()`.
- **A string where a SciQLopPlots method takes a list of strings is one item**: `set_lanes("MSA")` makes one lane and `plot(x, y, labels="Bx")` one label. Both used to split the string into letters.
- **The text, pixmap and ellipse factories** take `read_only=` where `movable=` was: a positional bool raises `TypeError`, since it would mean the opposite.
- **The old span and line classes**: `SciQLopHorizontalSpan` and `SciQLopRectangularSpan` take `tooltip=`, not `tool_tip=`, and `MultiPlotsVerticalSpan` / `MultiPlotsVerticalLine` take their panel as the first positional argument, not `panel=`. Better, use the factories (`plot.vertical_span(...)`, `panel.vertical_line(...)`).
- **Overriding in a Python subclass**: a subclass of a plot or a panel can still override `span`, `straight_line`, `text`, `pixmap`, `ellipse`, `curved_line`, `histogram` or the `save_*` methods for its own callers, but the library's C++ code no longer calls these overrides, for example when `vertical_span` builds its span. The same holds for `tooltip` and `movable` on items.

