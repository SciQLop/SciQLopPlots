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
#include "SciQLopPlots/Plotables/SciQLopLineGraph.hpp"
#include "SciQLopPlots/Python/DtypeDispatch.hpp"
#include "SciQLopPlots/qcp_enums.hpp"
#include "SciQLopPlots/ThreadGuard.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

SciQLopLineGraph::SciQLopLineGraph(QCustomPlot* parent, SciQLopPlotAxis* key_axis,
                                   SciQLopPlotAxis* value_axis, const QStringList& labels,
                                   QVariantMap metadata)
    : SciQLopMultiGraphBase("Line", parent, key_axis, value_axis, labels, metadata)
{
    create_graphs(labels);
}

SciQLopLineGraph::~SciQLopLineGraph()
{
    // Still listed among the plot's plottables here, so let it look again once we are gone.
    if (_color_values)
        notify_color_scale_later();
}

void SciQLopLineGraph::set_data(SciQLopPyBuffer x, SciQLopPyBuffer y)
{
    // The base's replot / data_changed slots may delete this graph.
    const QPointer self(this);
    SciQLopMultiGraphBase::set_data(std::move(x), std::move(y));
    if (!self || !_color_values)
        return;
    // Same size rule as QCPMultiGraph::setDataSource, which drops its copy on its own.
    if (_color_values->size() != _given_x.flat_size())
    {
        _color_values.reset();
        _color_buffer = {};
        notify_color_scale();
        return;
    }
    // Staging a new source drops the values parked for the previous staged one:
    // hand the kept values over again (same buffer, no copy).
    if (_multiGraph)
        _multiGraph->setColorValues(drawn_color_values());
}

void SciQLopLineGraph::_set_visible(bool visible)
{
    // A component's visible_changed slot may delete this graph.
    const QPointer self(this);
    SciQLopMultiGraphBase::_set_visible(visible);
    if (self)
        notify_color_scale();
}

void SciQLopLineGraph::check_color_length(const SciQLopPyBuffer& values,
                                          std::size_t samples) const
{
    const std::size_t count = values.is_valid() ? values.flat_size() : 0;
    if (count > 0 && count != samples)
        throw std::invalid_argument(
            "LineGraph.set_color_data: expected one colour value per x sample ("
            + std::to_string(samples) + "), got " + std::to_string(count));
}

void SciQLopLineGraph::store_color_values(const SciQLopPyBuffer& values)
{
    const bool colouring = values.is_valid() && values.flat_size() > 0;
    _color_values = colouring ? std::make_shared<const std::vector<double>>(
                                    to_double_vector<std::vector<double>>(values))
                              : nullptr;
    _color_buffer = colouring ? values : SciQLopPyBuffer {};
}

void SciQLopLineGraph::apply_color_values(const SciQLopPyBuffer& values)
{
    store_color_values(values);
    push_color_values();
}

std::shared_ptr<const std::vector<double>> SciQLopLineGraph::drawn_color_values() const
{
    if (!_color_values || !_order || _color_values->size() != _given_x.flat_size())
        return _color_values;
    std::vector<double> values;
    values.reserve(_order->size());
    for (const std::size_t i : *_order)
        values.push_back((*_color_values)[i]);
    return std::make_shared<const std::vector<double>>(std::move(values));
}

void SciQLopLineGraph::push_color_values()
{
    if (_multiGraph)
    {
        if (_color_values)
            _multiGraph->setColorValues(drawn_color_values());
        else
            _multiGraph->clearColorValues();
    }
    push_color_mapping();
}

void SciQLopLineGraph::set_color_data(SciQLopPyBuffer values, ::ColorGradient gradient)
{
    SCIQLOP_ON_OWNER_THREAD(set_color_data(values, gradient));
    check_color_length(values, _given_x.is_valid() ? _given_x.flat_size() : 0);
    _gradient_preset = gradient;
    _color_gradient = QCPColorGradient(to_qcp(gradient));
    // apply_color_values' replot slot may delete this graph.
    const QPointer self(this);
    apply_color_values(values);
    if (self)
        notify_color_scale(_color_values ? std::optional { gradient } : std::nullopt);
}

void SciQLopLineGraph::set_color_gradient(::ColorGradient gradient)
{
    SCIQLOP_ON_OWNER_THREAD(set_color_gradient(gradient));
    _gradient_preset = gradient;
    _color_gradient = QCPColorGradient(to_qcp(gradient));
    // push_color_mapping's replot slot may delete this graph.
    const QPointer self(this);
    push_color_mapping();
    if (self && _color_values)
        notify_color_scale(gradient);
}

