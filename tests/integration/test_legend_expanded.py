"""A multi-column graph's legend row opened from code, to show the name and colour of each column."""
import numpy as np
import pytest

from conftest import process_events
from test_legend_click_after_toggle import _click_at, _show

X = np.arange(20.0)
TWO = np.column_stack([X, 2 * X])


def _graph(plot):
    return plot.plot(X, TWO, labels=["a", "b"], name="v")


def _row_height(plot):
    plot.replot(True)
    return plot.legend().row_rect(0).height()


def test_an_expanded_row_has_a_line_per_column(qtbot, plot):
    graph = _graph(plot)
    _show(qtbot, plot)
    folded = _row_height(plot)
    assert graph.legend_expanded() is False
    graph.set_legend_expanded(True)
    assert graph.legend_expanded() is True and _row_height(plot) > 2 * folded
    graph.set_legend_expanded(False)
    assert graph.legend_expanded() is False and _row_height(plot) == folded


def _click_header(plot, lines):
    rect = plot.legend().row_rect(0)
    top = rect.center()
    top.setY(rect.top() + rect.height() // (2 * lines))
    _click_at(plot, top)


def test_a_click_on_the_header_still_folds_it(qtbot, plot):
    graph = _graph(plot)
    graph.set_legend_expanded(True)
    _show(qtbot, plot)
    _click_header(plot, lines=3)
    assert graph.legend_expanded() is False


@pytest.mark.parametrize("hide_first", [False, True])
@pytest.mark.parametrize("expanded", [False, True])
def test_what_a_click_chose_is_kept_when_the_graph_is_shown_in_the_legend(qtbot, plot, expanded, hide_first):
    graph = _graph(plot)
    graph.set_legend_expanded(not expanded)
    _show(qtbot, plot)
    _click_header(plot, lines=1 if expanded else 3)
    assert graph.legend_expanded() is expanded
    if hide_first:
        graph.set_in_legend(False)
    graph.set_in_legend(True)
    assert graph.legend_expanded() is expanded


@pytest.mark.parametrize("expand_while_hidden", [False, True])
def test_a_row_that_comes_back_is_still_expanded(qtbot, plot, expand_while_hidden):
    graph = _graph(plot)
    _show(qtbot, plot)
    if not expand_while_hidden:
        graph.set_legend_expanded(True)
    graph.set_in_legend(False)
    if expand_while_hidden:
        graph.set_legend_expanded(True)
    assert graph.legend_expanded() is True
    graph.set_in_legend(True)
    folded_line = plot.fontMetrics().height()
    assert graph.legend_expanded() is True and _row_height(plot) > 2 * folded_line


def test_it_can_be_asked_before_the_first_data(qtbot, plot):
    graph = plot.plot(lambda start, stop: (X, TWO), labels=["a", "b"])
    graph.set_legend_expanded(True)
    _show(qtbot, plot)
    plot.x_axis().set_range(0.0, 19.0)
    qtbot.waitUntil(lambda: len(graph.components()) == 2, timeout=5000)
    process_events()
    assert graph.legend_expanded() is True and _row_height(plot) > 2 * plot.fontMetrics().height()


def test_a_graph_leaves_the_legend_before_its_first_data(qtbot, plot):
    graph = plot.plot(lambda start, stop: (X, TWO), labels=["a", "b"], name="v")
    assert plot.legend().row_labels() == ["v"]
    graph.set_in_legend(False)
    assert plot.legend().row_labels() == []
    _show(qtbot, plot)
    plot.x_axis().set_range(0.0, 19.0)
    qtbot.waitUntil(lambda: len(graph.components()) == 2, timeout=5000)
    assert plot.legend().row_labels() == []
    graph.set_in_legend(True)
    assert plot.legend().row_labels() == ["v"]
