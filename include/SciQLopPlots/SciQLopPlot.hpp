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
#pragma once
#include "SciQLopPlots/Items/SciQLopPlotItem.hpp"
#include "SciQLopPlots/Items/SciQLopCrosshair.hpp"
#include "SciQLopPlots/Plotables/SciQLopColorMap.hpp"
#include "SciQLopPlots/Plotables/SciQLopHistogram.hpp"
#include "SciQLopPlots/Plotables/SciQLopHistogram2D.hpp"
#include "SciQLopPlots/Plotables/SciQLopTimeline.hpp"
#include "SciQLopPlots/Plotables/SciQLopWaterfallGraph.hpp"
#include "SciQLopPlots/Plotables/SciQLopCurve.hpp"
#include "SciQLopPlots/Plotables/SciQLopLineGraph.hpp"
#include "SciQLopPlots/Python/PythonInterface.hpp"
#include "SciQLopPlots/SciQLopPlotAxis.hpp"
#include "SciQLopPlots/Export/SciQLopExportable.hpp"
#include "SciQLopPlots/SciQLopPlotInterface.hpp"
#include "SciQLopPlots/SciQLopPlotLegend.hpp"
#include "SciQLopPlots/SciQLopOverlay.hpp"
#include "SciQLopPlots/SciQLopTheme.hpp"
#include "SciQLopPlots/enums.hpp"
#include <QElapsedTimer>
#include <QPointF>
#ifdef Q_OS_LINUX
#include <QNativeGestureEvent>
#endif
#include <qcustomplot.h>

namespace _impl
{

class SciQLopPlot : public QCustomPlot
{
    Q_OBJECT

    double m_scroll_factor = 1.;
    SciQLopCrosshair* m_crosshair = nullptr;
    QCPColorScale* m_color_scale = nullptr;
    QPointer<QCPTextElement> m_title;
    QList<SciQLopPlotAxis*> m_axes;
    QElapsedTimer m_hover_throttle_timer;
    bool m_suppress_range_signals = false;

    QList<SciQLopPlottableInterface*> m_plottables;
    SciQLopColorMap* m_color_map = nullptr;


public:
#ifdef BINDINGS_H
#define Q_SIGNAL
signals:
#endif
    Q_SIGNAL void scroll_factor_changed(double factor);
    Q_SIGNAL void x_axis_range_changed(SciQLopPlotRange range);
    Q_SIGNAL void x2_axis_range_changed(SciQLopPlotRange range);
    Q_SIGNAL void y_axis_range_changed(SciQLopPlotRange range);
    Q_SIGNAL void y2_axis_range_changed(SciQLopPlotRange range);
    Q_SIGNAL void z_axis_range_changed(SciQLopPlotRange range);
    Q_SIGNAL void plotables_list_changed();
    Q_SIGNAL void resized(QSize size);
    Q_SIGNAL void hover_x_changed(double key);

public:
    explicit SciQLopPlot(QWidget* parent = nullptr);

    virtual ~SciQLopPlot() Q_DECL_OVERRIDE;

    template <typename T, typename... Args>
    T* add_plottable(Args&&... args)
    {
        return _new_plottable_wrapper<T>(this->m_axes[0], this->m_axes[1],
                                         std::forward<Args>(args)...);
    }

    SciQLopPlottableInterface* sqp_plottable(int index = -1);
    SciQLopPlottableInterface* sqp_plottable(const QString& name);
    const QList<SciQLopPlottableInterface*>& sqp_plottables() const;

    SciQLopColorMap* add_color_map(const QString& name, bool y_log_scale = false,
                                   bool z_log_scale = false);
    SciQLopColorMapFunction* add_color_map(GetDataPyCallable&& callable, const QString& name,
                                           bool y_log_scale = false, bool z_log_scale = false);
    SciQLopColorMapRemote* add_remote_color_map(const QString& name);

