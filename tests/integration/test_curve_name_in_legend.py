"""The name of an XY curve shows in the legend, as a line's does.

Regression: a curve has one legend row per column, named after its labels; with a name and no
labels the rows were blank, and setting the name later changed nothing.
"""
import numpy as np
import pytest

from SciQLopPlots import GraphType

X = np.linspace(0.0, 10.0, 50)
ONE, TWO = np.sin(X), np.stack([np.sin(X), np.cos(X)], axis=1)


def _curve(plot, y, **kwargs):
    return plot.plot(X, y, graph_type=GraphType.ParametricCurve, **kwargs)


def _rows(plot):
    return plot.legend().row_labels()


def test_a_name_given_at_creation(plot):
    _curve(plot, ONE, name="orbit")
    assert _rows(plot) == ["orbit"]


def test_a_name_for_two_columns(plot):
    _curve(plot, TWO, name="orbit")
    assert _rows(plot) == ["orbit[0]", "orbit[1]"]


def test_the_rows_follow_a_new_name(plot):
    curve = _curve(plot, TWO, name="orbit")
    curve.set_name("path")
    assert _rows(plot) == ["path[0]", "path[1]"]


def test_a_column_that_comes_later_is_named_too(plot):
    curve = _curve(plot, ONE, name="orbit")
    curve.set_data(X, TWO)
    assert _rows(plot) == ["orbit[0]", "orbit[1]"]
    curve.set_data(X, ONE)
    assert _rows(plot) == ["orbit"]


@pytest.mark.parametrize("y, labels", [(ONE, ["a"]), (TWO, ["a", "b"])], ids=["one", "two"])
def test_labels_win_over_the_name(plot, y, labels):
    curve = _curve(plot, y, name="orbit", labels=labels)
    assert _rows(plot) == labels
    curve.set_name("path")
    assert _rows(plot) == labels


def test_labels_set_later_are_kept(plot):
    curve = _curve(plot, TWO, name="orbit")
    curve.set_labels(["x", "orbit[1]"])
    curve.set_name("path")
    assert _rows(plot)[0] == "x"


def test_a_curve_from_a_function_follows_its_name(plot, qtbot):
    curve = _curve_from_function(plot, name="orbit")
    qtbot.waitUntil(lambda: _rows(plot) == ["orbit[0]", "orbit[1]"], timeout=3000)
    curve.set_name("path")
    assert _rows(plot) == ["path[0]", "path[1]"]


def _curve_from_function(plot, **kwargs):
    curve = plot.plot(lambda start, stop: (X, TWO), graph_type=GraphType.ParametricCurve, **kwargs)
    curve.set_range(plot.x_axis().range())
    return curve


def test_a_panel_names_it_the_same_way(panel):
    plot, _ = panel.plot(X, ONE, graph_type=GraphType.ParametricCurve, name="orbit")
    assert _rows(plot) == ["orbit"]
