#include "SciQLopPlots/Debug.hpp"
#include "SciQLopPlots/Plotables/SciQLopMultiGraphBase.hpp"
#include "SciQLopPlots/Plotables/AxisHelpers.hpp"
#include "SciQLopPlots/Plotables/SciQLopGraphComponent.hpp"
#include "SciQLopPlots/Python/Validation.hpp"
#include "SciQLopPlots/Profiling.hpp"
#include "SciQLopPlots/Tracing.hpp"
#include "SciQLopPlots/ThreadGuard.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <datasource/row-major-multi-datasource.h>
#include <datasource/soa-multi-datasource.h>
#include <vector>

SciQLopMultiGraphBase::SciQLopMultiGraphBase(const QString& type_label, QCustomPlot* parent,
                                             SciQLopPlotAxis* key_axis,
                                             SciQLopPlotAxis* value_axis,
                                             const QStringList& labels, QVariantMap metadata)
    : SQPQCPAbstractPlottableWrapper(type_label, metadata, parent)
    , _pendingLabels{labels}
    , _keyAxis{key_axis}
    , _valueAxis{value_axis}
{
}

SciQLopMultiGraphBase::~SciQLopMultiGraphBase() { clear_graphs(); }

void SciQLopMultiGraphBase::create_graphs(const QStringList& labels)
{
    if (_multiGraph)
        clear_graphs();

    _multiGraph = create_multi_graph(_keyAxis->qcp_axis(), _valueAxis->qcp_axis());
    connect(_multiGraph, &QCPAbstractPlottable::busyChanged,
            this, &SciQLopPlottableInterface::busy_changed);
    if (!labels.isEmpty())
        _pendingLabels = labels;
}

void SciQLopMultiGraphBase::clear_graphs(bool graph_already_removed)
{
    clear_plottables();
    if (_multiGraph && !graph_already_removed)
    {
        auto plot = _multiGraph->parentPlot();
        if (plot && plot->hasPlottable(_multiGraph))
            (void)plot->removePlottable(_multiGraph);
    }
    _multiGraph = nullptr;
}

void SciQLopMultiGraphBase::build_data_source(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y)
{
    const auto* keys = static_cast<const double*>(x.raw_data());
    const int n = static_cast<int>(x.flat_size());

    if (n > 0)
        set_data_range(SciQLopPlotRange(keys[0], keys[n - 1]));
    else
        set_data_range(SciQLopPlotRange());

    // Build the data source with a dataGuard that co-owns the PyBuffers,
    // preventing use-after-free when the async pipeline thread reads while
    // new data arrives and replaces _x/_y.
    struct Buffers { SciQLopPyBuffer x, y; };
    auto guard = std::make_shared<Buffers>(Buffers{x, y});

    dispatch_dtype(y.format_code(), [&](auto tag) {
        using V = typename decltype(tag)::type;
        const auto* values = static_cast<const V*>(y.raw_data());

        if (y.ndim() == 1)
        {
            std::vector<std::span<const V>> columns{std::span<const V>(values, n)};
            auto source = std::make_shared<
                QCPSoAMultiDataSource<std::span<const double>, std::span<const V>>>(
                std::span<const double>(keys, n), std::move(columns), guard);
            _multiGraph->setDataSource(std::move(source));
        }
        else
        {
            const auto n_cols = y.size(1);
            if (y.row_major())
            {
                auto source = std::make_shared<QCPRowMajorMultiDataSource<double, V>>(
                    std::span<const double>(keys, n),
                    values, n, static_cast<int>(n_cols), static_cast<int>(n_cols), guard);
                _multiGraph->setDataSource(std::move(source));
            }
            else
            {
                std::vector<std::span<const V>> columns;
                columns.reserve(n_cols);
                for (std::size_t col = 0; col < n_cols; ++col)
                    columns.emplace_back(values + col * n, n);
                auto source = std::make_shared<
                    QCPSoAMultiDataSource<std::span<const double>, std::span<const V>>>(
                    std::span<const double>(keys, n), std::move(columns), guard);
                _multiGraph->setDataSource(std::move(source));
            }
        }
    });
}