    SciQLopHistogram2D* add_histogram2d(const QString& name, int x_bins = 100,
                                        int y_bins = 100, bool x_bins_log = false,
                                        bool y_bins_log = false);
    SciQLopHistogram2DFunction* add_histogram2d(GetDataPyCallable&& callable,
                                                 const QString& name, int x_bins = 100,
                                                 int y_bins = 100, bool x_bins_log = false,
                                                 bool y_bins_log = false);
    SciQLopHistogram2DRemote* add_remote_histogram2d(const QString& name, int x_bins = 100,
                                                      int y_bins = 100);

    SciQLopHistogram* add_histogram(const QString& name, int bins = 64);
    SciQLopHistogramFunction* add_histogram(GetDataPyCallable&& callable, const QString& name,
                                            int bins = 64);

    SciQLopTimeline* add_timeline(QCPLaneLayout* layout);

    inline void set_scroll_factor(double factor) noexcept { m_scroll_factor = factor; }

    inline double scroll_factor() const noexcept { return m_scroll_factor; }

    inline QCPColorScale* color_scale() const noexcept { return m_color_scale; }

    //! Puts the colour scale in the layout without a colormap. Idempotent.
    void show_color_scale();
    //! Takes a scale shown by show_color_scale() back out of the layout. Do not use it
    //! on a plot with a colormap, which needs the scale.
    void hide_color_scale();
    //! A title row above the plot area; an empty title removes it.
    void set_title(const QString& title);
    inline QString title() const { return m_title ? m_title->text() : QString(); }
    //! The plot area's row: 1 under a title, 0 otherwise.
    int axis_rect_row() const;

    void minimize_margins();

    inline int calculateAutoMargin(QCP::MarginSide side)
    {
        return 0; // axisRect()->calculateAutoMargin(side);
    }

    QMargins minimal_axis_margins();

    inline QCPAxis* axis(const QCPAxis::AxisType type) const noexcept
    {
        return axisRect()->axis(type);
    }

    inline SciQLopPlotAxisInterface* axis(int index) const noexcept
    {
        if (index < m_axes.size())
            return m_axes[index];
        return nullptr;
    }

    inline void set_axis_range(const QCPAxis::AxisType type, double lower, double upper)
    {
        auto ax = this->axis(type);
        if (ax->range().lower != lower || ax->range().upper != upper)
        {
            ax->setRange(lower, upper);
            replot(rpQueuedReplot);
        }
    }

    inline std::pair<double, double> axis_range(const QCPAxis::AxisType type) const noexcept
    {
        auto ax = axis(type);
        return { ax->range().lower, ax->range().upper };
    }

    QList<SciQLopPlotAxisInterface*> selected_axes() const noexcept
    {
        QList<SciQLopPlotAxisInterface*> axes;
        for (auto ax : m_axes)
        {
            if (ax->selected())
                axes.append(ax);
        }
        return axes;
    }

    SciQLopPlotAxisInterface* axis_at(const QPointF& pos) const noexcept
    {
        for (auto ax : m_axes)
        {
            if (ax->qcp_axis()->selectTest(pos, false) >= 0)
                return ax;
        }
        return nullptr;
    }

    void replot(QCustomPlot::RefreshPriority priority = rpImmediateRefresh);

    void set_crosshair_enabled(bool enabled);
    bool crosshair_enabled() const;
    void show_crosshair_at_key(double key);
    void hide_crosshair();
    SciQLopCrosshair* crosshair() const { return m_crosshair; }

protected:
    virtual void mousePressEvent(QMouseEvent* event) override;
    virtual void mouseMoveEvent(QMouseEvent* event) override;
    virtual void enterEvent(QEnterEvent* event) override;
    virtual void leaveEvent(QEvent* event) override;
    virtual void mouseReleaseEvent(QMouseEvent* event) override;
    virtual void wheelEvent(QWheelEvent* event) override;

    virtual void keyPressEvent(QKeyEvent* event) override;

