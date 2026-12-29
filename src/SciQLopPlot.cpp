/*------------------------------------------------------------------------------
-- This file is a part of the SciQLop Software
-- Copyright (C) 2023, Plasma Physics Laboratory - CNRS
--
-- This program is free software; you can redistribute it and/or modify
-- it under the terms of the GNU General Public License as published by
-- the Free Software Foundation; either version 2 of the License, or
-- (at your option) any later version.
--
-- This program is distributed in the hope that it will be useful,
-- but WITHOUT ANY WARRANTY; without even the implied warranty of
-- MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
-- GNU General Public License for more details.
--
-- You should have received a copy of the GNU General Public License
-- along with this program; if not, write to the Free Software
-- Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
-------------------------------------------------------------------------------*/
/*-- Author : Alexis Jeandet
-- Mail : alexis.jeandet@member.fsf.org
----------------------------------------------------------------------------*/
#include <QThread>
#include "SciQLopPlots/ColorScaleController.hpp"
#include "SciQLopPlots/SciQLopPlot.hpp"
#include <stdexcept>
#include "SciQLopPlots/Profiling.hpp"
#include "SciQLopPlots/SciQLopTheme.hpp"
#include "SciQLopPlots/ThreadGuard.hpp"

#include <QFontMetrics>
#include "SciQLopPlots/Inspector/Model/Model.hpp"
#include "SciQLopPlots/Items/SciQLopPlotItem.hpp"
#include "SciQLopPlots/Items/SciQLopTextItem.hpp"
#include "SciQLopPlots/Items/SciQLopPixmapItem.hpp"
#include "SciQLopPlots/Items/SciQLopShapesItems.hpp"
#include "SciQLopPlots/Items/SciQLopStraightLines.hpp"
#include "SciQLopPlots/Items/SciQLopVerticalSpan.hpp"
#include "SciQLopPlots/Items/SciQLopHorizontalSpan.hpp"
#include "SciQLopPlots/Items/SciQLopRectangularSpan.hpp"
#include "SciQLopPlots/Items/SciQLopSpan.hpp"
#include "SciQLopPlots/constants.hpp"
#include <layoutelements/layoutelement-legend-group.h>
#include <plottables/plottable-intervals.h>
#include <plottables/plottable-multigraph.h>
#include <theme.h>

#include <QFileInfo>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <cpp_utils/containers/algorithms.hpp>
#include <limits>
#include <utility>

namespace
{
// A plot holds one colour map of any kind (colormap, histogram2d): they share its colour scale.
// A second used to come back as None, or stacked silently for a 2-D histogram.
[[noreturn]] void refuse_second_color_map()
{
    throw std::runtime_error("this plot already has a colour map and holds only one: remove "
                             "it first (plot.remove) or put the new one on another plot");
}

template <typename ColorMap>
ColorMap* the_only_color_map(ColorMap* created)
{
    if (!created)
        refuse_second_color_map();
    return created;
}
}

namespace
{
// set_log refuses a log scale on a time axis: the half-built histogram goes, so nothing unregistered
// stays on the plot (a second colour map nobody can reach).
template <typename Histogram2D>
void set_bins_log_or_delete(Histogram2D* hist, bool x_bins_log, bool y_bins_log)
{
    try
    {
        hist->set_x_bins_log(x_bins_log);
        hist->set_y_bins_log(y_bins_log);
    }
    catch (...)
    {
        delete hist;
        throw;
    }
}
} // namespace

namespace _impl
{


SciQLopPlot::SciQLopPlot(QWidget* parent) : QCustomPlot { parent }
{
    using namespace Constants;
    setAttribute(Qt::WA_OpaquePaintEvent);
    (void)this->addLayer(LayersNames::Spans, this->layer(LayersNames::Main), QCustomPlot::limAbove);
    this->layer(LayersNames::Spans)->setMode(QCPLayer::lmBuffered);
    this->layer(LayersNames::Spans)->setVisible(true);
    (void)this->addLayer(LayersNames::ColorMap, this->layer(LayersNames::Main), QCustomPlot::limBelow);
    this->layer(LayersNames::ColorMap)->setMode(QCPLayer::lmBuffered);
    this->layer(LayersNames::ColorMap)->setVisible(true);
    setSkipReplotsWhenHidden(true);
    // Tick labels drawn from cached pixmaps (NeoQCP TestTickLabelCache pins the behaviour);
    // each sits on the nearest device pixel, up to half a pixel from where drawText would.
    setPlottingHint(QCP::phCacheLabels, true);
    this->setFocusPolicy(Qt::StrongFocus);
    this->grabGesture(Qt::PinchGesture, Qt::DontStartGestureOnChildren);
    this->grabGesture(Qt::PanGesture, Qt::DontStartGestureOnChildren);

    m_crosshair = new SciQLopCrosshair(this);
    this->setMouseTracking(true);
    this->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom | QCP::iSelectPlottables
                          | QCP::iSelectAxes | QCP::iSelectLegend | QCP::iSelectItems
                          | QCP::iMultiSelect);


    connect(this->xAxis, QOverload<const QCPRange&>::of(&QCPAxis::rangeChanged), this,
            [this](const QCPRange& range)
            { if (!m_suppress_range_signals) Q_EMIT x_axis_range_changed({ range.lower, range.upper }); });
    connect(this->xAxis2, QOverload<const QCPRange&>::of(&QCPAxis::rangeChanged), this,
            [this](const QCPRange& range)
            { if (!m_suppress_range_signals) Q_EMIT x2_axis_range_changed({ range.lower, range.upper }); });
    connect(this->yAxis, QOverload<const QCPRange&>::of(&QCPAxis::rangeChanged), this,
            [this](const QCPRange& range)
            { if (!m_suppress_range_signals) Q_EMIT y_axis_range_changed({ range.lower, range.upper }); });
    connect(this->yAxis2, QOverload<const QCPRange&>::of(&QCPAxis::rangeChanged), this,
            [this](const QCPRange& range)
            { if (!m_suppress_range_signals) Q_EMIT y2_axis_range_changed({ range.lower, range.upper }); });

    m_color_scale = new QCPColorScale(this);
    m_color_scale->setVisible(false);
    // Its default 6 px top/bottom minimum keeps a bar off the widget border without a margin
    // group; in this group it would reach every plot's margins, colour bar or not.
    m_color_scale->setMinimumMargins(QMargins(0, 0, 0, 0));
    auto* vertical_margins = new QCPMarginGroup(this);
    axisRect()->setMarginGroup(QCP::msTop | QCP::msBottom, vertical_margins);
    m_color_scale->setMarginGroup(QCP::msTop | QCP::msBottom, vertical_margins);
    // Number format + precision are managed adaptively by SciQLopPlotColorScaleAxis
    // (precision 0 here would render closely-spaced linear ticks all identical).

    connect(m_color_scale->axis(), QOverload<const QCPRange&>::of(&QCPAxis::rangeChanged), this,
            [this](const QCPRange& range)
            { if (!m_suppress_range_signals) Q_EMIT z_axis_range_changed({ range.lower, range.upper }); });

    this->m_axes.append(new SciQLopPlotAxis(this->xAxis, this, false, "X Axis"));
    this->m_axes.append(new SciQLopPlotAxis(this->yAxis, this, false, "Y Axis"));
    this->m_axes.append(new SciQLopPlotAxis(this->xAxis2, this, false, "X Axis 2"));
    this->m_axes.append(new SciQLopPlotAxis(this->yAxis2, this, false, "Y Axis 2"));
    this->m_axes.append(new SciQLopPlotColorScaleAxis(this->m_color_scale, this, "Color Scale"));

#ifdef QCUSTOMPLOT_USE_OPENGL
    setOpenGl(true, 4);
#endif
    for (auto gesture : { Qt::PinchGesture })
    {
        grabGesture(gesture);
    }
}

SciQLopPlot::~SciQLopPlot()
{
    for (auto plottable : m_plottables)
    {
        disconnect(plottable, nullptr, this, nullptr);
    }
    m_plottables.clear();
    delete m_crosshair;
}

SciQLopPlottableInterface* SciQLopPlot::sqp_plottable(int index)
{
    if (index == -1)
        index = static_cast<int>(std::size(m_plottables)) - 1;
    if (index < 0 || index >= static_cast<int>(std::size(m_plottables)))
        return nullptr;
    return m_plottables[index];
}

SciQLopPlottableInterface* SciQLopPlot::sqp_plottable(const QString& name)
{
    for (auto p : m_plottables)
    {
        if (p->objectName() == name)
            return p;
    }
    return nullptr;
}

const QList<SciQLopPlottableInterface*>& SciQLopPlot::sqp_plottables() const
{
    return m_plottables;
}

SciQLopColorMap* SciQLopPlot::add_color_map(const QString& name, bool y_log_scale, bool z_log_scale)
{
    if (!_holds_color_map())
    {
        m_color_map = new SciQLopColorMap(
            this, this->m_axes[0], this->m_axes[3],
            static_cast<SciQLopPlotColorScaleAxis*>(this->m_axes[4]), name);
        _ensure_colorscale_is_visible(m_color_map);
        _register_plottable_wrapper(m_color_map);
        return m_color_map;
    }
    return nullptr;
}

