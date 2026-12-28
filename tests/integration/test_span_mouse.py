"""Span mouse handling: left button only, a drag threshold, drags that end when the release is
lost, the click signal, and the plot's pixel -> key mapping."""
import math

import numpy as np
import pytest
from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QFocusEvent, QGuiApplication, QMouseEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QMenu

from SciQLopPlots import SciQLopPlot, SciQLopPlotRange as R
from conftest import canvas_of, plots_of, process_events, record, scoped_host

L = Qt.MouseButton.LeftButton
RB = Qt.MouseButton.RightButton
NONE = Qt.MouseButton.NoButton
CLICK_TOLERANCE = 3  # pixels: up to there a press and release is a click, past it a drag


@pytest.fixture(params=["plot", "panel"])
def host(request, qtbot):
    host = scoped_host(request.param, qtbot)
    host.resize(800, 600)
    host.show()
    qtbot.waitExposed(host)
    wait_for_margin_alignment(qtbot)
    release_leaked_buttons(host)
    process_events()
    return host


def wait_for_margin_alignment(qtbot):
    """A panel aligns its plots' margins on a 16 ms debounce after showing (VPlotsAlign).
    Mouse events sent before then see one pixel scale, the assertions after it another."""
    qtbot.wait(100)


def release_leaked_buttons(widget):
    """An earlier test may leave Qt believing the left button is still down."""
    if QGuiApplication.mouseButtons() & L:
        QTest.mouseRelease(widget, L, Qt.KeyboardModifier.NoModifier, QPoint(1, 1))
    assert not QGuiApplication.mouseButtons() & L


@pytest.fixture
def span(host):
    return host.span(key_range=R(2.0, 8.0))


@pytest.fixture
def canvas(host):
    return canvas_of(plots_of(host)[0])