void SciQLopMultiGraphBase::apply_style(int column, const ColumnPreset& preset)
{
    auto* c = component(column);
    if (preset.line_style)
        c->set_line_style(*preset.line_style);
    if (preset.marker)
        c->set_marker_shape(*preset.marker);
    if (preset.line_width)
        c->set_line_width(*preset.line_width);
    if (preset.marker_size)
        c->set_marker_size(*preset.marker_size);
    if (preset.in_legend)
        _multiGraph->setComponentInLegend(column, *preset.in_legend);
}

void SciQLopMultiGraphBase::apply_preset(int column)
{
    if (column >= static_cast<int>(plottable_count()))
        return;
    apply_style(column, _graph_preset);
    if (const auto it = _column_presets.find(column); it != _column_presets.end())
        apply_style(column, it->second);
}

void SciQLopMultiGraphBase::apply_presets_to_all()
{
    apply_presets_to_new_components(0, static_cast<int>(plottable_count()));
    Q_EMIT replot();
}

void SciQLopMultiGraphBase::set_line_width(qreal width)
{
    sqp::require_size(width, "set_line_width: width");
    SCIQLOP_ON_OWNER_THREAD(set_line_width(width));
    _graph_preset.line_width = width;
    apply_presets_to_all();
}

qreal SciQLopMultiGraphBase::line_width() const
{
    return _graph_preset.line_width.value_or(plottable_count() ? component(0)->line_width() : 1.0);
}

void SciQLopMultiGraphBase::set_marker_shape(GraphMarkerShape shape)
{
    SCIQLOP_ON_OWNER_THREAD(set_marker_shape(shape));
    _graph_preset.marker = shape;
    apply_presets_to_all();
}

GraphMarkerShape SciQLopMultiGraphBase::marker_shape() const
{
    return _graph_preset.marker.value_or(plottable_count() ? component(0)->marker_shape()
                                                           : GraphMarkerShape::NoMarker);
}

void SciQLopMultiGraphBase::set_marker_size(qreal size)
{
    SCIQLOP_ON_OWNER_THREAD(set_marker_size(size));
    _graph_preset.marker_size = size;
    apply_presets_to_all();
}

qreal SciQLopMultiGraphBase::marker_size() const
{
    return _graph_preset.marker_size.value_or(plottable_count() ? component(0)->marker_size() : 0.0);
}

void SciQLopMultiGraphBase::apply_presets_to_new_components(int first, int last)
{
    for (int i = first; i < last; ++i)
        apply_preset(i);
}

void SciQLopMultiGraphBase::sync_components()
{
    const int nComponents = _multiGraph->componentCount();
    if (static_cast<int>(plottable_count()) < nComponents)
    {
        if (!_pendingLabels.isEmpty())
            _multiGraph->setComponentNames(_pendingLabels);
        const int old_count = static_cast<int>(plottable_count());
        // A component_list_changed slot may delete this graph.
        const QPointer<SciQLopMultiGraphBase> self(this);
        for (int i = old_count; i < nComponents; ++i)
        {
            auto component = new SciQLopGraphComponent(_multiGraph, i, this);
            if (i < _pendingLabels.size())
                component->set_name(_pendingLabels.value(i));
            _register_component(component);
            if (!self)
                return;
        }
        apply_presets_to_new_components(old_count, nComponents);
        _pendingLabels.clear();
    }
    else
    {
        // New data with fewer columns shrank QCPMultiGraph's component array:
        // drop the trailing wrappers too — a stale wrapper would index
        // component(i) out of bounds.
        if (static_cast<int>(plottable_count()) > nComponents)
        {
            _drop_components_from(nComponents);
            Q_EMIT this->component_list_changed();
        }
    }
}