SciQLopHistogram2D* SciQLopPlot::add_histogram2d(const QString& name, int x_bins, int y_bins,
                                                  bool x_bins_log, bool y_bins_log)
{
    if (_holds_color_map())
        refuse_second_color_map();
    auto hist = new SciQLopHistogram2D(
        this, this->m_axes[0], this->m_axes[1],
        static_cast<SciQLopPlotColorScaleAxis*>(this->m_axes[4]), name, x_bins, y_bins);
    set_bins_log_or_delete(hist, x_bins_log, y_bins_log);
    _ensure_colorscale_is_visible(hist);
    _register_plottable_wrapper(hist);
    return hist;
}

SciQLopHistogram2DFunction* SciQLopPlot::add_histogram2d(GetDataPyCallable&& callable,
                                                          const QString& name, int x_bins,
                                                          int y_bins, bool x_bins_log,
                                                          bool y_bins_log)
{
    if (_holds_color_map())
        refuse_second_color_map();
    auto hist = new SciQLopHistogram2DFunction(
        this, this->m_axes[0], this->m_axes[1],
        static_cast<SciQLopPlotColorScaleAxis*>(this->m_axes[4]), std::move(callable), name,
        x_bins, y_bins);
    set_bins_log_or_delete(hist, x_bins_log, y_bins_log);
    _ensure_colorscale_is_visible(hist);
    _register_plottable_wrapper(hist);
    return hist;
}

SciQLopHistogram* SciQLopPlot::add_histogram(const QString& name, int bins)
{
    auto* hist = new SciQLopHistogram(this, this->m_axes[0], this->m_axes[1], name, bins);
    _register_plottable_wrapper(hist);
    return hist;
}

SciQLopHistogramFunction* SciQLopPlot::add_histogram(GetDataPyCallable&& callable,
                                                     const QString& name, int bins)
{
    auto* hist = new SciQLopHistogramFunction(this, this->m_axes[0], this->m_axes[1],
                                              std::move(callable), name, bins);
    _register_plottable_wrapper(hist);
    return hist;
}

SciQLopTimeline* SciQLopPlot::add_timeline(QCPLaneLayout* layout)
{
    auto* timeline = new SciQLopTimeline(this, layout, this->m_axes[1]);
    _register_plottable_wrapper(timeline);
    return timeline;
}

SciQLopColorMapFunction* SciQLopPlot::add_color_map(GetDataPyCallable&& callable,
                                                    const QString& name, bool y_log_scale,
                                                    bool z_log_scale)
{
    if (!_holds_color_map())
    {
        m_color_map = new SciQLopColorMapFunction(
            this, this->m_axes[0], this->m_axes[3],
            static_cast<SciQLopPlotColorScaleAxis*>(this->m_axes[4]), std::move(callable),
            name);
        _ensure_colorscale_is_visible(m_color_map);
        _register_plottable_wrapper(m_color_map);
        return qobject_cast<SciQLopColorMapFunction*>(m_color_map);
    }
    return nullptr;
}

SciQLopColorMapRemote* SciQLopPlot::add_remote_color_map(const QString& name)
{
    if (!_holds_color_map())
    {
        auto* cmap = new SciQLopColorMapRemote(
            this, this->m_axes[0], this->m_axes[3],
            static_cast<SciQLopPlotColorScaleAxis*>(this->m_axes[4]), name);
        m_color_map = cmap;
        _ensure_colorscale_is_visible(m_color_map);
        _register_plottable_wrapper(m_color_map);
        return cmap;
    }
    return nullptr;
}

SciQLopHistogram2DRemote* SciQLopPlot::add_remote_histogram2d(const QString& name, int x_bins,
                                                               int y_bins)
{
    if (_holds_color_map())
        refuse_second_color_map();
    auto* hist = new SciQLopHistogram2DRemote(
        this, this->m_axes[0], this->m_axes[1],
        static_cast<SciQLopPlotColorScaleAxis*>(this->m_axes[4]), name, x_bins, y_bins);
    _ensure_colorscale_is_visible(hist);
    _register_plottable_wrapper(hist);
    return hist;
}

void SciQLopPlot::minimize_margins()
{
    plotLayout()->setMargins(QMargins(0, 0, 0, 0));
    plotLayout()->setRowSpacing(0);
    for (auto rect : axisRects())
        rect->setMargins(QMargins(0, 0, 0, 0));

    setContentsMargins(0, 0, 0, 0);
    if (auto l = layout(); l != nullptr)
    {
        l->setSpacing(0);
        l->setContentsMargins(0, 0, 0, 0);
    }
}

QMargins SciQLopPlot::minimal_axis_margins()
{
    return QMargins(_minimal_margin(QCP::msLeft), _minimal_margin(QCP::msTop),
                    _minimal_margin(QCP::msRight), _minimal_margin(QCP::msBottom));
}

void SciQLopPlot::replot(RefreshPriority priority)
{
    PROFILE_HERE_N("plot.replot");
    QCustomPlot::replot(priority);
}

void SciQLopPlot::mousePressEvent(QMouseEvent* event)
{
    QCustomPlot::mousePressEvent(event);
}

void SciQLopPlot::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() != Qt::NoButton)
    {
        QCustomPlot::mouseMoveEvent(event);
        return;
    }
    QCustomPlot::mouseMoveEvent(event);
    // Throttle hover updates — plottableAt + itemAt + selectTest + overlay
    // replot are expensive at 1000+ Hz.  60 Hz is plenty for a tooltip.
    if (m_hover_throttle_timer.isValid() && m_hover_throttle_timer.elapsed() < 16)
        return;
    m_hover_throttle_timer.start();
    _update_mouse_cursor(event);
    m_crosshair->update_at_pixel(event->pos());
    if (!std::isnan(m_crosshair->current_key()))
        emit hover_x_changed(m_crosshair->current_key());
}

void SciQLopPlot::enterEvent(QEnterEvent* event)
{
    event->accept();
    QCustomPlot::enterEvent(event);
}

void SciQLopPlot::leaveEvent(QEvent* event)
{
    m_crosshair->hide();
    emit hover_x_changed(std::numeric_limits<double>::quiet_NaN());
    event->accept();
    QCustomPlot::leaveEvent(event);
}

void SciQLopPlot::mouseReleaseEvent(QMouseEvent* event)
{
    QCustomPlot::mouseReleaseEvent(event);
}

void SciQLopPlot::_wheel_zoom(QCPAxis* axis, const double wheelSteps, const QPointF& pos)
{
    const auto factor = qPow(axis->axisRect()->rangeZoomFactor(axis->orientation()), wheelSteps);
    axis->scaleRange(factor,
                     axis->pixelToCoord(axis->orientation() == Qt::Horizontal ? pos.x() : pos.y()));
}

void SciQLopPlot::_pinch_zoom(QPinchGesture* gesture)
{
    QPinchGesture::ChangeFlags changeFlags = gesture->changeFlags();
    if (changeFlags & QPinchGesture::ScaleFactorChanged)
    {
        auto axis = this->xAxis;
        if (gesture->scaleFactor() != 0.)
            axis->scaleRange(1. / gesture->scaleFactor(),
                             axis->pixelToCoord(gesture->centerPoint().x()));
        this->replot(rpQueuedReplot);
    }
}

#ifdef Q_OS_LINUX
void SciQLopPlot::_native_pinch_zoom(QNativeGestureEvent* event)
{
    if (event->gestureType() != Qt::ZoomNativeGesture)
        return;
    const auto factor = 1. + event->value();
    if (factor != 0.)
    {
        auto axis = this->xAxis;
        axis->scaleRange(1. / factor, axis->pixelToCoord(event->position().x()));
        this->replot(rpQueuedReplot);
    }
}
#endif

int SciQLopPlot::_minimal_margin(QCP::MarginSide side)
{
    return 0;
}

void SciQLopPlot::_wheel_pan(QCPAxis* axis, const double wheelSteps)
{
    if (axis->scaleType() == QCPAxis::stLinear)
    {
        axis->moveRange(wheelSteps * m_scroll_factor * QApplication::wheelScrollLines() / 100.
                        * axis->range().size());
    }
    else
    {
        auto size = log10(axis->range().upper) - log10(axis->range().lower);
        if (wheelSteps > 0)
            axis->moveRange(std::pow(
                10, wheelSteps * m_scroll_factor * QApplication::wheelScrollLines() / 100. * size));
        else
            axis->moveRange(1.
                            / std::pow(10,
                                       -wheelSteps * m_scroll_factor
                                           * QApplication::wheelScrollLines() / 100. * size));
    }
}

inline double _signed_length(const QPoint& p)
{
    auto sign = p.y() - p.x();
    return sign < 0 ? -p.manhattanLength() : p.manhattanLength();
}

