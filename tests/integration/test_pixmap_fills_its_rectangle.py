"""An image is drawn in the rectangle it was given, the right way up.

Regression: the rectangle's width and height were ignored, and the image drawn at its own size.
"""
import numpy as np
import pytest
from PySide6.QtCore import QRectF
from PySide6.QtGui import QColor, QImage, QPainter, QPixmap

from SciQLopPlots import Coordinates, SciQLopPlotRange

TOP, BOTTOM = QColor(255, 0, 255), QColor(0, 255, 255)
EXPORT = 800, 600


@pytest.fixture
def two_tone(plot):
    """20 x 10 pixels, magenta over cyan."""
    pixmap = QPixmap(20, 10)
    pixmap.fill(BOTTOM)
    painter = QPainter(pixmap)
    painter.fillRect(0, 0, 20, 5, TOP)
    painter.end()
    return pixmap


def _box(pixels, colour):
    """(left, top, width, height) of what is painted in exactly this colour."""
    rows, cols = np.nonzero((pixels == [colour.blue(), colour.green(), colour.red()]).all(axis=2))
    assert rows.size, "not drawn"
    return cols.min(), rows.min(), np.ptp(cols) + 1, np.ptp(rows) + 1


def _export(plot, tmp_path):
    path = str(tmp_path / "plot.png")
    assert plot.save(path, *EXPORT)
    image = QImage(path).convertToFormat(QImage.Format_RGB32)
    raw = np.frombuffer(image.constBits(), np.uint8).reshape(image.height(), -1, 4)
    return raw[:, :image.width(), :3].copy()


def _whole(pixels):
    top, bottom = _box(pixels, TOP), _box(pixels, BOTTOM)
    # From the top colour's first row to the bottom one's last: the seam between them is smoothed.
    return top, bottom, (max(top[2], bottom[2]), bottom[1] + bottom[3] - top[1])


@pytest.mark.parametrize("ratio", [1.0, 2.0], ids=["normal", "high DPI"])
def test_a_size_in_pixels(plot, two_tone, tmp_path, ratio):
    two_tone.setDevicePixelRatio(ratio)
    item = plot.pixmap(two_tone, QRectF(100, 100, 200, 120), coordinates=Coordinates.Pixels)
    top, bottom, (width, height) = _whole(_export(plot, tmp_path))
    assert width == pytest.approx(200, abs=3)
    assert height == pytest.approx(120, abs=3)
    assert top[1] < bottom[1]
    assert item.bounding_rectangle() == QRectF(100, 100, 200, 120)


@pytest.mark.parametrize("reversed_y", [False, True], ids=["y up", "y down"])
def test_a_size_in_data_units(plot, two_tone, tmp_path, reversed_y):
    plot.x_axis().set_range(SciQLopPlotRange(0.0, 10.0))
    plot.y_axis().set_range(SciQLopPlotRange(0.0, 10.0))
    plot.y_axis().set_reversed(reversed_y)
    rect = QRectF(2.0, 3.0, 5.0, 4.0)
    # The rectangle's own outline, to compare with: an ellipse touches its four sides.
    outline = QColor(255, 255, 0)
    plot.ellipse(rect, outline, 1.0, outline, coordinates=Coordinates.Data)
    expected = _box(_export(plot, tmp_path), outline)
    plot.pixmap(two_tone, rect, coordinates=Coordinates.Data)
    top, bottom, (width, height) = _whole(_export(plot, tmp_path))
    assert (top[0], top[1]) == pytest.approx(expected[:2], abs=3)
    assert width == pytest.approx(expected[2], abs=4)
    assert height == pytest.approx(expected[3], abs=4)
    assert top[1] < bottom[1], "upside down"


def test_a_deep_zoom_shows_the_part_in_view(plot, two_tone, tmp_path):
    plot.x_axis().set_range(SciQLopPlotRange(4.0, 4.0001))
    plot.y_axis().set_range(SciQLopPlotRange(6.0, 6.0001))
    plot.pixmap(two_tone, QRectF(2.0, 3.0, 5.0, 4.0), coordinates=Coordinates.Data)
    pixels = _export(plot, tmp_path)
    assert _box(pixels, TOP)[2] > 600
    assert not (pixels == [BOTTOM.blue(), BOTTOM.green(), BOTTOM.red()]).all(axis=2).any()