    virtual bool event(QEvent* event) override;

    virtual void resizeEvent(QResizeEvent* event) override;

    bool _update_mouse_cursor(QMouseEvent* event);
    bool _handle_tool_tip(QEvent* event);

    template <typename T, typename... Args>
    T* _new_plottable_wrapper(Args&&... args)
    {
        SciQLopGraphInterface* plottable = new T(this, std::forward<Args>(args)...);
        _register_plottable_wrapper(plottable);
        return static_cast<T*>(plottable);
    }

    void _register_plottable_wrapper(SciQLopPlottableInterface* plottable);
    bool _holds_color_map() const;

    //! Hide the left axis while no plottable is scaled to it (colormaps use yAxis2).
    void _update_value_axis_visibility();
    //! True while _update_value_axis_visibility is the one holding the left axis hidden.
    bool m_value_axis_hidden_here = false;

    void _ensure_colorscale_is_visible(SciQLopColorMap* cmap);
    void _ensure_colorscale_is_visible(SciQLopHistogram2D* hist);

    QCPAbstractPlottable* plottable(const QString& name) const;

    void _wheel_pan(QCPAxis* axis, const double wheelSteps);
    void _wheel_zoom(QCPAxis* axis, const double wheelSteps, const QPointF& pos);
    void _pinch_zoom(QPinchGesture* gesture);
#ifdef Q_OS_LINUX
    // Trackpad pinch on Linux (X11/Wayland, incl. GNOME) arrives as a native
    // gesture event, not synthesized touch points, so the Qt Gesture
    // Framework's QPinchGesture recognizer never fires for it.
    void _native_pinch_zoom(QNativeGestureEvent* event);
#endif

    int _minimal_margin(QCP::MarginSide side);
};
}

/*!
 * \brief The SciQLopPlot class
 *
 */
class ColorScaleController;

class SciQLopPlot : public SciQLopPlotInterface, public SciQLopExportable
{
    Q_OBJECT


protected:
    SciQLopPlotDummyAxis* m_time_axis = nullptr;
    _impl::SciQLopPlot* m_impl = nullptr;
    ColorScaleController* m_curve_scale = nullptr;
    SciQLopOverlay* m_overlay = nullptr;
    QPointer<SciQLopTheme> m_theme;
    QList<QColor> m_color_palette = {
        QColor(31, 119, 180),  QColor(255, 127, 14),  QColor(44, 160, 44),   QColor(214, 39, 40),
        QColor(148, 103, 189), QColor(140, 86, 75),   QColor(227, 119, 194), QColor(127, 127, 127),
        QColor(188, 189, 34),  QColor(23, 190, 207),
    };
    SciQLopPlotLegend* m_legend = nullptr;
    int m_color_palette_index = 0;
    bool m_auto_scale = false;
    bool m_fit_first_data = true;
    bool m_equal_aspect_ratio = false;
    QPointer<QCPLaneLayout> m_lane_layout;


    void _configure_color_map(SciQLopColorMapInterface* cmap, bool y_log_scale, bool z_log_scale);

    void _connect_callable_sync(SciQLopPlottableInterface* plottable, QObject* sync_with);
    //! Queued, so the rescale sees the data the request announced. With also_on_auto_scale,
    //! auto-scale honours the request as well as fit_first_data.
    void _rescale_on_request(SciQLopPlottableInterface* plottable, bool also_on_auto_scale);
    void _configure_histogram(SciQLopHistogram* hist, const QVariantMap& metadata);

    virtual QList<SciQLopPlotAxisInterface*> selected_axes() const noexcept override
    {
        return m_impl->selected_axes();
    }

    virtual SciQLopPlotAxisInterface* axis_at(const QPointF& pos) const noexcept override
    {
        return m_impl->axis_at(m_impl->mapFrom(this, pos));
    }