void SciQLopPlot::wheelEvent(QWheelEvent* event)
{
    const auto pos = event->position();
    const auto wheelSteps = _signed_length(event->angleDelta()) / 120.0;
    auto* ar = this->axisRect();

    // Check axes directly — avoids layerableListAt() which triggers expensive
    // selectTest() on every plottable (O(N) per data point in QCPGraph2).
    for (auto axisType : { QCPAxis::atBottom, QCPAxis::atLeft, QCPAxis::atTop, QCPAxis::atRight })
    {
        auto* ax = ar->axis(axisType);
        if (ax && ax->selectTest(pos, false) >= 0)
        {
            this->_wheel_zoom(ax, wheelSteps, pos);
            event->accept();
            this->replot(rpQueuedReplot);
            return;
        }
    }

    if (ar->rect().contains(pos.toPoint()))
    {
        if (event->modifiers().testFlags(Qt::ShiftModifier | Qt::ControlModifier))
            this->_wheel_pan(ar->axis(QCPAxis::atLeft), wheelSteps);
        else if (event->modifiers().testFlag(Qt::ControlModifier))
            this->_wheel_zoom(ar->axis(QCPAxis::atBottom), wheelSteps, pos);
        else if (event->modifiers().testFlag(Qt::ShiftModifier))
            this->_wheel_zoom(ar->axis(QCPAxis::atLeft), wheelSteps, pos);
        else
            this->_wheel_pan(ar->axis(QCPAxis::atBottom), wheelSteps);
        this->replot(rpQueuedReplot);
        event->accept();
        return;
    }

    // Color scale: zoom directly instead of going through layerableListAt()
    // which calls selectTest() on every plottable.
    if (m_color_scale && m_color_scale->visible()
        && m_color_scale->selectTest(pos, false) >= 0)
    {
        auto* colorAxis = m_color_scale->axis();
        if (colorAxis)
        {
            this->_wheel_zoom(colorAxis, wheelSteps, pos);
            this->replot(rpQueuedReplot);
        }
        event->accept();
        return;
    }

    QCustomPlot::wheelEvent(event);
}

void SciQLopPlot::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape)
    {
        auto items = selectedItems();
        for (auto item : items)
        {
            item->setSelected(false);
        }
        for (auto g : selectedGraphs())
        {
            g->setSelection(QCPDataSelection());
        }
        for (auto l : selectedLegends())
        {
            l->setSelectedParts(QCPLegend::SelectablePart::spNone);
        }
        for (auto a : selectedPlottables())
        {
            a->setSelection(QCPDataSelection());
        }
        for (auto ax : selectedAxes())
        {
            ax->setSelectedParts(QCPAxis::spNone);
        }
        this->replot(rpQueuedReplot);
    }
    QCustomPlot::keyPressEvent(event);
}

bool SciQLopPlot::event(QEvent* event)
{
    auto r = QCustomPlot::event(event);
    if (event->type() == QEvent::ToolTip)
    {
        return this->_handle_tool_tip(event);
    }
    if (event->type() == QEvent::Gesture)
    {
        QGestureEvent* gestureEvent = static_cast<QGestureEvent*>(event);
        if (QGesture* gesture = gestureEvent->gesture(Qt::PinchGesture); gesture != nullptr)
        {
            if (auto p = dynamic_cast<QPinchGesture*>(gesture); p != nullptr)
            {
                _pinch_zoom(p);
                event->accept();
            }
        }
        return true;
    }
#ifdef Q_OS_LINUX
    if (event->type() == QEvent::NativeGesture)
    {
        _native_pinch_zoom(static_cast<QNativeGestureEvent*>(event));
        event->accept();
        return true;
    }
#endif
    return r;
}

void SciQLopPlot::resizeEvent(QResizeEvent* event)
{
    // QRhiWidget::initialize() already runs before resizeEvent on every resize,
    // handling pipeline invalidation, viewport update, and an immediate replot.
    // Calling QCustomPlot::resizeEvent would do a redundant second immediate
    // replot — very expensive during continuous splitter drag.
    setViewport(rect());
    replot(rpQueuedReplot);
    Q_EMIT resized(event->size());
}

void SciQLopPlot::set_crosshair_enabled(bool enabled)
{
    m_crosshair->set_enabled(enabled);
}

bool SciQLopPlot::crosshair_enabled() const
{
    return m_crosshair->enabled();
}

void SciQLopPlot::show_crosshair_at_key(double key)
{
    if (!m_crosshair->enabled())
        return;
    m_crosshair->update_at_key(key);
}

void SciQLopPlot::hide_crosshair()
{
    m_crosshair->hide();
}

bool SciQLopPlot::_update_mouse_cursor(QMouseEvent* event)
{
    const auto item = itemAt(event->pos(), false);
    if (auto sciItem = dynamic_cast<impl::SciQLopPlotItemBase*>(item); sciItem != nullptr)
    {
        this->setCursor(sciItem->cursor(event));
        return true;
    }
    if (auto* intervals = qobject_cast<QCPIntervals*>(plottableAt(event->pos(), false)))
        if (const auto shape = intervals->cursorAt(event->pos()))
        {
            this->setCursor(*shape);
            return true;
        }
    this->setCursor(Qt::ArrowCursor);
    return false;
}

bool SciQLopPlot::_handle_tool_tip(QEvent* event)
{
    QHelpEvent* helpEvent = static_cast<QHelpEvent*>(event);
    {
        auto itm = itemAt(helpEvent->pos(), false);
        if (itm)
        {
            if (auto itm_with_tt = dynamic_cast<impl::SciQlopItemWithToolTip*>(itm); itm_with_tt)
            {
                QToolTip::showText(helpEvent->globalPos(), itm_with_tt->tooltip());
                return true;
            }
        }
    }
    QToolTip::hideText();
    return true;
}

void SciQLopPlot::_update_value_axis_visibility()
{
    // Colormaps read on yAxis2, so a colormap-only plot would draw a left axis
    // nothing is scaled to. An empty plot keeps its axes: there is no data to
    // contradict them yet.
    bool used = m_plottables.isEmpty();
    for (const auto* p : std::as_const(m_plottables))
        used = used || p->y_axis() == m_axes[1];

    // Only ever undo our own hiding: a caller who hid the axis on purpose must
    // not have it reappear underneath them the next time a graph is added.
    if (!used && m_axes[1]->visible())
    {
        m_value_axis_hidden_here = true;
        m_axes[1]->set_visible(false);
    }
    else if (used && m_value_axis_hidden_here)
    {
        m_value_axis_hidden_here = false;
        m_axes[1]->set_visible(true);
    }
}

bool SciQLopPlot::_holds_color_map() const
{
    return std::any_of(m_plottables.cbegin(), m_plottables.cend(), [](SciQLopPlottableInterface* p)
                       { return dynamic_cast<SciQLopColorMapInterface*>(p) != nullptr; });
}

void SciQLopPlot::_register_plottable_wrapper(SciQLopPlottableInterface* plottable)
{
    m_plottables.append(plottable);
    connect(plottable, &SciQLopGraphInterface::destroyed, this,
            [this, plottable]()
            {
                m_plottables.removeOne(plottable);
                if (m_color_map == plottable)
                    m_color_map = nullptr;
                _update_value_axis_visibility();
                emit this->plotables_list_changed();
            });
    connect(plottable, &SciQLopGraphInterface::replot, this,
            [this]() { this->replot(QCustomPlot::rpQueuedReplot); });
    connect(this, &SciQLopPlot::resized, plottable,
            &SciQLopPlottableInterface::parent_plot_resized);
    _update_value_axis_visibility();
    emit this->plotables_list_changed();
}

void _impl::SciQLopPlot::show_color_scale()
{
    if (m_color_scale->visible())
        return;
    m_color_scale->setVisible(true);
    plotLayout()->addElement(axis_rect_row(), 1, m_color_scale);
    applyTheme();
}

int _impl::SciQLopPlot::axis_rect_row() const
{
    for (int i = 0; i < plotLayout()->elementCount(); ++i)
        if (plotLayout()->elementAt(i) == axisRect())
        {
            int row = 0, column = 0;
            plotLayout()->indexToRowCol(i, row, column);
            return row;
        }
    return 0;
}

void _impl::SciQLopPlot::set_title(const QString& title)
{
    if (title.isEmpty())
    {
        if (m_title)
        {
            plotLayout()->remove(m_title);
            plotLayout()->simplify();
        }
    }
    else if (m_title)
        m_title->setText(title);
    else
    {
        plotLayout()->insertRow(0);
        QFont font = this->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() * 1.2);
        m_title = new QCPTextElement(this, title, font);
        plotLayout()->addElement(0, 0, m_title);
        applyTheme();
    }
    replot(QCustomPlot::rpQueuedReplot);
}

void _impl::SciQLopPlot::hide_color_scale()
{
    if (!m_color_scale->visible())
        return;
    m_color_scale->setVisible(false);
    plotLayout()->take(m_color_scale);
    plotLayout()->simplify();
    replot(QCustomPlot::rpQueuedReplot);
}

void _impl::SciQLopPlot::_ensure_colorscale_is_visible(SciQLopColorMap* cmap)
{
    show_color_scale();
    cmap->colorMap()->setColorScale(m_color_scale);
}

