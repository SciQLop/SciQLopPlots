"""Sorting a big batch by x must not freeze the window: a worker does it, the graph is busy meanwhile."""
import time

import numpy as np
import pytest
from PySide6.QtGui import QGuiApplication, QImage

from SciQLopPlots import ColorGradient, GraphMarkerShape, GraphType, SciQLopPlot, SciQLopPlotRange
from conftest import collect, process_events

N = 300_000
ORDER = np.random.default_rng(5).permutation(N)
X = np.linspace(1.0, 9.0, N)
Y = 3.0 + np.sin(X)
Y2 = np.stack([Y, Y + 2.0], axis=1)


def _scatter(plot, x, y, **kwargs):
    return plot.plot(x, y, graph_type=GraphType.Scatter, marker=GraphMarkerShape.Circle, **kwargs)


@pytest.fixture
def new_plot(qtbot):
    def make():
        plot = SciQLopPlot()
        qtbot.addWidget(plot)
        plot.resize(600, 400)
        plot.show()
        qtbot.waitExposed(plot)
        return plot
    return make


@pytest.fixture
def picture(qtbot, tmp_path):
    def save(plot, wait=True):
        if wait:
            qtbot.waitUntil(lambda: not any(g.busy() for g in plot.plottables()), timeout=10000)
            qtbot.wait(50)
        path = str(tmp_path / "plot.png")
        assert plot.save(path, 600, 400)
        image = QImage(path)
        assert not image.isNull()
        return image
    return save


@pytest.fixture
def same_picture(picture):
    """Compared in a view neither plot had: a line keeps the columns resampled for the first one."""
    def compare(plot, reference):
        images = []
        for p in (reference, plot):
            picture(p)
            p.x_axis().set_range(SciQLopPlotRange(1.5, 8.0))
            p.y_axis().set_range(SciQLopPlotRange(0.0, 10.0))
            images.append(picture(p))
        return images[0] == images[1]
    return compare


def test_the_call_does_not_wait_for_the_sort(new_plot):
    x = np.random.default_rng(0).permutation(3_000_000).astype(float)
    plot = new_plot()
    graph = _scatter(plot, x[:10], x[:10])
    start = time.perf_counter()
    np.argsort(x)
    one_sort = time.perf_counter() - start
    start = time.perf_counter()
    graph.set_data(x, x)
    assert time.perf_counter() - start < one_sort / 4
    assert graph.busy()


def test_the_points_show_once_sorted(new_plot, same_picture):
    plot, reference = new_plot(), new_plot()
    assert _scatter(plot, X[ORDER], Y[ORDER]).busy()
    _scatter(reference, X, Y)
    assert same_picture(plot, reference)


def test_columns_names_and_data_are_there_at_once(new_plot):
    plot = new_plot()
    graph = _scatter(plot, X[ORDER], Y2[ORDER], labels=["a", "b"])
    assert graph.busy()
    assert graph.labels() == ["a", "b"]
    assert (graph.data_range().start(), graph.data_range().stop()) == (1.0, 9.0)
    np.testing.assert_array_equal(np.asarray(graph.data()[0]), X[ORDER])


def test_the_first_view_fits_every_point(new_plot, picture):
    plot, reference = new_plot(), new_plot()
    _scatter(plot, X[ORDER], Y[ORDER]), _scatter(reference, X, Y)
    picture(plot), picture(reference)
    for axis in ("x_axis", "y_axis"):
        assert getattr(plot, axis)().range() == getattr(reference, axis)().range()


def test_a_view_set_meanwhile_wins(new_plot, picture):
    plot = new_plot()
    _scatter(plot, X[ORDER], Y[ORDER])
    plot.x_axis().set_range(SciQLopPlotRange(3.0, 4.0))
    plot.y_axis().set_range(SciQLopPlotRange(-7.0, 7.0))
    picture(plot)
    assert plot.x_axis().range() == SciQLopPlotRange(3.0, 4.0)
    assert plot.y_axis().range() == SciQLopPlotRange(-7.0, 7.0)


def test_an_image_saved_at_once_shows_the_points(new_plot, picture):
    plot, reference = new_plot(), new_plot()
    _scatter(plot, X[ORDER], Y[ORDER])
    early = picture(plot, wait=False)
    _scatter(reference, X, Y)
    assert early == picture(reference, wait=False)


