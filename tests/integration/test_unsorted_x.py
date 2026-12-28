"""A graph draws its points by increasing x, whatever order they come in.

Regression: x was taken as sorted without a check, so a scatter of two measured quantities (B
against density) came out blank or with most of its points missing.
"""
import numpy as np
import pytest
from PySide6.QtGui import QImage

from SciQLopPlots import ColorGradient, GraphMarkerShape, GraphType, SciQLopPlot, SciQLopPlotRange

N = 60
ORDER = np.random.default_rng(3).permutation(N)
X = np.linspace(1.0, 9.0, N)
Y = np.sin(X)
Y2 = np.stack([np.sin(X), np.cos(X)], axis=1)

SHAPES = {
    "one column": Y,
    "float32": Y.astype(np.float32),
    "integers": np.arange(N, dtype=np.int16) % 7,
    "rows first": Y2,
    "columns first": np.asfortranarray(Y2),
}


def reordered(y):
    return np.asfortranarray(y[ORDER]) if y.ndim == 2 and y.flags.f_contiguous else y[ORDER]


@pytest.fixture
def picture(qtbot, tmp_path):
    def draw(x, y, graph_type=GraphType.Scatter, configure=lambda graph: None, after=None,
             view=(0.0, 10.0)):
        plot = SciQLopPlot()
        qtbot.addWidget(plot)
        graph = plot.plot(x, y, graph_type=graph_type, marker=GraphMarkerShape.Circle)
        configure(graph)
        if after is not None:
            graph.set_data(*after)
        plot.x_axis().set_range(SciQLopPlotRange(*view))
        plot.y_axis().set_range(SciQLopPlotRange(-2.0, 8.0))
        path = str(tmp_path / "plot.png")
        assert plot.save(path, 600, 400)
        image = QImage(path)
        assert not image.isNull()
        return image
    return draw


@pytest.mark.parametrize("view", [(0.0, 10.0), (3.0, 6.0)], ids=["whole", "zoomed"])
@pytest.mark.parametrize("graph_type", [GraphType.Scatter, GraphType.Line], ids=["scatter", "line"])
@pytest.mark.parametrize("y", SHAPES.values(), ids=SHAPES.keys())
def test_the_picture_is_the_one_of_the_sorted_points(picture, y, graph_type, view):
    assert (picture(X[ORDER], reordered(y), graph_type, view=view) == picture(X, y, graph_type, view=view))


def test_the_colours_stay_with_their_points(picture):
    sorted_points = picture(X, Y, configure=lambda g: g.set_color_data(X, ColorGradient.Jet))
    assert picture(X[ORDER], Y[ORDER],
                   configure=lambda g: g.set_color_data(X[ORDER], ColorGradient.Jet)) == sorted_points


def test_kept_colours_follow_new_points_in_another_order(picture):
    """Colours are per sample: the first one goes with the first x given, in every batch."""
    back = np.arange(N)[::-1]
    new_first = picture(X[back], Y[back], configure=lambda g: g.set_color_data(X, ColorGradient.Jet))
    kept = picture(X, Y, configure=lambda g: g.set_color_data(X, ColorGradient.Jet),
                   after=(X[back], Y[back]))
    assert kept == new_first
    assert kept != picture(X, Y, configure=lambda g: g.set_color_data(X, ColorGradient.Jet))


def test_a_point_without_x_is_left_out(picture):
    x, y = X[ORDER].copy(), Y[ORDER]
    x[[0, 7, N - 1]] = np.nan
    there = np.isfinite(x)
    assert picture(x, y, view=(3.0, 6.0)) == picture(x[there], y[there], view=(3.0, 6.0))


def test_only_points_without_x_draw_nothing(picture):
    nothing = np.full(3, np.nan)
    assert picture(nothing, np.zeros(3)) == picture(np.empty(0), np.empty(0))


def test_data_gives_back_what_was_given(plot):
    graph = plot.plot(X[ORDER], Y[ORDER], graph_type=GraphType.Scatter)
    x, y = (np.asarray(b) for b in graph.data())
    np.testing.assert_array_equal(x, X[ORDER])
    np.testing.assert_array_equal(y, Y[ORDER])


def test_the_first_view_holds_every_point(plot):
    graph = plot.plot(X[ORDER], Y[ORDER], graph_type=GraphType.Scatter)
    view, data = plot.x_axis().range(), graph.data_range()
    assert (data.start(), data.stop()) == (1.0, 9.0)
    assert view.start() <= 1.0 and view.stop() >= 9.0