void _impl::SciQLopPlot::_ensure_colorscale_is_visible(SciQLopHistogram2D* hist)
{
    show_color_scale();
    hist->histogram()->setColorScale(m_color_scale);
}

QCPAbstractPlottable* SciQLopPlot::plottable(const QString& name) const
{
    for (auto plottable : mPlottables)
    {
        if (plottable->name() == name)
            return plottable;
    }
    return nullptr;
}

}

void SciQLopPlot::_configure_plotable(SciQLopGraphInterface* plottable, const QStringList& labels,
                                      const QList<QColor>& colors, ::GraphType graph_type,
                                      ::GraphMarkerShape marker)
{
    if (!plottable)
        return;

    if (!plottable->components().isEmpty())
    {
        _apply_component_style(plottable, colors, graph_type, marker, labels);
    }
    else
    {
        // Function/remote graphs create their components from the first data
        // batch (lazily, in sync_components) — after this runs. Re-apply the
        // per-component style once they exist, mirroring the static path which
        // calls set_data (creating components) before _configure_plotable.
        // The capture is by value on purpose: this lambda outlives the current
        // stack frame (it runs on a later data_changed), so capturing labels /
        // colors by reference would dangle.
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(
            plottable, QOverload<>::of(&SciQLopGraphInterface::data_changed), this,
            [this, plottable, colors, graph_type, marker, labels, conn]()
            {
                if (!plottable->components().isEmpty())
                {
                    _apply_component_style(plottable, colors, graph_type, marker, labels);
                    QObject::disconnect(*conn);
                }
            });
    }
    _fit_on(plottable, QOverload<>::of(&SciQLopGraphInterface::data_changed),
            [this]() { return m_auto_scale; });
    _rescale_on_request(plottable, false);
}

void SciQLopPlot::_rescale_on_request(SciQLopPlottableInterface* plottable,
                                      bool also_on_auto_scale)
{
    _fit_on(
        plottable, &SciQLopPlottableInterface::request_rescale,
        [this, also_on_auto_scale]()
        { return m_fit_first_data || (also_on_auto_scale && m_auto_scale); },
        true);
}

template <typename Sender, typename Signal, typename Wanted>
void SciQLopPlot::_fit_on(Sender* sender, Signal signal, Wanted wanted, bool first_fit)
{
    // Read the caller's ranges at the emission, then queue the fit with them: each batch keeps
    // its own reading. The axes belong to the GUI thread: the automatic connection reads a batch
    // set from a worker on arrival there instead, and drops it if the plot died meanwhile.
    connect(sender, signal, this,
            [this, sender = QPointer(sender), wanted, first_fit]()
            {
                PendingFit fit { _caller_ranges(), _fit_count(),
                                 first_fit ? sender.data() : nullptr, m_rearm.rearms };
                QMetaObject::invokeMethod(
                    this,
                    [this, wanted, fit = std::move(fit)]()
                    {
                        if (wanted())
                            _fit_once_data_shown(fit);
                    },
                    Qt::QueuedConnection);
            });
}

SciQLopPlot::CallerRanges SciQLopPlot::_caller_ranges() const
{
    Q_ASSERT(QThread::currentThread() == thread()); // the axes belong to the GUI thread
    return _ranges_of(_caller_axes());
}

SciQLopPlot::CallerRanges SciQLopPlot::_ranges_of(const QList<SciQLopPlotAxisInterface*>& axes)
{
    CallerRanges ranges;
    for (auto* axis : axes)
        ranges.append({ axis, axis->range() });
    return ranges;
}

bool SciQLopPlot::_fit_axes_left_alone(const PendingFit& fit)
{
    if (_fit_count() != fit.fit_count)
        return true;
    QList<SciQLopPlotAxisInterface*> moved;
    for (const auto& [axis, range] : fit.caller_ranges)
        if (axis && axis->range() != range)
            moved.append(axis.data());
    // The no-argument overload when nothing moved: a subclass (or a Python one) may override it.
    if (moved.isEmpty())
        rescale_axes();
    else if (_fits_axes_one_by_one())
    {
        auto axes = axes_to_rescale();
        axes.removeIf([&moved](auto* axis) { return moved.contains(axis); });
        rescale_axes(axes);
    }
    else
        return false;
    ++_fit_count();
    return true;
}

void SciQLopPlot::_rearm_pending_fits()
{
    m_rearm = { _caller_ranges(), _fit_count(), nullptr, m_rearm.rearms + 1 };
}

SciQLopPlot::PendingFit SciQLopPlot::_rearmed(const PendingFit& fit) const
{
    if (fit.rearms == m_rearm.rearms)
        return fit;
    return { m_rearm.caller_ranges, m_rearm.fit_count, fit.first_fit_of, m_rearm.rearms };
}

void SciQLopPlot::_fit(const PendingFit& fit)
{
    const bool fitted = _fit_axes_left_alone(_rearmed(fit));
    if (fit.first_fit_of)
        fit.first_fit_of->_first_fit_ran(fitted);
}

void SciQLopPlot::_fit_once_data_shown(PendingFit fit)
{
    const auto data_pending = [impl = static_cast<QCustomPlot*>(m_impl)]()
    {
        for (int i = 0; i < impl->plottableCount(); ++i)
            if (impl->plottable(i)->hasPendingData())
                return true;
        return false;
    };
    if (!data_pending())
    {
        _fit(fit);
        return;
    }
    // One entry per requester (the auto-scale ones share none): the first fit to run serves
    // every later one, and a streaming plot that never paints would grow the list forever.
    if (std::ranges::any_of(m_fits_waiting_for_data, [&fit](const PendingFit& waiting)
                            { return waiting.first_fit_of == fit.first_fit_of; }))
        return;
    m_fits_waiting_for_data.append(std::move(fit));
    if (m_fits_waiting_for_data.size() > 1)
        return;
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_impl, &QCustomPlot::afterReplot, this,
                    [this, conn, data_pending]()
                    {
                        if (data_pending())
                            return;
                        QObject::disconnect(*conn);
                        _run_waiting_fits();
                    });
}

void SciQLopPlot::_run_waiting_fits()
{
    // The first one fits; the others were announced before it, so it serves them, and each
    // graph's first fit is settled on its own.
    for (const auto& waiting : std::exchange(m_fits_waiting_for_data, {}))
        _fit(waiting);
}

SciQLopPlot::Undimmed SciQLopPlot::_ready_for_export()
{
    Undimmed undimmed;
    bool sorted = false;
    for (const auto& plottable : m_impl->sqp_plottables())
    {
        auto* graph = qobject_cast<SciQLopMultiGraphBase*>(plottable);
        const bool sorting = graph && graph->is_sorting();
        if (sorting)
            graph->finish_sorting();
        sorted |= sorting;
        // A graph that has its data stays dimmed on screen a little longer.
        if (sorting || !plottable->busy())
            undimmed.show(qcp_plottables_of(plottable));
    }
    if (sorted)
        _run_waiting_fits();
    return undimmed;
}

void SciQLopPlot::Undimmed::show(const QList<QCPAbstractPlottable*>& plottables)
{
    for (auto* plottable : plottables)
    {
        plottable->setBusyFadeAlpha(1.);
        plottable->setBusyIndicatorSymbol({});
        m_plottables.append(plottable);
    }
}

SciQLopPlot::Undimmed::~Undimmed()
{
    for (const auto& plottable : m_plottables)
    {
        if (!plottable)
            continue;
        plottable->resetBusyFadeAlpha();
        plottable->resetBusyIndicatorSymbol();
    }
}

void SciQLopPlot::_apply_component_style(SciQLopGraphInterface* plottable,
                                         const QList<QColor>& colors, ::GraphType graph_type,
                                         ::GraphMarkerShape marker, const QStringList& labels)
{
    const auto components = plottable->components();
    if (components.isEmpty())
        return;
    if (std::size(colors) == std::size(components))
    {
        plottable->set_colors(colors);
    }
    else
    {
        for (auto& component : components)
        {
            component->set_color(m_color_palette[m_color_palette_index]);
            m_color_palette_index = (m_color_palette_index + 1) % std::size(m_color_palette);
        }
    }
    for (auto& component : components)
    {
        component->set_marker_shape(marker);
        if (graph_type == GraphType::Scatter)
            component->set_line_style(::GraphLineStyle::NoLine);
    }
    _apply_component_labels(plottable, labels);
}

void SciQLopPlot::_apply_component_labels(SciQLopGraphInterface* plottable,
                                          const QStringList& labels)
{
    const auto count = static_cast<int>(std::size(plottable->components()));
    if (count == 0)
        return;
    if (labels.size() == count)
    {
        plottable->set_labels(labels);
        return;
    }
    // No (or mismatched) explicit labels: derive component names from the graph's
    // base name so multi-component callbacks don't render with empty/duplicate
    // names. Only when the caller actually named the graph — never propagate the
    // auto-generated placeholder id ("Line0", …), which is meaningless to users.
    if (!plottable->has_user_name())
        return;
    const QString base = plottable->name();
    if (base.isEmpty())
        return;
    plottable->set_labels(labels_from_name(base, count));
}