    void _configure_plotable(SciQLopGraphInterface* plottable, const QStringList& labels,
                             const QList<QColor>& colors, ::GraphType graph_type,
                             ::GraphMarkerShape marker = GraphMarkerShape::NoMarker);

    // Apply per-component cosmetics (palette/explicit colors, marker, scatter
    // line style) then names. Must run when the components actually exist.
    void _apply_component_style(SciQLopGraphInterface* plottable, const QList<QColor>& colors,
                                ::GraphType graph_type, ::GraphMarkerShape marker,
                                const QStringList& labels);
    void _apply_component_labels(SciQLopGraphInterface* plottable, const QStringList& labels);

    virtual SciQLopGraphInterface*
    plot_impl(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y, QStringList labels = QStringList(),
              QList<QColor> colors = QList<QColor>(), ::GraphType graph_type = GraphType::Line,
              ::GraphMarkerShape marker = GraphMarkerShape::NoMarker, QVariantMap metadata={}) override;

    virtual SciQLopColorMapInterface* plot_impl(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y,
                                                const SciQLopPyBuffer& z,
                                                QString name = "ColorMap",
                                                bool y_log_scale = false,
                                                bool z_log_scale = false,QVariantMap metadata={}) override;

    virtual SciQLopGraphInterface*
    plot_impl(GetDataPyCallable callable, QStringList labels = QStringList(),
              QList<QColor> colors = QList<QColor>(), ::GraphType graph_type = GraphType::Line,
              ::GraphMarkerShape marker = GraphMarkerShape::NoMarker,
              QObject* sync_with = nullptr,QVariantMap metadata={}) override;

    virtual SciQLopColorMapInterface* plot_impl(GetDataPyCallable callable,
                                                QString name = "ColorMap",
                                                bool y_log_scale = false, bool z_log_scale = false,
                                                QObject* sync_with = nullptr,QVariantMap metadata={}) override;

    virtual SciQLopColorMapInterface*
    plot_impl(const SciQLopPyBuffer& x, const SciQLopPyBuffer& y,
              QString name = "Histogram2D", int x_bins = 100,
              int y_bins = 100, bool x_bins_log = false, bool y_bins_log = false,
              QVariantMap metadata = {}) override;

    virtual SciQLopColorMapInterface*
    plot_impl(GetDataPyCallable callable, QString name = "Histogram2D",
              int x_bins = 100, int y_bins = 100, bool x_bins_log = false,
              bool y_bins_log = false, QObject* sync_with = nullptr,
              QVariantMap metadata = {}) override;

    virtual void toggle_selected_objects_visibility() noexcept override;

public:
    explicit SciQLopPlot(QWidget* parent = nullptr);
    virtual ~SciQLopPlot() Q_DECL_OVERRIDE;

    inline QCustomPlot* qcp_plot() const noexcept { return m_impl; }

    void export_paint(QPainter* painter, const QRect& target,
                      SciQLopExportTarget kind) override;

    /*!
     * \brief set_scroll_factor Set the scroll factor of the plot.
     * \param factor The new scroll factor.
     * \note The scroll factor is used to adjust the scroll speed of the plot.
     *
     * \sa scroll_factor
     */
    void set_scroll_factor(double factor) noexcept override;

    /*!
     * \brief scroll_factor Get the scroll factor of the plot.
     * \return The scroll factor.
     * \note The scroll factor is used to adjust the scroll speed of the plot.
     *
     * \sa set_scroll_factor
     */
    double scroll_factor() const noexcept override;

    /*!
     * \brief enable_cursor Enable or disable the cursor.
     * \param enable True to enable the cursor, false to disable it.
     * \note The cursor is a round marker that follows the mouse cursor on the plot and displays the
     * corresponding graph values.
     */
    void enable_cursor(bool enable = true) noexcept override;

    void set_crosshair_enabled(bool enable);
    bool crosshair_enabled() const;