@pytest.mark.parametrize("batch", ["sorted", "shuffled"])
def test_a_saved_image_is_not_dimmed_once_the_points_are_there(new_plot, picture, qtbot, batch):
    plot = new_plot()
    graph = _scatter(plot, X, Y)
    bright = picture(plot)
    graph.set_busy(True)
    qtbot.waitUntil(lambda: picture(plot, wait=False) != bright, timeout=5000)
    if batch == "shuffled":
        graph.set_data(X[ORDER], Y[ORDER])
    graph.set_busy(False)
    assert picture(plot, wait=False) == bright


def test_a_panel_saved_at_once_shows_the_points(panel, tmp_path):
    def saved(x, y):
        panel.clear()
        process_events()
        panel.plot(x, y, graph_type=GraphType.Scatter)
        path = str(tmp_path / "panel.png")
        assert panel.save(path, 600, 400)
        return QImage(path)
    assert saved(X[ORDER], Y[ORDER]) == saved(X, Y)


@pytest.mark.parametrize("colour_when", ["at once", "later"])
def test_the_colours_follow(new_plot, picture, same_picture, colour_when):
    plot, reference = new_plot(), new_plot()
    graph = _scatter(plot, X[ORDER], Y[ORDER])
    if colour_when == "later":
        picture(plot)
    graph.set_color_data(X[ORDER], ColorGradient.Jet)
    _scatter(reference, X, Y).set_color_data(X, ColorGradient.Jet)
    assert same_picture(plot, reference)


@pytest.mark.parametrize("last", ["shuffled", "sorted", "small"])
def test_the_last_batch_wins(new_plot, same_picture, last):
    x, y = {"shuffled": (X[ORDER], 1.0 + Y[ORDER]), "sorted": (X, 1.0 + Y),
            "small": (X[ORDER[:500]], 1.0 + Y[ORDER[:500]])}[last]
    plot, reference = new_plot(), new_plot()
    graph = _scatter(plot, X[ORDER], Y[ORDER])
    graph.set_data(X[ORDER[::-1]], Y[ORDER])
    graph.set_data(x, y)
    by_x = np.argsort(x)
    _scatter(reference, x[by_x], y[by_x])
    assert same_picture(plot, reference)


def test_the_previous_picture_stays_until_the_next_is_ready(new_plot, qtbot, picture):
    if QGuiApplication.platformName() == "offscreen":
        pytest.skip("a plot widget draws nothing there")
    plot = new_plot()
    graph = _scatter(plot, X, Y)
    picture(plot)
    graph.set_data(X[ORDER], Y[ORDER])
    assert graph.busy()
    image = plot.grab().toImage()
    ink = sum(image.pixelColor(300, row) != image.pixelColor(5, 5) for row in range(image.height()))
    assert ink > 5


def test_a_function_graph_shows_its_points(new_plot, qtbot, same_picture):
    plot, reference = new_plot(), new_plot()
    plot.x_axis().set_range(SciQLopPlotRange(0.0, 10.0))
    reference.x_axis().set_range(SciQLopPlotRange(0.0, 10.0))
    calls = []
    plot.plot(lambda start, stop: (calls.append(1), X[ORDER], Y[ORDER])[1:],
                      graph_type=GraphType.Scatter, marker=GraphMarkerShape.Circle)
    qtbot.waitUntil(lambda: bool(calls), timeout=5000)
    _scatter(reference, X, Y)
    assert same_picture(plot, reference)


def test_a_graph_deleted_while_sorting(new_plot, qtbot):
    plot = new_plot()
    for _ in range(5):
        graph = _scatter(plot, X[ORDER], Y[ORDER])
        graph.set_data(X[ORDER], Y[ORDER])
        plot.remove(graph)
        del graph
        collect()
    qtbot.wait(300)
    assert plot.plottables() == []


def test_a_waterfall_too(new_plot, same_picture):
    plot, reference = new_plot(), new_plot()
    assert plot.plot(X[ORDER], Y2[ORDER], graph_type=GraphType.Waterfall).busy()
    reference.plot(X, Y2, graph_type=GraphType.Waterfall)
    assert same_picture(plot, reference)