SciQLopPlot::SciQLopPlot(QWidget* parent) : SciQLopPlotInterface(parent)
{
    m_impl = new _impl::SciQLopPlot(this);
    m_curve_scale = new ColorScaleController(
        this, [this] { return ColorScaleController::sources_of(m_impl->sqp_plottables()); },
        this);

    this->m_time_axis = new SciQLopPlotDummyAxis(this);
    connect(this->m_time_axis, &SciQLopPlotDummyAxis::range_changed, this,
            &SciQLopPlot::time_axis_range_changed);

    // connect(m_impl, &_impl::SciQLopPlot::x2_axis_range_changed, this,
    //    &SciQLopPlot::time_axis_range_changed);

    this->setLayout(new QVBoxLayout);
    this->layout()->addWidget(m_impl);
    connect(m_impl, &_impl::SciQLopPlot::x_axis_range_changed, this,
            &SciQLopPlot::x_axis_range_changed);
    connect(m_impl, &_impl::SciQLopPlot::x2_axis_range_changed, this,
            &SciQLopPlot::x2_axis_range_changed);
    connect(m_impl, &_impl::SciQLopPlot::y_axis_range_changed, this,
            &SciQLopPlot::y_axis_range_changed);
    connect(m_impl, &_impl::SciQLopPlot::y2_axis_range_changed, this,
            &SciQLopPlot::y2_axis_range_changed);
    connect(m_impl, &_impl::SciQLopPlot::z_axis_range_changed, this,
            &SciQLopPlot::z_axis_range_changed);

    connect(m_impl, &_impl::SciQLopPlot::scroll_factor_changed, this,
            &SciQLopPlot::scroll_factor_changed);

    connect(m_impl, &_impl::SciQLopPlot::plotables_list_changed, this,
            &SciQLopPlot::graph_list_changed);

    connect(m_impl, &_impl::SciQLopPlot::hover_x_changed, this,
            &SciQLopPlot::cursor_time_changed);

    // Forward resize notifications: the impl emits resized(QSize) but the
    // wrapper's public signal is the no-arg resized() from
    // SciQLopPlotInterface — the one Python sees and the one
    // SciQLopNDProjectionPlot's equal-aspect enforcement listens to.
    connect(m_impl, &_impl::SciQLopPlot::resized, this,
            [this](QSize) { Q_EMIT resized(); });

    set_axes_to_rescale(
        QList<SciQLopPlotAxisInterface*> { x_axis(), x2_axis(), y_axis(), y2_axis(), z_axis() });
    this->m_legend = new SciQLopPlotLegend(m_impl->legend, this);
    m_legend->set_visible(true);
    this->minimize_margins();
}

bool SciQLopPlot::has_colormap() const
{
    const auto all = plottables();
    return std::any_of(all.cbegin(), all.cend(), [](SciQLopPlottableInterface* plottable)
                       { return dynamic_cast<SciQLopColorMapInterface*>(plottable) != nullptr; });
}

SciQLopPlot::~SciQLopPlot()
{
    // A theme parented to this plot dies with its children, after m_impl: its destroyed()
    // handler (set_theme) would then call into a deleted widget. Qt only drops our
    // connections in ~QObject, too late for that.
    if (m_theme)
    {
        disconnect(m_theme, nullptr, this, nullptr);
        if (m_theme->qcp_theme())
            disconnect(m_theme->qcp_theme(), nullptr, this, nullptr);
        m_theme->detach(this);
    }
    // Deleting a timeline changes the lane layout; reacting to it here would report a natural
    // height to a container that may itself be mid-destruction.
    if (m_lane_layout)
        disconnect(m_lane_layout, nullptr, this, nullptr);
    disconnect(m_impl, &QCustomPlot::afterLayout, this, &SciQLopPlot::_update_timeline_geometry);
    m_curve_scale->quiesce();
    while (plottables().size() > 0)
    {
        delete plottable(0);
    }
}

namespace
{
// A dtype or shape error must not leave an empty histogram on the plot.
template <typename Fill>
SciQLopHistogram* filled_or_deleted(SciQLopHistogram* hist, Fill&& fill)
{
    try
    {
        fill(hist);
    }
    catch (...)
    {
        delete hist;
        throw;
    }
    return hist;
}

// A histogram's x holds values: it fetches over the time axis (or sync_with), never x.
template <typename FunctionHistogram>
void start_on(FunctionHistogram* hist, QObject* observed)
{
    hist->observe(observed);
    if (auto* axis = qobject_cast<SciQLopPlotAxisInterface*>(observed);
        axis && axis->range().is_valid())
        hist->set_range(axis->range());
}
void start_remote_on(SciQLopPlottableInterface* hist, SciQLopPlotAxisInterface* time_axis)
{
    QObject::connect(time_axis, &SciQLopPlotAxisInterface::range_changed, hist,
                     &SciQLopPlottableInterface::set_range);
    if (time_axis->range().is_valid())
        hist->set_range(time_axis->range());
}
} // namespace

SciQLopHistogram2D* SciQLopPlot::add_histogram2d(const QString& name, int x_bins, int y_bins,
                                                  bool x_bins_log, bool y_bins_log)
{
    auto hist = m_impl->add_histogram2d(name, x_bins, y_bins, x_bins_log, y_bins_log);
    if (hist)
    {
        _configure_color_map(hist, y_bins_log, false);
    }
    return hist;
}

SciQLopHistogram2DFunction* SciQLopPlot::add_histogram2d(GetDataPyCallable&& callable,
                                                          const QString& name, int x_bins,
                                                          int y_bins, bool x_bins_log,
                                                          bool y_bins_log)
{
    auto hist = m_impl->add_histogram2d(std::move(callable), name, x_bins, y_bins,
                                        x_bins_log, y_bins_log);
    if (hist)
    {
        _configure_color_map(hist, y_bins_log, false);
        start_on(hist, time_axis());
    }
    return hist;
}

// The binning is asynchronous: unlike a line, the fit can only come from the result, which
// asks for it on the first result and whenever the edges move.
void SciQLopPlot::_configure_histogram(SciQLopHistogram* hist, const QVariantMap& metadata)
{
    hist->set_metadata(metadata);
    _rescale_on_request(hist, true);
}

SciQLopHistogram* SciQLopPlot::histogram(const SciQLopPyBuffer& values, QString name, int bins,
                                         QVariantMap metadata)
{
    auto* hist = m_impl->add_histogram(name, bins);
    _configure_histogram(hist, metadata);
    return filled_or_deleted(hist, [&values](auto* h) { h->set_values(values); });
}

SciQLopHistogram* SciQLopPlot::histogram(GetDataPyCallable callable, QString name, int bins,
                                         QObject* sync_with, QVariantMap metadata)
{
    auto* hist = m_impl->add_histogram(std::move(callable), name, bins);
    _configure_histogram(hist, metadata);
    start_on(hist, sync_with ? sync_with : time_axis());
    return hist;
}

SciQLopHistogram* SciQLopPlot::bars(const SciQLopPyBuffer& edges, const SciQLopPyBuffer& heights,
                                    QString name, QVariantMap metadata)
{
    auto* hist = m_impl->add_histogram(name);
    _configure_histogram(hist, metadata);
    return filled_or_deleted(hist, [&](auto* h) { h->set_binned(edges, heights); });
}

QCPLaneLayout* SciQLopPlot::lane_layout()
{
    if (!m_lane_layout)
        m_lane_layout = new QCPLaneLayout(this);
    return m_lane_layout;
}

SciQLopTimeline* SciQLopPlot::add_timeline(int lane_height)
{
    SciQLopPlots::require_owner_thread(this, "SciQLopPlot::add_timeline");
    // The first timeline on a plot sets the shared lane height; later ones join it.
    if (!m_lane_layout)
        lane_layout()->setLaneHeight(lane_height);
    return m_impl->add_timeline(lane_layout());
}

void SciQLopPlot::configure_as_timeline(int lane_height)
{
    SCIQLOP_ON_OWNER_THREAD(configure_as_timeline(lane_height));
    auto* layout = lane_layout();
    layout->setLaneHeight(lane_height);
    layout->setPlacement(QCPLaneLayout::plLanes);
    m_impl->axisRect()->setRangeDrag(Qt::Horizontal);
    m_impl->axisRect()->setRangeZoom(Qt::Horizontal);
    // Minimum: the hint (the lanes' natural height) is the least it needs; it may grow.
    auto policy = sizePolicy();
    policy.setVerticalPolicy(QSizePolicy::Minimum);
    setSizePolicy(policy);
    connect(layout, &QCPLaneLayout::changed, this, &SciQLopPlot::_update_timeline_geometry);
    connect(m_impl, &QCustomPlot::afterLayout, this, &SciQLopPlot::_update_timeline_geometry);
    connect(this, &SciQLopPlotInterface::graph_list_changed, this,
            &SciQLopPlot::_move_graphs_to_right_axis);
    _update_timeline_geometry();
}