def centre(canvas):
    return QPoint(canvas.width() // 2, canvas.height() // 2)


def send(canvas, kind, pos, button, buttons):
    event = QMouseEvent(kind, QPointF(pos), QPointF(canvas.mapToGlobal(pos)), button, buttons,
                        Qt.KeyboardModifier.NoModifier)
    QApplication.sendEvent(canvas, event)
    process_events()


def press(canvas, pos, button=L):
    send(canvas, QEvent.Type.MouseButtonPress, pos, button, button)


def move(canvas, pos, buttons=L):
    send(canvas, QEvent.Type.MouseMove, pos, NONE, buttons)


def release(canvas, pos, button=L):
    send(canvas, QEvent.Type.MouseButtonRelease, pos, button, NONE)


def moved(pos, dx):
    return QPoint(pos.x() + dx, pos.y())


# --- the invariant: a span moves only while the left button is held ---------------------------

def test_a_span_never_moves_without_the_left_button_held(span, canvas):
    """Alt-tab or a popup ate the release: the next hover must not drag the span."""
    seen = record(span.range_changed)
    p = centre(canvas)
    press(canvas, p)
    for dx in (30, 80, 150):
        move(canvas, moved(p, dx), NONE)
    assert (span.range(), seen) == (R(2.0, 8.0), [])


# --- left button only -------------------------------------------------------------------------

def test_a_right_drag_never_moves_a_span(span, canvas):
    seen = record(span.range_changed)
    p = centre(canvas)
    press(canvas, p, RB)
    for dx in (20, 40, 60):
        move(canvas, moved(p, dx), RB)
    release(canvas, moved(p, 60), RB)
    assert (span.range(), seen) == (R(2.0, 8.0), [])


# --- the drag threshold -----------------------------------------------------------------------

def test_a_jitter_within_the_click_tolerance_leaves_the_range_bit_identical(span, canvas):
    seen = record(span.range_changed)
    p = centre(canvas)
    press(canvas, p)
    move(canvas, moved(p, 2))
    move(canvas, moved(p, CLICK_TOLERANCE))
    release(canvas, moved(p, 2))
    assert (span.range(), seen) == (R(2.0, 8.0), [])


def test_a_jitter_within_the_click_tolerance_still_selects(span, canvas):
    p = centre(canvas)
    press(canvas, p)
    move(canvas, moved(p, CLICK_TOLERANCE))
    release(canvas, moved(p, CLICK_TOLERANCE))
    assert span.selected()


def test_a_drag_of_a_few_pixels_moves_the_span_by_as_much(span, canvas, host):
    """Small corrections were ignored under the platform's drag distance: 10 pixels, minutes of data."""
    p = centre(canvas)
    press(canvas, p)
    for dx in range(1, 6):
        move(canvas, moved(p, dx))
    release(canvas, moved(p, 5))
    plot = plots_of(host)[0]
    assert math.isclose(span.range()[0] - 2.0, plot.key_at_pixel(405) - plot.key_at_pixel(400), rel_tol=1e-6)


def test_a_drag_that_comes_back_to_the_press_restores_the_range(span, canvas):
    p = centre(canvas)
    press(canvas, p)
    for dx in (2, 5, 8, 5, 2, 0):
        move(canvas, moved(p, dx))
    release(canvas, p)
    assert (span.range()[0], span.range()[1]) == pytest.approx((2.0, 8.0))


def test_a_real_drag_moves_the_span_by_the_whole_mouse_delta(span, canvas, host):
    p = centre(canvas)
    axis = plots_of(host)[0].x_axis().range()
    press(canvas, p)
    for dx in range(2, 42, 2):
        move(canvas, moved(p, dx))
    release(canvas, moved(p, 40))
    shift = span.range()[0] - 2.0
    assert shift > 0
    assert math.isclose(span.range()[1] - 8.0, shift)
    plot = plots_of(host)[0]
    assert math.isclose(plot.key_at_pixel(400 + 40) - plot.key_at_pixel(400), shift, rel_tol=1e-6)
    assert axis == plots_of(host)[0].x_axis().range()


def test_an_edge_resize_waits_for_the_click_tolerance_too(span, canvas, host):
    plot = plots_of(host)[0]
    x = round(canvas.mapFrom(plot, QPointF(pixel_of(plot, 2.0), 0)).x())
    p = QPoint(x, canvas.height() // 2)
    seen = record(span.range_changed)
    press(canvas, p)
    move(canvas, moved(p, 2))
    release(canvas, moved(p, 2))
    assert (span.range(), seen) == (R(2.0, 8.0), [])


def pixel_of(plot, key):
    """The plot widget x where key_at_pixel crosses `key` (bisection, the mapping is monotonic)."""
    lo, hi = 0.0, float(plot.width())
    for _ in range(60):
        mid = (lo + hi) / 2
        if plot.key_at_pixel(mid) < key:
            lo = mid
        else:
            hi = mid
    return (lo + hi) / 2


# --- the crosshair during a drag --------------------------------------------------------------

@pytest.mark.parametrize("key", [2.0, 5.0], ids=["resize", "move"])
def test_the_crosshair_follows_the_mouse_during_a_drag(span, canvas, host, qtbot, key):
    plot = plots_of(host)[0]
    plot.set_crosshair_enabled(True)
    p = QPoint(round(canvas.mapFrom(plot, QPointF(pixel_of(plot, key), 0)).x()), canvas.height() // 2)
    press(canvas, p)
    for dx in (20, 40):
        qtbot.wait(20)  # hover updates are limited to 60 a second
        move(canvas, moved(p, dx))
        under_the_mouse = plot.key_at_pixel(canvas.mapTo(plot, moved(p, dx)).x())
        assert plot.crosshair_key() == pytest.approx(under_the_mouse)
    release(canvas, moved(p, 40))


# --- a lost release ends the drag -------------------------------------------------------------

def test_a_lost_release_mid_drag_keeps_the_dragged_range(span, canvas):
    p = centre(canvas)
    press(canvas, p)
    for dx in range(2, 42, 2):
        move(canvas, moved(p, dx))
    dragged = span.range()
    assert dragged != R(2.0, 8.0)
    for dx in (80, 150):
        move(canvas, moved(p, dx), NONE)
    assert span.range() == dragged


def test_a_right_click_whose_release_is_lost_does_not_move_the_span(span, canvas):
    seen = record(span.range_changed)
    p = centre(canvas)
    press(canvas, p, RB)
    for dx in (30, 80):
        move(canvas, moved(p, dx), NONE)
    assert (span.range(), seen) == (R(2.0, 8.0), [])


@pytest.mark.parametrize("event", ["deactivate", "focus_out", "leave"])
def test_the_drag_ends_when_the_plot_loses_the_mouse(span, canvas, event):
    seen = record(span.range_changed)
    p = centre(canvas)
    press(canvas, p)
    lose_the_mouse(canvas, event)
    for dx in (30, 80):
        move(canvas, moved(p, dx))
    release(canvas, moved(p, 80))
    assert (span.range(), seen) == (R(2.0, 8.0), [])


def lose_the_mouse(canvas, event):
    if event == "deactivate":
        QApplication.sendEvent(canvas, QEvent(QEvent.Type.WindowDeactivate))
    elif event == "focus_out":
        QApplication.sendEvent(canvas, QFocusEvent(QEvent.Type.FocusOut,
                                                   Qt.FocusReason.ActiveWindowFocusReason))
    else:
        QApplication.sendEvent(canvas, QEvent(QEvent.Type.Leave))
    process_events()


def test_the_drag_ends_when_a_popup_opens(span, canvas, qtbot):
    seen = record(span.range_changed)
    p = centre(canvas)
    press(canvas, p)
    menu = QMenu(canvas)
    menu.addAction("Edit attributes")
    menu.popup(canvas.mapToGlobal(p))
    qtbot.waitUntil(menu.isVisible)
    menu.close()
    process_events()
    for dx in (30, 80):
        move(canvas, moved(p, dx))
    release(canvas, moved(p, 80))
    assert (span.range(), seen) == (R(2.0, 8.0), [])


def clicks(span):
    seen = []
    span.clicked.connect(lambda pos, button: seen.append((pos, button)))
    return seen


# --- clicked ----------------------------------------------------------------------------------

def test_a_click_emits_clicked_once_in_plot_coordinates(span, canvas, host):
    plot = plots_of(host)[0]
    seen = []
    span.clicked.connect(lambda pos, button: seen.append((pos, button)))
    p = centre(canvas)
    press(canvas, p)
    release(canvas, p)
    assert len(seen) == 1
    pos, button = seen[0]
    assert button == L
    assert pos == QPointF(canvas.mapTo(plot, p))


def test_a_jitter_within_the_click_tolerance_is_a_click(span, canvas):
    seen = clicks(span)
    p = centre(canvas)
    press(canvas, p)
    move(canvas, moved(p, CLICK_TOLERANCE))
    release(canvas, moved(p, CLICK_TOLERANCE))
    assert len(seen) == 1


def test_a_drag_is_not_a_click(span, canvas):
    seen = clicks(span)
    p = centre(canvas)
    press(canvas, p)
    for dx in range(2, 42, 2):
        move(canvas, moved(p, dx))
    release(canvas, moved(p, 40))
    assert seen == []


def test_a_right_click_and_a_read_only_click_are_clicks(span, canvas):
    seen = []
    span.clicked.connect(lambda pos, button: seen.append(button))
    p = centre(canvas)
    press(canvas, p, RB)
    release(canvas, p, RB)
    span.set_read_only(True)
    press(canvas, p)
    release(canvas, p)
    assert seen == [RB, L]


def test_clicking_beside_the_span_is_not_a_click(span, canvas, host):
    plot = plots_of(host)[0]
    seen = clicks(span)
    x = round(canvas.mapFrom(plot, QPointF(pixel_of(plot, 9.0), 0)).x())
    p = QPoint(x, canvas.height() // 2)
    press(canvas, p)
    release(canvas, p)
    assert seen == []


# --- key_at_pixel -----------------------------------------------------------------------------

def test_key_at_pixel_takes_plot_widget_coordinates_on_every_plot(span, host):
    """A click's plot widget x, through key_at_pixel, compares with the span's keys."""
    for plot in plots_of(host):
        x2 = pixel_of(plot, 2.0)
        assert 0 < x2 < plot.width()
        assert math.isclose(plot.key_at_pixel(x2), 2.0, abs_tol=1e-6)
        assert plot.key_at_pixel(x2 - 1) < 2.0 < plot.key_at_pixel(x2 + 1)


def test_pixel_key_range_counts_from_the_plot_area_not_the_widget(span, host):
    plot = plots_of(host)[0]
    area_x2 = span.pixel_key_range()[0]
    assert pixel_of(plot, 2.0) - area_x2 > 10  # the y axis sits in between


def test_key_at_pixel_works_with_the_crosshair_off(host):
    plot = plots_of(host)[0]
    plot.set_crosshair_enabled(False)
    assert math.isnan(plot.crosshair_key())
    assert 0.0 < plot.key_at_pixel(plot.width() / 2) < 10.0


def test_key_at_pixel_on_a_log_axis(qtbot):
    plot = SciQLopPlot()
    x = np.logspace(0, 3, 50)
    plot.plot(x, x)
    plot.x_axis().set_log(True)
    plot.x_axis().set_range(R(1.0, 1000.0))
    plot.resize(800, 600)
    plot.show()
    qtbot.waitExposed(plot)
    process_events()
    x10, x100 = pixel_of(plot, 10.0), pixel_of(plot, 100.0)
    x1000 = pixel_of(plot, 1000.0)
    assert math.isclose(x100 - x10, x1000 - x100, abs_tol=1e-3)
    assert math.isclose(plot.key_at_pixel(x100), 100.0, rel_tol=1e-6)