    /*!
     * \brief show_crosshair_at_key Move the crosshair to \a key on the x/time axis.
     * \note No-op while the crosshair is disabled, and deliberately silent: it does
     *       not emit cursor_time_changed, so a synchronizer driving several plots
     *       cannot feed itself back.
     * \sa set_crosshair_enabled, hide_crosshair, crosshair_key
     */
    Q_SLOT void show_crosshair_at_key(double key);

    /*!
     * \brief hide_crosshair Hide the crosshair; crosshair_key() goes back to NaN.
     */
    Q_SLOT void hide_crosshair();

    /*!
     * \brief crosshair_key Key the crosshair currently sits on, NaN when hidden.
     */
    double crosshair_key() const;

    /*!
     * \brief key_at_pixel The x axis key under \a x, in this widget's coordinates (those of its
     * mouse and context menu events); works with the crosshair off, on linear and log axes.
     */
    [[nodiscard]] double key_at_pixel(double x) const;

    /*!
     * \brief crosshair_text Plain text of the crosshair tooltip, empty when hidden.
     */
    QString crosshair_text() const;

    void minimize_margins() override;

    SciQLopHistogram2D* add_histogram2d(const QString& name, int x_bins = 100,
                                        int y_bins = 100, bool x_bins_log = false,
                                        bool y_bins_log = false);
    SciQLopHistogram2DFunction* add_histogram2d(GetDataPyCallable&& callable,
                                                 const QString& name, int x_bins = 100,
                                                 int y_bins = 100, bool x_bins_log = false,
                                                 bool y_bins_log = false);

    //! \throws std::invalid_argument if bins <= 0.
    SciQLopHistogram* histogram(const SciQLopPyBuffer& values,
                                QString name = "Histogram", int bins = 64,
                                QVariantMap metadata = {}) override;
    //! Fetches over the time axis (or sync_with), never over x: x holds the values.
    //! \throws std::invalid_argument if bins <= 0.
    SciQLopHistogram* histogram(GetDataPyCallable callable,
                                QString name = "Histogram", int bins = 64,
                                QObject* sync_with = nullptr, QVariantMap metadata = {}) override;
    //! \throws std::invalid_argument unless edges has one more entry than heights has rows.
    SciQLopHistogram* bars(const SciQLopPyBuffer& edges, const SciQLopPyBuffer& heights,
                           QString name = "Bars",
                           QVariantMap metadata = {}) override;

    SciQLopTimeline* add_timeline(int lane_height = 22);
#ifndef BINDINGS_H
    QCPLaneLayout* lane_layout();
#endif

    //! Puts the plot into "lanes" mode for panel.add_timeline(): horizontal-only
    //! drag/zoom, lane names as y tick labels, fixed height tracking the layout.
    void configure_as_timeline(int lane_height = 22);

    SciQLopWaterfallGraph* add_waterfall(const QString& name,
                                         const QStringList& labels = {},
                                         const QList<QColor>& colors = {});

    SciQLopWaterfallGraphFunction* add_waterfall(GetDataPyCallable callable,
                                                  const QString& name,
                                                  const QStringList& labels = {},
                                                  const QList<QColor>& colors = {});

    SciQLopLineGraphRemote* add_remote_line_graph(const QStringList& labels = QStringList(),
                                                  QVariantMap metadata = {});

    SciQLopCurveRemote* add_remote_curve(const QStringList& labels = QStringList(),
                                         QVariantMap metadata = {});

    SciQLopWaterfallGraphRemote* add_remote_waterfall(const QStringList& labels = QStringList(),
                                                      QVariantMap metadata = {});

    SciQLopColorMapRemote* add_remote_color_map(const QString& name);

    SciQLopHistogram2DRemote* add_remote_histogram2d(const QString& name, int x_bins = 100,
                                                     int y_bins = 100, bool x_bins_log = false,
                                                     bool y_bins_log = false);

    SciQLopOverlay* overlay();

    //! A colormap or a 2D histogram is on the plot. The colour scale can also be shown
    //! for coloured curves: ask color_scale()->visible() for that.
    bool has_colormap() const;