//! On a timeline plot the left axis holds lanes; any other plottable goes to the right axis.
void SciQLopPlot::_move_graphs_to_right_axis()
{
    for (auto* p : plottables())
        if (!qobject_cast<SciQLopTimeline*>(p) && p->y_axis() == y_axis())
        {
            p->set_y_axis(y2_axis());
            y2_axis()->set_visible(true);
        }
}

//! Room above the first lane for half a lane-name label: an outside tick label the widget border
//! would clip is not drawn at all, so without it the top lane loses its name.
static int timeline_top_margin(const QCPAxis* axis, int lane_height)
{
    const int label_height = QFontMetrics(axis->tickLabelFont()).height();
    return std::max(0, (label_height - lane_height + 1) / 2 + 1);
}

void SciQLopPlot::_update_timeline_geometry()
{
    // An export lays the plot out at the export size (toPixmap sets a temporary viewport);
    // measuring that layout would resize the live widget in the middle of the export.
    if (m_impl->viewport() != m_impl->rect())
        return;
    auto* layout = lane_layout();
    const int top = timeline_top_margin(m_impl->yAxis, layout->laneHeight());
    if (m_impl->plotLayout()->margins().top() != top)
        m_impl->plotLayout()->setMargins(QMargins(0, top, 0, 0));
    // The y axis counts rows: a lane with stacked overlaps spans several.
    m_impl->yAxis->setRangeReversed(true);
    m_impl->yAxis->setRange(0, std::max(1, layout->totalRows()));
    QMap<double, QString> labels;
    for (int lane : layout->displayLanes())
        labels[layout->laneCentreRow(lane)] = layout->laneNames()[lane];
    if (y_axis()->tick_labels() != labels)
        y_axis()->set_tick_labels(labels);
    // Before the plot's first real QCP layout pass (e.g. while it isn't shown yet),
    // axisRect()->height() is still 0: computing "overhead" from that would latch
    // a bogus fixed height. afterLayout() re-runs this once there's a real rect to
    // measure, so it's safe to just wait for that.
    if (m_impl->axisRect()->height() <= 0)
        return;
    const int overhead = height() - m_impl->axisRect()->height();
    // Right after the plot is inserted in a panel it can be 0 px tall while its axis rect
    // still has the previous layout's height: wait for the next layout to measure.
    if (overhead < 0)
        return;
    const int natural = layout->totalHeight() + overhead;
    // The natural height is a floor, not a fixed size: a taller plot spreads its lanes
    // (QCPLaneLayout gives each an equal share of the axis rect in a lanes plot).
    if (layout->visibleLaneCount() > 0 && natural != m_timeline_natural_height)
    {
        const int previous = std::exchange(m_timeline_natural_height, natural);
        setMinimumHeight(natural);
        updateGeometry();
        emit natural_height_changed(previous, natural);
    }
}

QSize SciQLopPlot::sizeHint() const
{
    const QSize hint = SciQLopPlotInterface::sizeHint();
    if (m_timeline_natural_height > 0)
        return { hint.width(), m_timeline_natural_height };
    return hint;
}

SciQLopWaterfallGraph* SciQLopPlot::add_waterfall(const QString& name, const QStringList& labels,
                                                   const QList<QColor>& colors)
{
    auto* wf = m_impl->add_plottable<SciQLopWaterfallGraph>(labels);
    if (wf)
    {
        wf->set_name(name);
        if (!colors.isEmpty())
            wf->set_colors(colors);
    }
    return wf;
}

SciQLopWaterfallGraphFunction* SciQLopPlot::add_waterfall(GetDataPyCallable callable,
                                                          const QString& name,
                                                          const QStringList& labels,
                                                          const QList<QColor>& colors)
{
    auto* wf = m_impl->add_plottable<SciQLopWaterfallGraphFunction>(std::move(callable), labels);
    if (wf)
    {
        wf->set_name(name);
        if (!colors.isEmpty())
            wf->set_colors(colors);
        _connect_callable_sync(wf, nullptr);
    }
    return wf;
}

SciQLopLineGraphRemote* SciQLopPlot::add_remote_line_graph(const QStringList& labels,
                                                           QVariantMap metadata)
{
    auto* g = m_impl->add_plottable<SciQLopLineGraphRemote>(labels, metadata);
    _configure_plotable(g, labels, {}, GraphType::Line, GraphMarkerShape::NoMarker);
    connect(this->x_axis(), &SciQLopPlotAxisInterface::range_changed, g,
            &SciQLopPlottableInterface::set_range);
    return g;
}

SciQLopCurveRemote* SciQLopPlot::add_remote_curve(const QStringList& labels, QVariantMap metadata)
{
    auto* g = m_impl->add_plottable<SciQLopCurveRemote>(labels, metadata);
    _configure_plotable(g, labels, {}, GraphType::ParametricCurve, GraphMarkerShape::NoMarker);
    connect(this->x_axis(), &SciQLopPlotAxisInterface::range_changed, g,
            &SciQLopPlottableInterface::set_range);
    return g;
}

SciQLopWaterfallGraphRemote* SciQLopPlot::add_remote_waterfall(const QStringList& labels,
                                                               QVariantMap metadata)
{
    auto* g = m_impl->add_plottable<SciQLopWaterfallGraphRemote>(labels, metadata);
    _configure_plotable(g, labels, {}, GraphType::Waterfall, GraphMarkerShape::NoMarker);
    connect(this->x_axis(), &SciQLopPlotAxisInterface::range_changed, g,
            &SciQLopPlottableInterface::set_range);
    return g;
}

SciQLopColorMapRemote* SciQLopPlot::add_remote_color_map(const QString& name)
{
    auto* g = the_only_color_map(m_impl->add_remote_color_map(name));
    {
        _configure_color_map(g, false, false);
        connect(this->x_axis(), &SciQLopPlotAxisInterface::range_changed, g,
                &SciQLopPlottableInterface::set_range);
    }
    return g;
}

SciQLopHistogram2DRemote* SciQLopPlot::add_remote_histogram2d(const QString& name, int x_bins,
                                                               int y_bins, bool x_bins_log,
                                                               bool y_bins_log)
{
    auto* hist = m_impl->add_remote_histogram2d(name, x_bins, y_bins);
    if (hist)
    {
        hist->set_x_bins_log(x_bins_log);
        hist->set_y_bins_log(y_bins_log);
        _configure_color_map(hist, y_bins_log, false);
        start_remote_on(hist, time_axis());
    }
    return hist;
}

SciQLopOverlay* SciQLopPlot::overlay()
{
    if (!m_overlay)
    {
        SciQLopPlots::require_owner_thread(this, "SciQLopPlot::overlay");
        m_overlay = new SciQLopOverlay(m_impl->overlay(), this);
    }
    return m_overlay;
}

void SciQLopPlot::set_scroll_factor(double factor) noexcept
{
    m_impl->set_scroll_factor(factor);
    Q_EMIT scroll_factor_changed(factor);
}

double SciQLopPlot::scroll_factor() const noexcept
{
    return m_impl->scroll_factor();
}

void SciQLopPlot::enable_cursor(bool enable) noexcept
{
    set_crosshair_enabled(enable);
}

void SciQLopPlot::set_crosshair_enabled(bool enable)
{
    if (m_impl->crosshair_enabled() == enable)
        return;
    m_impl->set_crosshair_enabled(enable);
    Q_EMIT crosshair_enabled_changed(enable);
}

bool SciQLopPlot::crosshair_enabled() const
{
    return m_impl->crosshair_enabled();
}

void SciQLopPlot::show_crosshair_at_key(double key)
{
    m_impl->show_crosshair_at_key(key);
}

void SciQLopPlot::hide_crosshair()
{
    m_impl->hide_crosshair();
}

double SciQLopPlot::crosshair_key() const
{
    return m_impl->crosshair()->current_key();
}

double SciQLopPlot::key_at_pixel(double x) const
{
    if (!m_impl->xAxis)
        return std::numeric_limits<double>::quiet_NaN();
    return m_impl->xAxis->pixelToCoord(m_impl->mapFrom(this, QPointF(x, 0.)).x());
}

QString SciQLopPlot::crosshair_text() const
{
    return m_impl->crosshair()->tooltip_text();
}

void SciQLopPlot::set_theme(SciQLopTheme* theme)
{
    const bool changed = theme != m_theme;
    if (m_theme && changed)
        m_theme->detach(this);
    if (m_theme)
        disconnect(m_theme, nullptr, this, nullptr);

    m_theme = theme;
    if (theme)
        theme->attach(this);

    if (theme && theme->qcp_theme())
    {
        m_impl->setTheme(theme->qcp_theme());
        m_impl->crosshair()->apply_theme(theme->qcp_theme());
        connect(theme->qcp_theme(), &QCPTheme::changed, this,
                [this]() {
                    if (m_theme && m_theme->qcp_theme())
                        m_impl->crosshair()->apply_theme(m_theme->qcp_theme());
                });
        connect(theme, &SciQLopTheme::changed, this,
                [this]() { apply_selection_style(); });
        connect(theme, &QObject::destroyed, this, [this]() {
            m_impl->setTheme(nullptr);
            apply_selection_style();
            Q_EMIT theme_changed(nullptr);
        });
    }
    else
    {
        m_impl->setTheme(nullptr);
    }

    apply_selection_style();
    if (changed)
        Q_EMIT theme_changed(theme);
}