void SciQLopLineGraph::set_data_and_color(const QList<SciQLopPyBuffer>& data,
                                          const SciQLopPyBuffer& color)
{
    if (data.size() != 2)
        throw std::invalid_argument("LineGraph: a coloured batch needs [x, y], got "
                                    + std::to_string(data.size()) + " buffers");
    check_color_length(color, data[0].is_valid() ? data[0].flat_size() : 0);
    const bool was_coloured = _color_values != nullptr;
    // Colours first: set_data then finds them as long as the new x and keeps them.
    // The other way round it drops the old ones, which hides the plot's scale until
    // the new ones show it again.
    auto previous = std::pair { _color_values, _color_buffer };
    store_color_values(color);
    // set_data's and push_color_values' slots may delete this graph.
    const QPointer self(this);
    try
    {
        set_data(data[0], data[1]);
    }
    catch (...)
    {
        if (self)
            std::tie(_color_values, _color_buffer) = std::move(previous);
        throw;
    }
    if (!self)
        return;
    push_color_values();
    if (!self)
        return;
    // Only a gradient given explicitly, and only when the colouring switches on: the
    // plot's scale keeps the last gradient asked for, so asking on every refresh would
    // undo a gradient picked on the plot.
    notify_color_scale(_color_values && !was_coloured ? _gradient_preset : std::nullopt);
}

std::optional<std::pair<double, double>> SciQLopLineGraph::color_range(bool log) const
{
    if (!_color_values)
        return std::nullopt;
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    for (const double v : *_color_values)
        if (std::isfinite(v) && (!log || v > 0))
        {
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
    if (lo > hi)
        return std::nullopt;
    return std::pair { lo, hi };
}

void SciQLopLineGraph::attach_color_scale(QCPColorScale* scale)
{
    if (_color_scale == scale)
        return;
    if (_color_scale)
        _color_scale->disconnect(this);
    _color_scale = scale;
    if (scale)
    {
        connect(scale, &QCPColorScale::gradientChanged, this, &SciQLopLineGraph::push_color_mapping);
        connect(scale, &QCPColorScale::dataRangeChanged, this, &SciQLopLineGraph::push_color_mapping);
        connect(scale, &QCPColorScale::dataScaleTypeChanged, this,
                &SciQLopLineGraph::push_color_mapping);
    }
    push_color_mapping();
}

namespace
{
//! The mapper needs a non-empty range: a constant scalar gets one unit around it.
QCPRange own_color_range(const std::optional<std::pair<double, double>>& range)
{
    if (!range)
        return QCPRange(0.0, 1.0);
    const auto [lo, hi] = *range;
    return lo < hi ? QCPRange(lo, hi) : QCPRange(lo - 0.5, hi + 0.5);
}
}

void SciQLopLineGraph::push_color_mapping()
{
    if (!_multiGraph)
        return;
    if (_color_scale)
    {
        _multiGraph->setColorGradient(_color_scale->gradient());
        _multiGraph->setColorRange(_color_scale->dataRange());
        _multiGraph->setColorScaleType(_color_scale->dataScaleType());
    }
    else
    {
        _multiGraph->setColorGradient(_color_gradient);
        _multiGraph->setColorRange(own_color_range(color_range(false)));
        _multiGraph->setColorScaleType(QCPAxis::stLinear);
    }
    // The multigraph's colour setters do not repaint.
    Q_EMIT this->replot();
}

SciQLopLineGraphFunction::SciQLopLineGraphFunction(QCustomPlot* parent, SciQLopPlotAxis* key_axis,
                                                   SciQLopPlotAxis* value_axis,
                                                   GetDataPyCallable&& callable,
                                                   const QStringList& labels,
                                                   QVariantMap metadata)
    : SciQLopLineGraph{parent, key_axis, value_axis, labels, metadata}
    , SciQLopFunctionGraph(std::move(callable), this, 2)
{
    this->set_range({parent->xAxis->range().lower, parent->xAxis->range().upper});
}

SciQLopLineGraphRemote::SciQLopLineGraphRemote(QCustomPlot* parent, SciQLopPlotAxis* key_axis,
                                               SciQLopPlotAxis* value_axis,
                                               const QStringList& labels,
                                               QVariantMap metadata)
    : SciQLopLineGraph{parent, key_axis, value_axis, labels, std::move(metadata)}
    , SciQLopRemoteGraph(this, 2)
{
    this->set_range({parent->xAxis->range().lower, parent->xAxis->range().upper});
}

void SciQLopLineGraph::clear_color_data()
{
    set_color_data(SciQLopPyBuffer {}, color_gradient());
}