    inline QCPColorScale* color_scale() const noexcept { return m_impl->color_scale(); }

    inline void show_color_scale() { m_impl->show_color_scale(); }

    /*!
     * \brief Curves coloured by a scalar share this plot's colour scale (shown while
     *        one is coloured, range following the data, log and gradient settable).
     *        Off, each curve colours itself over its own range with no scale. A
     *        colormap on the plot keeps the scale to itself either way.
     */
    bool curve_color_scale_enabled() const noexcept;
    void set_curve_color_scale_enabled(bool enabled);
    //! While on (the default) the scale range follows the coloured curves; setting the
    //! range through z_axis() switches it off.
    bool z_auto_range() const noexcept;
    void set_z_auto_range(bool enabled);
    void set_z_gradient(::ColorGradient gradient);
    //! The gradient the plot's colour scale shows (a colormap's, or the coloured curves').
    ::ColorGradient z_gradient() const noexcept;
#ifndef BINDINGS_H
    //! For the curves only: called when their colour scalar changes or they go away.
    void update_curve_color_scale();
    //! A curve's own gradient: kept away from a colormap's scale, unlike set_z_gradient().
    void request_z_gradient(::ColorGradient gradient);
#endif
    inline void hide_color_scale() { m_impl->hide_color_scale(); }

    inline int calculateAutoMargin(QCP::MarginSide side)
    {
        return m_impl->calculateAutoMargin(side);
    }

    inline virtual SciQLopPlotAxisInterface* time_axis() const noexcept override
    {
        return m_time_axis;
    }

    inline virtual SciQLopPlotAxisInterface* x_axis() const noexcept Q_DECL_OVERRIDE
    {
        return m_impl->axis(0);
    }

    inline virtual SciQLopPlotAxisInterface* y_axis() const noexcept Q_DECL_OVERRIDE
    {
        return m_impl->axis(1);
    }

    inline virtual SciQLopPlotAxisInterface* z_axis() const noexcept Q_DECL_OVERRIDE
    {
        return m_impl->axis(4);
    }

    inline virtual SciQLopPlotAxisInterface* x2_axis() const noexcept Q_DECL_OVERRIDE
    {
        return m_impl->axis(2);
    }

    inline virtual SciQLopPlotAxisInterface* y2_axis() const noexcept Q_DECL_OVERRIDE
    {
        return m_impl->axis(3);
    }

    inline virtual SciQLopPlotLegendInterface* legend() const noexcept override { return m_legend; }

    void set_theme(SciQLopTheme* theme) override;
    SciQLopTheme* theme() const override { return m_theme; }

    void deselect_all() override;

    void replot(bool immediate = false) override;


    //! Item factories: see SciQLopPlotInterface.
    SciQLopTextItem* text(const QString& text, const QPointF& position, bool read_only = true, Coordinates coordinates = Coordinates::Pixels) override;
    SciQLopPixmapItem* pixmap(const QPixmap& pixmap, const QRectF& rect, bool read_only = true, Coordinates coordinates = Coordinates::Pixels) override;
    SciQLopEllipseItem* ellipse(const QRectF& rect, bool read_only = true, Coordinates coordinates = Coordinates::Pixels, const QString& tooltip = "") override;
    SciQLopEllipseItem* ellipse(const QRectF& rect, const QPen& pen, const QBrush& brush, bool read_only = true, Coordinates coordinates = Coordinates::Pixels, const QString& tooltip = "") override;
    SciQLopEllipseItem* ellipse(const QRectF& rect, const QColor& line_color, qreal line_width, const QColor& fill_color, bool read_only = true, Coordinates coordinates = Coordinates::Pixels, const QString& tooltip = "") override;
    SciQLopCurvedLineItem* curved_line(const QPointF& start, const QPointF& stop, LineTermination start_terminator = LineTermination::NoneTermination, LineTermination stop_terminator = LineTermination::Arrow, Coordinates coordinates = Coordinates::Pixels, const QString& tooltip = "") override;
    SciQLopSpan* span(std::optional<SciQLopPlotRange> key_range = std::nullopt,
                      std::optional<SciQLopPlotRange> value_range = std::nullopt,
                      QColor color = QColor::fromRgb(100, 100, 100, 100), bool read_only = false,
                      bool visible = true, const QString& tooltip = "",
                      Coordinates coordinates = Coordinates::Data,
                      const QString& id = "") override;
    SciQLopStraightLine* straight_line(double position, Qt::Orientation orientation,
                                       QColor color = QColor::fromRgb(0, 0, 0),
                                       bool read_only = true, bool visible = true,
                                       const QString& tooltip = "",
                                       Coordinates coordinates = Coordinates::Data) override;