void SciQLopPlot::deselect_all()
{
    set_selected(false);
    m_impl->deselectAll();
    m_impl->replot(QCustomPlot::rpQueuedReplot);
}

void SciQLopPlot::minimize_margins()
{
    m_impl->minimize_margins();
    setContentsMargins(0, 0, 0, 0);
    if (auto l = layout(); l != nullptr)
    {
        l->setSpacing(0);
        l->setContentsMargins(0, 0, 0, 0);
    }
}

void SciQLopPlot::replot(bool immediate)
{
    PROFILE_HERE_N("plot.replot.dispatch");
    if (immediate)
        m_impl->replot();
    else
        m_impl->replot(QCustomPlot::rpQueuedReplot);
}

SciQLopGraphInterface* SciQLopPlot::plot_impl(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y,
                                              QStringList labels, QList<QColor> colors,
                                              GraphType graph_type, GraphMarkerShape marker,
                                              QVariantMap metadata)
{
    SQPQCPAbstractPlottableWrapper* plottable = nullptr;
    switch (graph_type)
    {
        case GraphType::Line:
        case GraphType::Scatter:
            // One column too (#113): a one-component multigraph colours its line by a scalar.
            plottable = m_impl->add_plottable<SciQLopLineGraph>(labels, metadata);
            break;
        case GraphType::ParametricCurve:
            plottable = m_impl->add_plottable<SciQLopCurve>(labels, metadata);
            break;
        case GraphType::Waterfall:
            plottable = m_impl->add_plottable<SciQLopWaterfallGraph>(labels, metadata);
            break;
        default:
            throw std::invalid_argument("plot: unsupported graph type");
            break;
    }
    if (plottable)
    {
        plottable->set_data(std::move(x), std::move(y));
        _configure_plotable(plottable, labels, colors, graph_type, marker);
        // set_data's first-batch request_rescale fired before _configure_plotable
        // connected it. Rescale now rather than queued, so a range the caller
        // sets right after plot() wins.
        if (m_fit_first_data)
        {
            rescale_axes();
            // Samples still being sorted have their x range only. Here every axis the caller
            // sets meanwhile is left alone, as after a plot() that fits at once.
            if (std::ranges::any_of(plottable->qcp_plottables(),
                                    [](const auto* p) { return p->hasPendingData(); }))
                _fit_once_data_shown(
                    { _ranges_of(axes_to_rescale()), _fit_count(), plottable, m_rearm.rearms });
        }
    }
    return plottable;
}

SciQLopColorMapInterface* SciQLopPlot::plot_impl(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y,
                                                 const SciQLopPyBuffer& z, QString name, bool y_log_scale,
                                                 bool z_log_scale, QVariantMap metadata)
{
    auto cm = the_only_color_map(m_impl->add_color_map(name, y_log_scale, z_log_scale));
    cm->set_metadata(metadata);
    try
    {
        cm->set_data(std::move(x), std::move(y), std::move(z));
    }
    catch (...)
    {
        // set_data validates shapes after the colormap is already registered
        // (m_color_map set, colorscale shown). Without unwinding, m_color_map
        // stays non-null forever, so every later colormap plot() on this plot
        // silently returns None. Deleting cm re-enters the destroyed handler
        // that resets m_color_map, so the plot recovers for the next call.
        delete cm;
        throw;
    }
    _configure_color_map(cm, y_log_scale, z_log_scale);
    // Same as the line path: the first-batch request_rescale fired before
    // _configure_color_map connected it.
    if (m_fit_first_data)
        rescale_axes();
    return cm;
}

void SciQLopPlot::_configure_color_map(SciQLopColorMapInterface* cmap, bool y_log_scale,
                                       bool z_log_scale)
{
    if (cmap)
    {
        {
            auto y_axis = cmap->y_axis();
            y_axis->set_log(y_log_scale);
            y_axis->set_visible(true);
        }
        {
            if (auto z_axis = static_cast<SciQLopPlotColorScaleAxis*>(cmap->z_axis()))
            {
                z_axis->set_log(z_log_scale);
                z_axis->set_visible(true);
            }
        }
        cmap->set_gradient(ColorGradient::Jet);
        // request_rescale fires exactly once, on the true first data batch
        // (SciQLopGraphInterface::check_first_data), and always means "do a
        // full rescale now". data_changed fires on every batch, including
        // that same first one, and free-runs into rescale_axes() again when
        // auto_scale is on -- so the very first batch queues two full
        // rescale_axes() calls (each one a genuine O(nz) z-range scan) for
        // what is logically one event. skip_first_batch_data_changed_rescale
        // is set by the request_rescale handler and consumed by the very
        // next data_changed handler; both connections are queued on the same
        // cmap object emitted from the same set_data() call, so Qt delivers
        // them in emission order and the flag is always set before it's read.
        auto skip_first_batch_data_changed_rescale = std::make_shared<bool>(false);
        _fit_on(
            cmap, &SciQLopGraphInterface::request_rescale,
            [this, skip_first_batch_data_changed_rescale]()
            {
                *skip_first_batch_data_changed_rescale = true;
                return m_fit_first_data;
            },
            true);
        _fit_on(cmap, QOverload<>::of(&SciQLopColorMapInterface::data_changed),
                [this, skip_first_batch_data_changed_rescale]()
                {
                    return !std::exchange(*skip_first_batch_data_changed_rescale, false)
                        && m_auto_scale;
                });
    }
}

void SciQLopPlot::_connect_callable_sync(SciQLopPlottableInterface* plottable, QObject* sync_with)
{
    if (SciQLopFunctionGraph* graph = dynamic_cast<SciQLopFunctionGraph*>(plottable))
    {
        if (sync_with != nullptr)
        {
            graph->observe(sync_with);
        }
        else
        {
            graph->observe(this->x_axis());
        }
    }
}

SciQLopGraphInterface* SciQLopPlot::plot_impl(GetDataPyCallable callable, QStringList labels,
                                              QList<QColor> colors, GraphType graph_type,
                                              GraphMarkerShape marker, QObject* sync_with,
                                              QVariantMap metadata)
{
    SQPQCPAbstractPlottableWrapper* plottable = nullptr;
    switch (graph_type)
    {
        case GraphType::Line:
        case GraphType::Scatter:
            // Size components from the callback's data, not the label count.
            // SciQLopLineGraphFunction creates one component per data column on
            // the first result, so a multi-component callback no longer collapses
            // to (and gets rejected by) the single-line fast-path when labels are
            // omitted. The per-component styling is (re)applied once those
            // components exist, see _configure_plotable.
            plottable = m_impl->add_plottable<SciQLopLineGraphFunction>(
                std::move(callable), labels, metadata);
            break;
        case GraphType::ParametricCurve:
            plottable = m_impl->add_plottable<SciQLopCurveFunction>(std::move(callable), labels,
                                                                    metadata);
            break;
        case GraphType::Waterfall:
            plottable = m_impl->add_plottable<SciQLopWaterfallGraphFunction>(
                std::move(callable), labels, metadata);
            break;
        default:
            break;
    }
    if (plottable)
    {
        _connect_callable_sync(plottable, sync_with);
        _configure_plotable(plottable, labels, colors, graph_type, marker);
    }
    return plottable;
}

SciQLopColorMapInterface* SciQLopPlot::plot_impl(GetDataPyCallable callable, QString name,
                                                 bool y_log_scale, bool z_log_scale,
                                                 QObject* sync_with, QVariantMap metadata)
{
    SciQLopColorMapInterface* plotable = nullptr;
    plotable = the_only_color_map(
        m_impl->add_color_map(std::move(callable), name, y_log_scale, z_log_scale));
    {
        plotable->set_metadata(metadata);
        _configure_color_map(plotable, y_log_scale, z_log_scale);
        _connect_callable_sync(plotable, sync_with);
    }
    return plotable;
}

SciQLopColorMapInterface* SciQLopPlot::plot_impl(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y,
                                                  QString name, int x_bins, int y_bins,
                                                  bool x_bins_log, bool y_bins_log,
                                                  QVariantMap metadata)
{
    auto* hist = m_impl->add_histogram2d(name, x_bins, y_bins, x_bins_log, y_bins_log);
    if (hist)
    {
        hist->set_metadata(metadata);
        _configure_color_map(hist, y_bins_log, false);
        hist->set_data(x, y);
    }
    return hist;
}

SciQLopColorMapInterface* SciQLopPlot::plot_impl(GetDataPyCallable callable, QString name,
                                                  int x_bins, int y_bins,
                                                  bool x_bins_log, bool y_bins_log,
                                                  QObject* sync_with, QVariantMap metadata)
{
    auto* hist = m_impl->add_histogram2d(std::move(callable), name, x_bins, y_bins,
                                         x_bins_log, y_bins_log);
    if (hist)
    {
        hist->set_metadata(metadata);
        _configure_color_map(hist, y_bins_log, false);
        start_on(hist, sync_with ? sync_with : time_axis());
    }
    return hist;
}

