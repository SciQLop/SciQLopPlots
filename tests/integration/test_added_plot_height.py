"""A plot added to a panel gets a fair share of its height.

Regression: once the heights had been set (a timeline takes its natural height, the user drags a
separator), Qt's splitter gave a new plot only its minimum: 53 px of 800.
"""
import numpy as np
import pytest
from PySide6.QtWidgets import QSplitter

from SciQLopPlots import PlotType

X = np.linspace(0.0, 1e5, 100)


@pytest.fixture
def shown_panel(panel, qtbot):
    panel.resize(900, 800)
    panel.show()
    qtbot.waitExposed(panel)
    return panel


def _add_plot(panel, qtbot, index=-1):
    plot, _ = panel.line(X, np.sin(X), plot_type=PlotType.TimeSeries, index=index)
    qtbot.wait(80)
    return plot


def _add_timeline(panel, qtbot, index=-1):
    plot, timeline = panel.add_timeline(index=index)
    timeline.set_intervals([0, 10], [5, 15], lane=["A", "B"])
    qtbot.waitUntil(lambda: plot.minimumHeight() > 0 and plot.height() == plot.minimumHeight(),
                    timeout=2000)
    return plot


def _splitter(panel):
    return panel.findChildren(QSplitter)[0]


@pytest.mark.parametrize("timeline_index", [-1, 0], ids=["below", "above"])
def test_after_a_timeline_the_plots_share_the_rest(shown_panel, qtbot, timeline_index):
    first = _add_plot(shown_panel, qtbot)
    timeline = _add_timeline(shown_panel, qtbot, timeline_index)
    second = _add_plot(shown_panel, qtbot)
    third = _add_plot(shown_panel, qtbot)
    heights = [p.height() for p in (first, second, third)]
    assert max(heights) - min(heights) <= 3, heights
    assert timeline.height() <= timeline.minimumHeight() + 3


def test_a_plot_after_only_a_timeline_takes_the_rest(shown_panel, qtbot):
    timeline = _add_timeline_alone(shown_panel, qtbot)
    plot = _add_plot(shown_panel, qtbot)
    assert plot.height() > 3 * timeline.height()


def _add_timeline_alone(panel, qtbot):
    plot, timeline = panel.add_timeline()
    timeline.set_intervals([0, 10], [5, 15], lane=["A", "B"])
    qtbot.waitUntil(lambda: plot.minimumHeight() > 0, timeout=2000)
    return plot


def test_heights_the_user_chose_keep_their_proportions(shown_panel, qtbot):
    tall, small = _add_plot(shown_panel, qtbot), _add_plot(shown_panel, qtbot)
    _splitter(shown_panel).setSizes([600, 200])
    qtbot.wait(50)
    added = _add_plot(shown_panel, qtbot)
    assert tall.height() == pytest.approx(3 * small.height(), rel=0.05)
    assert added.height() == pytest.approx((tall.height() + small.height()) / 2, rel=0.05)


def test_a_stretched_plot_counts_for_its_stretch(shown_panel, qtbot):
    double, single = _add_plot(shown_panel, qtbot), _add_plot(shown_panel, qtbot)
    shown_panel.set_plot_stretch(double, 2)
    qtbot.wait(50)
    added = _add_plot(shown_panel, qtbot)
    assert added.height() == pytest.approx(single.height(), abs=5)
    assert double.height() == pytest.approx(2 * single.height(), rel=0.05)


def test_moving_a_plot_leaves_every_height_alone(shown_panel, qtbot):
    first, second = _add_plot(shown_panel, qtbot), _add_plot(shown_panel, qtbot)
    _splitter(shown_panel).setSizes([600, 200])
    qtbot.wait(50)
    before = first.height(), second.height()
    shown_panel.move_plot(first, 1)
    qtbot.wait(50)
    assert (first.height(), second.height()) == pytest.approx(before, abs=5)