    virtual SciQLopPlottableInterface* plottable(int index = -1) override;
    virtual SciQLopPlottableInterface* plottable(const QString& name) override;
    virtual QList<SciQLopPlottableInterface*> plottables() const noexcept override;

    //! x, y, x2, y2 and the colour scale's z axis.
    QList<SciQLopPlotAxisInterface*> axes() const;
    //! The union of the plottables' key ranges; invalid while none holds data.
    SciQLopPlotRange data_range() const;

    inline virtual QList<QColor> color_palette() const noexcept override { return m_color_palette; }

    inline virtual void set_color_palette(const QList<QColor>& palette) noexcept override
    {
        m_color_palette = palette;
    }

    inline virtual void set_auto_scale(bool auto_scale) noexcept override
    {
        m_auto_scale = auto_scale;
        Q_EMIT auto_scale_changed(auto_scale);
    }
    inline virtual bool auto_scale() const noexcept override { return m_auto_scale; }

    //! Whether a graph's first data fits the axes (the default). Off keeps the ranges
    //! the caller set; rescale_axes() still fits on request.
    inline void set_fit_first_data(bool fit) noexcept { m_fit_first_data = fit; }
    inline bool fit_first_data() const noexcept { return m_fit_first_data; }

    void set_equal_aspect_ratio(bool enabled) noexcept;
    bool equal_aspect_ratio() const noexcept { return m_equal_aspect_ratio; }

    bool save(const QString& filename, int width = 0, int height = 0,
              double scale = 1.0, int quality = -1, const QString& format = {}) override;
    bool save_pdf(const QString& filename, int width = 0, int height = 0) override;
    bool save_svg(const QString& filename, int width = 0, int height = 0) override;
    bool save_png(const QString& filename, int width = 0, int height = 0,
                  double scale = 1.0, int quality = -1) override;
    bool save_jpg(const QString& filename, int width = 0, int height = 0,
                  double scale = 1.0, int quality = -1) override;
    bool save_bmp(const QString& filename, int width = 0, int height = 0,
                  double scale = 1.0) override;

    //! A title above the plot area; "" removes it.
    void set_title(const QString& title);
    inline QString title() const { return m_impl->title(); }

#ifdef BINDINGS_H
#define Q_SIGNAL
signals:
#endif
    Q_SIGNAL void title_changed(const QString& title);

public:
    //! A timeline plot asks for its lanes' natural height; other plots keep QFrame's hint.
    QSize sizeHint() const override;

#ifndef BINDINGS_H
Q_SIGNALS:
    //! A timeline plot's natural height changed; \a previous is 0 the first time.
    void natural_height_changed(int previous, int natural);
#endif

private:
    Q_SLOT void _enforce_equal_aspect();
    Q_SLOT void _update_timeline_geometry();
    Q_SLOT void _move_graphs_to_right_axis();
    int m_timeline_natural_height = 0;