void SciQLopPlot::toggle_selected_objects_visibility() noexcept
{
    for (auto item : m_impl->selectedItems())
    {
        item->setVisible(!item->visible());
    }
    replot();
}

SciQLopTextItem* SciQLopPlot::text(const QString& text, const QPointF& position, bool read_only, Coordinates coordinates)
{
    return new SciQLopTextItem(this, text, position, !read_only, coordinates);
}

SciQLopPixmapItem* SciQLopPlot::pixmap(const QPixmap& pixmap, const QRectF& rect, bool read_only, Coordinates coordinates)
{
    return new SciQLopPixmapItem(this, pixmap, rect, !read_only, coordinates);
}

SciQLopEllipseItem* SciQLopPlot::ellipse(const QRectF& rect, bool read_only, Coordinates coordinates, const QString& tool_tip)
{
    return new SciQLopEllipseItem(this, rect, !read_only, coordinates, tool_tip);
}

SciQLopEllipseItem* SciQLopPlot::ellipse(const QRectF& rect, const QPen& pen, const QBrush& brush, bool read_only, Coordinates coordinates, const QString& tool_tip)
{
    return new SciQLopEllipseItem(this, rect, pen, brush, !read_only, coordinates, tool_tip);
}

SciQLopEllipseItem* SciQLopPlot::ellipse(const QRectF& rect, const QColor& line_color, qreal line_width, const QColor& fill_color, bool read_only, Coordinates coordinates, const QString& tool_tip)
{
    return new SciQLopEllipseItem(this, rect, line_color, line_width, fill_color, !read_only, coordinates, tool_tip);
}

SciQLopCurvedLineItem* SciQLopPlot::curved_line(const QPointF& start, const QPointF& stop, LineTermination start_terminator, LineTermination stop_terminator, Coordinates coordinates, const QString& tool_tip)
{
    return new SciQLopCurvedLineItem(this, start, stop, start_terminator, stop_terminator, coordinates, tool_tip);
}

SciQLopSpan* SciQLopPlot::span(std::optional<SciQLopPlotRange> key_range,
                               std::optional<SciQLopPlotRange> value_range, QColor color,
                               bool read_only, bool visible, const QString& tool_tip,
                               Coordinates coordinates, const QString& id)
{
    return new SciQLopSpan(this, SciQLopPlots::span_kind(key_range.has_value(), value_range.has_value()),
                           key_range.value_or(SciQLopPlotRange()),
                           value_range.value_or(SciQLopPlotRange()), color, read_only, visible,
                           tool_tip, coordinates, id);
}

SciQLopStraightLine* SciQLopPlot::straight_line(double position, Qt::Orientation orientation,
                                                QColor color, bool read_only, bool visible,
                                                const QString& tool_tip, Coordinates coordinates)
{
    auto* line = new SciQLopStraightLine(this, position, !read_only, coordinates, orientation);
    line->set_color(color);
    line->set_visible(visible);
    line->set_tool_tip(tool_tip);
    return line;
}

SciQLopPlottableInterface* SciQLopPlot::plottable(int index)
{
    return m_impl->sqp_plottable(index);
}

SciQLopPlottableInterface* SciQLopPlot::plottable(const QString& name)
{
    return m_impl->sqp_plottable(name);
}

QList<SciQLopPlottableInterface*> SciQLopPlot::plottables() const noexcept
{
    return m_impl->sqp_plottables();
}

bool SciQLopPlot::save_pdf(const QString& filename, int width, int height)
{
    const auto undimmed = _ready_for_export();
    return save_or_throw(filename, [&] { return m_impl->savePdf(filename, width, height); });
}

bool SciQLopPlot::save_svg(const QString& filename, int width, int height)
{
    const auto undimmed = _ready_for_export();
    return save_or_throw(filename, [&] { return save_widget_svg(this, filename, width, height); });
}

bool SciQLopPlot::save_png(const QString& filename, int width, int height,
                           double scale, int quality)
{
    const auto undimmed = _ready_for_export();
    return save_or_throw(filename, [&] { return m_impl->savePng(filename, width, height, scale, quality); });
}

bool SciQLopPlot::save_jpg(const QString& filename, int width, int height,
                           double scale, int quality)
{
    const auto undimmed = _ready_for_export();
    return save_or_throw(filename, [&] { return m_impl->saveJpg(filename, width, height, scale, quality); });
}

bool SciQLopPlot::save_bmp(const QString& filename, int width, int height,
                           double scale)
{
    const auto undimmed = _ready_for_export();
    return save_or_throw(filename, [&] { return m_impl->saveBmp(filename, width, height, scale); });
}

bool SciQLopPlot::save(const QString& filename, int width, int height,
                       double scale, int quality, const QString& format)
{
    // Qualified calls: the deprecated Python wrappers of save_* must not be reached from here.
    const auto name = resolve_save_format(filename, format);
    if (name == "pdf")
        return SciQLopPlot::save_pdf(filename, width, height);
    if (name == "svg")
        return SciQLopPlot::save_svg(filename, width, height);
    if (name == "png")
        return SciQLopPlot::save_png(filename, width, height, scale, quality);
    if (name == "jpg")
        return SciQLopPlot::save_jpg(filename, width, height, scale, quality);
    return SciQLopPlot::save_bmp(filename, width, height, scale);
}

void SciQLopPlot::set_title(const QString& title)
{
    SCIQLOP_ON_OWNER_THREAD(set_title(title));
    if (title == m_impl->title())
        return;
    m_impl->set_title(title);
    Q_EMIT title_changed(title);
}

void SciQLopPlot::set_equal_aspect_ratio(bool enabled) noexcept
{
    if (m_equal_aspect_ratio == enabled)
        return;
    m_equal_aspect_ratio = enabled;
    if (enabled)
    {
        connect(m_impl->xAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged),
                this, &SciQLopPlot::_enforce_equal_aspect, Qt::UniqueConnection);
        _enforce_equal_aspect();
    }
    else
    {
        disconnect(m_impl->xAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged),
                   this, &SciQLopPlot::_enforce_equal_aspect);
    }
    Q_EMIT equal_aspect_ratio_changed(enabled);
}

void SciQLopPlot::_enforce_equal_aspect()
{
    if (!m_equal_aspect_ratio)
        return;

    QSignalBlocker by(m_impl->yAxis);
    m_impl->yAxis->setScaleRatio(m_impl->xAxis, 1.0);
    m_impl->replot(QCustomPlot::rpQueuedReplot);
}

void SciQLopPlot::export_paint(QPainter* painter, const QRect& target,
                               SciQLopExportTarget kind)
{
    auto* qcp = qcp_plot();
    if (!qcp || target.isEmpty())
        return;
    const auto undimmed = _ready_for_export();

    painter->save();
    painter->translate(target.topLeft());
    if (kind == SciQLopExportTarget::Vector)
        qcp->toPainter(static_cast<QCPPainter*>(painter), target.width(), target.height());
    else
        painter->drawPixmap(0, 0, qcp->toPixmap(target.width(), target.height()));
    painter->restore();
}

bool SciQLopPlot::curve_color_scale_enabled() const noexcept
{
    return m_curve_scale->enabled();
}

void SciQLopPlot::set_curve_color_scale_enabled(bool enabled)
{
    m_curve_scale->set_enabled(enabled);
}

bool SciQLopPlot::z_auto_range() const noexcept
{
    return m_curve_scale->auto_range();
}

void SciQLopPlot::set_z_auto_range(bool enabled)
{
    m_curve_scale->set_auto_range(enabled);
}

void SciQLopPlot::set_z_gradient(::ColorGradient gradient)
{
    m_curve_scale->set_gradient(gradient);
}

::ColorGradient SciQLopPlot::z_gradient() const noexcept
{
    const auto* axis = qobject_cast<SciQLopPlotColorScaleAxis*>(z_axis());
    return axis ? axis->color_gradient() : ::ColorGradient::Jet;
}

void SciQLopPlot::request_z_gradient(::ColorGradient gradient)
{
    m_curve_scale->request_gradient(gradient);
}

void SciQLopPlot::update_curve_color_scale()
{
    m_curve_scale->update();
}

QList<SciQLopPlotAxisInterface*> SciQLopPlot::axes() const
{
    QList<SciQLopPlotAxisInterface*> found;
    for (auto* axis : { x_axis(), y_axis(), x2_axis(), y2_axis(), z_axis() })
        if (axis)
            found.append(axis);
    return found;
}

SciQLopPlotRange SciQLopPlot::data_range() const
{
    double lower = std::numeric_limits<double>::infinity();
    double upper = -lower;
    for (auto* plottable : plottables())
        if (const auto range = plottable->data_range(); range.is_valid())
        {
            lower = std::min(lower, range.start());
            upper = std::max(upper, range.stop());
        }
    if (lower > upper)
        return {};
    return SciQLopPlotRange(lower, upper, x_axis() && x_axis()->is_time_axis());
}