namespace
{
//! The samples by increasing x, those without one (NaN) left out; none when \a x is sorted already.
//! The data sources and collect_visible_values binary-search it.
std::optional<std::vector<std::size_t>> drawing_order(const SciQLopPyBuffer& x)
{
    const std::span keys(static_cast<const double*>(x.raw_data()), x.flat_size());
    const auto goes_back = [](double a, double b) { return !(a <= b); };
    if (std::ranges::adjacent_find(keys, goes_back) == keys.end())
        return std::nullopt;
    std::vector<std::size_t> order;
    order.reserve(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
        if (!std::isnan(keys[i]))
            order.push_back(i);
    std::ranges::stable_sort(order, {}, [keys](std::size_t i) { return keys[i]; });
    return order;
}

//! The rows of \a buffer (one per sample) in this order, stored row after row.
SciQLopPyBuffer rows_in_order(const SciQLopPyBuffer& buffer, const std::vector<std::size_t>& order)
{
    const std::size_t rows = buffer.size(0);
    const std::size_t columns = buffer.ndim() == 1 ? 1 : buffer.size(1);
    const std::size_t item = buffer.item_size();
    const bool row_major = buffer.ndim() == 1 || buffer.row_major();
    const auto* from = static_cast<const unsigned char*>(buffer.raw_data());
    std::vector<unsigned char> bytes(order.size() * columns * item);
    auto* to = bytes.data();
    for (const std::size_t row : order)
        for (std::size_t column = 0; column < columns; ++column, to += item)
            std::memcpy(to, from + (row_major ? row * columns + column : column * rows + row) * item,
                        item);
    auto shape = buffer.shape();
    shape[0] = order.size();
    return { std::move(bytes), buffer.format_code(), item, std::move(shape) };
}
}

void SciQLopMultiGraphBase::set_data(SciQLopPyBuffer x, SciQLopPyBuffer y)
{
    PROFILE_HERE_N("setdata.multigraph");
    ::SciQLopPlots::tracing::ScopedZone _sz("setdata.multigraph", "setdata");
    _sz.add_arg("n_points", static_cast<int64_t>(x.flat_size()));
    sqp::validation::require_array(x, "x");
    sqp::validation::require_array(y, "y");
    if (!_multiGraph)
        return;

    if (x.format_code() != 'd')
        throw sqp::type_error(std::string("x: keys must be float64 (got dtype code '") + x.format_code() + "')");
    // Length/ndim/dtype guard: y spans are built with x's length below, so a
    // shorter y would be read out of bounds at render time.
    sqp::validation::validate_xy(x, y);
    // Off the GUI thread the components it builds would be cross-thread children: hop there.
    SCIQLOP_ON_OWNER_THREAD(set_data(x, y));

    _given_x = x;
    _given_y = y;
    _order = drawing_order(x);
    _x = _order ? rows_in_order(x, *_order) : x;
    _y = _order ? rows_in_order(y, *_order) : y;

    // Every step below may reach a slot that deletes this graph.
    const QPointer<SciQLopMultiGraphBase> self(this);
    build_data_source(_x, _y);
    if (!self)
        return;
    sync_components();
    if (!self)
        return;
    Q_EMIT this->replot();
    if (!self)
        return;
    check_first_data(static_cast<int>(_x.flat_size()));
    if (!self)
        return;
    Q_EMIT data_changed(x, y);
    if (self)
        Q_EMIT data_changed();
}

QList<SciQLopPyBuffer> SciQLopMultiGraphBase::data() const noexcept
{
    return {_given_x, _given_y};
}

void SciQLopMultiGraphBase::collect_visible_values(const SciQLopPlotRange& visible_key_range,
                                                   std::vector<double>& out) const noexcept
{
    if (!_x.is_valid() || !_y.is_valid())
        return;
    if (_x.format_code() != 'd')
        return;
    const std::size_t n = _x.flat_size();
    if (n == 0)
        return;

    const double x_lo = visible_key_range.first;
    const double x_hi = visible_key_range.second;
    const double* xs = _x.data();
    const std::size_t k = (_y.ndim() == 1) ? 1 : _y.shape()[1];
    const bool row_major = (_y.ndim() == 1) || _y.row_major();

    // _x is sorted (drawing_order):
    // bound the scan to the visible window and reserve only what it can hold —
    // a full-dataset reserve allocated hundreds of MB when zoomed far in.
    const std::size_t i0 = std::lower_bound(xs, xs + n, x_lo) - xs;
    const std::size_t i1 = std::upper_bound(xs + i0, xs + n, x_hi) - xs;
    if (i0 >= i1)
        return;

    out.reserve(out.size() + (i1 - i0) * k);
    try
    {
        dispatch_dtype(_y.format_code(), [&](auto tag) {
            using V = typename decltype(tag)::type;
            const auto* ys = static_cast<const V*>(_y.raw_data());
            for (std::size_t i = i0; i < i1; ++i)
            {
                for (std::size_t j = 0; j < k; ++j)
                {
                    const double v = static_cast<double>(
                        row_major ? ys[i * k + j] : ys[j * n + i]);
                    if constexpr (std::is_floating_point_v<V>)
                    {
                        if (!std::isfinite(v))
                            continue;
                    }
                    out.push_back(v);
                }
            }
        });
    }
    catch (const std::invalid_argument&) { /* unsupported dtype — skip */ }
}

void SciQLopMultiGraphBase::set_gap_threshold(double threshold)
{
    SCIQLOP_ON_OWNER_THREAD(set_gap_threshold(threshold));
    if (!_multiGraph)
        return;
    _multiGraph->setGapThreshold(threshold);
    Q_EMIT this->replot();
}

double SciQLopMultiGraphBase::gap_threshold() const noexcept
{
    return _multiGraph ? _multiGraph->gapThreshold() : qcp::algo::kDefaultGapThreshold;
}

void SciQLopMultiGraphBase::set_x_axis(SciQLopPlotAxisInterface* axis) noexcept
{
    apply_axis(_keyAxis, axis, [this](auto* a) { if (_multiGraph) _multiGraph->setKeyAxis(a); });
}

void SciQLopMultiGraphBase::set_y_axis(SciQLopPlotAxisInterface* axis) noexcept
{
    apply_axis(_valueAxis, axis, [this](auto* a) { if (_multiGraph) _multiGraph->setValueAxis(a); });
}

namespace
{
void require(bool accepted, const std::string& what)
{
    if (!accepted)
        throw std::invalid_argument(what);
}

std::string invalid_column(int column)
{
    return "invalid column " + std::to_string(column);
}

// The component's own setters emit these too: an open inspector follows either path. A slot on
// that signal may delete the graph, so it replots only while the graph lives.
void notify_component_then_replot(SciQLopMultiGraphBase& graph, int column,
                                  void (SciQLopGraphComponentInterface::*signal)())
{
    const QPointer<SciQLopMultiGraphBase> self(&graph);
    if (column >= 0 && column < static_cast<int>(graph.plottable_count()))
        Q_EMIT(graph.component(column)->*signal)();
    if (self)
        Q_EMIT graph.replot();
}
} // namespace

void SciQLopMultiGraphBase::set_fill_to_value(int column, double value)
{
    sqp::validation::validate_finite(value, "set_fill_to_value");
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(set_fill_to_value(column, value));
    require(_multiGraph && _multiGraph->setComponentFill(column, value), invalid_column(column));
    notify_component_then_replot(*this, column, &SciQLopGraphComponentInterface::fill_changed);
}

void SciQLopMultiGraphBase::set_fill_between(int column, int other)
{
    const auto invalid = "set_fill_between: invalid columns " + std::to_string(column) + ", "
        + std::to_string(other);
    require(column >= 0 && other >= 0 && column != other, invalid);
    SCIQLOP_ON_OWNER_THREAD(set_fill_between(column, other));
    require(_multiGraph && _multiGraph->setComponentFillBetween(column, other), invalid);
    notify_component_then_replot(*this, column, &SciQLopGraphComponentInterface::fill_changed);
}

void SciQLopMultiGraphBase::clear_fill(int column)
{
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(clear_fill(column));
    require(_multiGraph && _multiGraph->isValidColumn(column), invalid_column(column));
    _multiGraph->clearComponentFill(column);
    notify_component_then_replot(*this, column, &SciQLopGraphComponentInterface::fill_changed);
}

void SciQLopMultiGraphBase::set_fill_color(int column, const QColor& color)
{
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(set_fill_color(column, color));
    require(_multiGraph && _multiGraph->isValidColumn(column), invalid_column(column));
    require(_multiGraph->componentFill(column).has_value(),
            "column " + std::to_string(column) + " has no fill");
    _multiGraph->setComponentFillBrush(column, QBrush(color));
    notify_component_then_replot(*this, column, &SciQLopGraphComponentInterface::fill_changed);
}

void SciQLopMultiGraphBase::set_error_bars(int column, int lower, int upper, double cap_width)
{
    require(cap_width >= 0, "set_error_bars: cap_width must be >= 0");
    const auto invalid = "set_error_bars: invalid columns " + std::to_string(column) + ", "
        + std::to_string(lower) + ", " + std::to_string(upper);
    require(column >= 0 && lower >= 0 && upper >= 0 && lower != upper && column != lower
                && column != upper,
            invalid);
    SCIQLOP_ON_OWNER_THREAD(set_error_bars(column, lower, upper, cap_width));
    require(_multiGraph && _multiGraph->setComponentErrorBars(column, lower, upper, cap_width),
            invalid);
    notify_component_then_replot(*this, column, &SciQLopGraphComponentInterface::error_bars_changed);
}

void SciQLopMultiGraphBase::clear_error_bars(int column)
{
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(clear_error_bars(column));
    require(_multiGraph && _multiGraph->isValidColumn(column), invalid_column(column));
    _multiGraph->clearComponentErrorBars(column);
    notify_component_then_replot(*this, column, &SciQLopGraphComponentInterface::error_bars_changed);
}

void SciQLopMultiGraphBase::set_column_line_style(int column, GraphLineStyle style)
{
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(set_column_line_style(column, style));
    _column_presets[column].line_style = style;
    apply_preset(column);
    Q_EMIT replot();
}

void SciQLopMultiGraphBase::set_column_marker_shape(int column, GraphMarkerShape shape)
{
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(set_column_marker_shape(column, shape));
    _column_presets[column].marker = shape;
    apply_preset(column);
    Q_EMIT replot();
}

void SciQLopMultiGraphBase::set_column_in_legend(int column, bool in_legend)
{
    require(column >= 0, invalid_column(column));
    SCIQLOP_ON_OWNER_THREAD(set_column_in_legend(column, in_legend));
    _column_presets[column].in_legend = in_legend;
    apply_preset(column);
    Q_EMIT replot();
}

bool SciQLopMultiGraphBase::column_in_legend(int column) const
{
    const auto it = _column_presets.find(column);
    if (it != _column_presets.end() && it->second.in_legend)
        return *it->second.in_legend;
    if (_multiGraph && column >= 0 && column < _multiGraph->componentCount())
        return _multiGraph->component(column).inLegend;
    return true;
}

namespace
{
QCPGroupLegendItem* legend_row_of(const QCPMultiGraph* graph)
{
    auto* plot = graph ? graph->parentPlot() : nullptr;
    if (!plot || !plot->legend)
        return nullptr;
    for (int i = 0; i < plot->legend->itemCount(); ++i)
        if (auto* row = qobject_cast<QCPGroupLegendItem*>(plot->legend->item(i));
            row && row->multiGraph() == graph)
            return row;
    return nullptr;
}
}

void SciQLopMultiGraphBase::_legend_items_recreated()
{
    SQPQCPAbstractPlottableWrapper::_legend_items_recreated();
    if (auto* row = legend_row_of(_multiGraph))
        row->setExpanded(_legend_expanded);
}

void SciQLopMultiGraphBase::set_legend_expanded(bool expanded)
{
    SCIQLOP_ON_OWNER_THREAD(set_legend_expanded(expanded));
    _legend_expanded = expanded;
    const QPointer<SciQLopMultiGraphBase> self(this);
    if (auto* row = legend_row_of(_multiGraph))
        row->setExpanded(expanded);
    if (self) // setExpanded replots: a slot may have deleted this graph
        Q_EMIT replot();
}

bool SciQLopMultiGraphBase::legend_expanded() const
{
    const auto* row = legend_row_of(_multiGraph);
    return row ? row->expanded() : _legend_expanded;
}

void SciQLopMultiGraphBase::set_in_legend(bool in_legend)
{
    SCIQLOP_ON_OWNER_THREAD(set_in_legend(in_legend));
    _legend_expanded = legend_expanded(); // a click on the row may have changed it
    if (_multiGraph) // it has its row before the first data, thus before any component
        _multiGraph->setWantsLegend(in_legend);
    SQPQCPAbstractPlottableWrapper::set_in_legend(in_legend);
}