    friend class SciQLopNDProjectionPane;
    //! The axes the caller steers, with their ranges when a batch announced a fit.
    using CallerRanges = QList<std::pair<QPointer<SciQLopPlotAxisInterface>, SciQLopPlotRange>>;
    //! A fit a batch asked for, as things stood when it was announced.
    struct PendingFit
    {
        CallerRanges caller_ranges;
        quint64 fit_count = 0;
        //! The graph whose first-data fit this is, if it is one.
        QPointer<SciQLopPlottableInterface> first_fit_of;
        //! How many times the fits were re-armed before this one was announced.
        quint64 rearms = 0;
    };
    //! When `signal` announces a batch and `wanted()` agrees, fits the axes once the batch is
    //! shown. The caller's ranges are read as the batch arrives: the fit runs later and must
    //! not undo a view the caller set in between. `first_fit` marks the first-data request.
    template <typename Sender, typename Signal, typename Wanted>
    void _fit_on(Sender* sender, Signal signal, Wanted wanted, bool first_fit = false);
    CallerRanges _caller_ranges() const;
    static CallerRanges _ranges_of(const QList<SciQLopPlotAxisInterface*>& axes);
    //! Fits once every graph shows its latest batch: NeoQCP stages new data on a rendered
    //! graph and swaps it in later, and a rescale before that fits the data being replaced.
    void _fit_once_data_shown(PendingFit fit);
    void _run_waiting_fits();
    //! Draws the graphs that have all their data as not busy while it lives.
    class Undimmed
    {
        QList<QPointer<QCPAbstractPlottable>> m_plottables;

    public:
        Undimmed() = default;
        Undimmed(Undimmed&&) = default;
        ~Undimmed();
        void show(const QList<QCPAbstractPlottable*>& plottables);
    };
    //! An image saved now holds the samples still being sorted, in the view that fits them.
    [[nodiscard]] Undimmed _ready_for_export();
    void _fit(const PendingFit& fit);
    //! Fits the axes the caller left alone. True when the batch got fitted, by this fit or by
    //! one run since its announcement (which saw it too).
    bool _fit_axes_left_alone(const PendingFit& fit);
    //! The axes a fit must leave alone once the caller moved them: the key axes. A caller's
    //! key range drives what gets fetched, while graphs move their own value axes as data
    //! lands (a colour map's auto_scale_y), which is no caller's choice.
    virtual QList<SciQLopPlotAxisInterface*> _caller_axes() const
    {
        return { x_axis(), x2_axis() };
    }
    //! False when the axes only fit together: a fit that must leave a moved axis alone then
    //! fits none.
    virtual bool _fits_axes_one_by_one() const noexcept { return true; }
    //! How many fits `_fit` ran (not rescales: a user's rescale may fit a batch NeoQCP has not
    //! swapped in yet). A fit whose count moved since its batch's announcement is served.
    virtual quint64& _fit_count() noexcept { return m_fit_count; }
    quint64 m_fit_count = 0;
    QList<PendingFit> m_fits_waiting_for_data;
    //! A projection's linking decides which axes and which fit count a fit uses, so a fit
    //! announced before a linking change settles against a snapshot taken at the change.
    void _rearm_pending_fits();
    PendingFit _rearmed(const PendingFit& fit) const;
    PendingFit m_rearm;
};

inline QList<SciQLopPlot*> only_sciqlopplots(const QList<SciQLopPlotInterface*>& plots)
{
    QList<SciQLopPlot*> filtered;
    for (auto plot : plots)
    {
        if (auto p = dynamic_cast<SciQLopPlot*>(plot))
            filtered.append(p);
    }
    return filtered;
}

inline QList<QPointer<SciQLopPlot>>
only_sciqlopplots(const QList<QPointer<SciQLopPlotInterface>>& plots)
{
    QList<QPointer<SciQLopPlot>> filtered;
    for (auto& plot : plots)
    {
        if (!plot.isNull())
        {
            if (auto p = dynamic_cast<SciQLopPlot*>(plot.data()))
                filtered.append(p);
        }
    }
    return filtered;
}
