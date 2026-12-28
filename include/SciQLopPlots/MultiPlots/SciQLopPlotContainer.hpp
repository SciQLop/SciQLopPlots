/*------------------------------------------------------------------------------
-- This file is a part of the SciQLop Software
-- Copyright (C) 2024, Plasma Physics Laboratory - CNRS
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
#include <QSplitter>

#include "SciQLopPlotCollection.hpp"
#include "SciQLopPlots/Export/SciQLopExportable.hpp"

class SciQLopPlotInterface;
class SciQLopPlotPanelInterface;

class SciQLopPlotContainer : public QSplitter,
                             public SciQLopPlotCollectionInterface,
                             public SciQLopExportable
{
    Q_OBJECT

    QMap<QString, SciQLopPlotCollectionBehavior*> _behaviors;
    QList<QColor> _color_palette = {
        QColor(31, 119, 180),  QColor(255, 127, 14),  QColor(44, 160, 44),   QColor(214, 39, 40),
        QColor(148, 103, 189), QColor(140, 86, 75),   QColor(227, 119, 194), QColor(127, 127, 127),
        QColor(188, 189, 34),  QColor(23, 190, 207),  QColor(31, 119, 180),  QColor(255, 127, 14),
        QColor(44, 160, 44),   QColor(214, 39, 40),   QColor(148, 103, 189), QColor(140, 86, 75),
        QColor(227, 119, 194), QColor(127, 127, 127), QColor(188, 189, 34),  QColor(23, 190, 207),
        QColor(31, 119, 180),  QColor(255, 127, 14),  QColor(44, 160, 44),   QColor(214, 39, 40),
        QColor(148, 103, 189), QColor(140, 86, 75),   QColor(227, 119, 194), QColor(127, 127, 127),
        QColor(188, 189, 34),  QColor(23, 190, 207),  QColor(31, 119, 180),  QColor(255, 127, 14)
    };
    SciQLopPlotRange _time_axis_range { std::nan(""), std::nan(""), true };
    SciQLopPlotRange _x_axis_range;
    void announce_plot(SciQLopPlotInterface* plot, int index);
    void announce_panel(SciQLopPlotPanelInterface* panel, int index);
    int widget_position(int index) const;


public:
    Q_PROPERTY(bool empty READ empty FINAL);

    SciQLopPlotContainer(QWidget* parent = nullptr, Qt::Orientation orientation = Qt::Vertical);
    virtual ~SciQLopPlotContainer();

    void insertWidget(int index, QWidget* widget);
    void addWidget(QWidget* widget);
    void insert_plot(int index, SciQLopPlotInterface* plot) Q_DECL_OVERRIDE;
    void add_plot(SciQLopPlotInterface* plot) Q_DECL_OVERRIDE;
    void move_plot(int from, int to) Q_DECL_OVERRIDE;
    void move_plot(SciQLopPlotInterface* plot, int to) Q_DECL_OVERRIDE;
    //! \a from and \a to are widget indices, as insert_panel takes.
    void move_panel(int from, int to);
    void move_panel(SciQLopPlotPanelInterface* panel, int to);
    void remove_plot(SciQLopPlotInterface* plot) Q_DECL_OVERRIDE;
    void remove_plot(SciQLopPlotInterface* plot, bool destroy);
    void removeWidget(QWidget* widget, bool destroy);

    inline virtual void replot(bool immediate = false) Q_DECL_OVERRIDE
    {
        for (auto plot : plots())
        {
            plot->replot(immediate);
        }
    }

    inline int index(SciQLopPlotInterface* plot) const Q_DECL_OVERRIDE
    {
        return indexOf(plot);
    }

    inline virtual int index(const QPointF& pos) const Q_DECL_OVERRIDE
    {
        for(int i=0, cnt=count(); i<cnt; i++)
        {
            if (widget(i)->geometry().contains(pos.toPoint()))
                return i;
        }
        return -1;
    }

    virtual void clear() Q_DECL_OVERRIDE;

    inline virtual QWidget* widget_at(const QPointF& pos) const Q_DECL_OVERRIDE
    {
        for(int i=0, cnt=count(); i<cnt; i++)
        {
            if (widget(i)->geometry().contains(pos.toPoint()))
                return widget(i);
        }
        return nullptr;
    }

    inline virtual SciQLopPlotInterface* plot_at(int index) const Q_DECL_OVERRIDE
    {
        for (int i = 0, cnt = count(), idx = -1; i < cnt; i++)
        {
            if (qobject_cast<SciQLopPlotInterface*>(widget(i)))
                idx++;
            if (idx == index)
                return qobject_cast<SciQLopPlotInterface*>(widget(i));
        }
        return nullptr;
    }

    virtual inline std::size_t plot_count() const Q_DECL_OVERRIDE
    {
        std::size_t count = 0;
        for (int i = 0; i < this->count(); i++)
        {
            if (qobject_cast<SciQLopPlotInterface*>(widget(i)))
            {
                count++;
            }
        }
        return count;
    }

    virtual inline QList<QPointer<SciQLopPlotInterface>> plots() const Q_DECL_OVERRIDE
    {
        QList<QPointer<SciQLopPlotInterface>> plots;
        plots.reserve(count());
        for (int i = 0; i < count(); i++)
        {
            if (auto p = qobject_cast<SciQLopPlotInterface*>(widget(i)); p)
            {
                plots.emplace_back(p);
            }
        }
        return plots;
    }

    virtual QList<QWidget*> child_widgets() const Q_DECL_OVERRIDE;

    void export_paint(QPainter* painter, const QRect& target,
                      SciQLopExportTarget kind) override;

    inline virtual bool contains(SciQLopPlotInterface* plot) const Q_DECL_OVERRIDE
    {
        for(int i=0, cnt=count(); i<cnt; i++)
            if (widget(i) == plot)
                return true;
        return false;
    }

    inline virtual bool empty() const Q_DECL_OVERRIDE { return count() == 0; }

    virtual std::size_t size() const Q_DECL_OVERRIDE { return count(); }

    virtual std::size_t content_height() const Q_DECL_OVERRIDE;
    virtual std::size_t content_width() const Q_DECL_OVERRIDE;

    inline void set_x_axis_range(const SciQLopPlotRange& range) Q_DECL_OVERRIDE
    {
        _x_axis_range = range;
        for (auto plot : plots())
        {
            if (auto* axis = plot->synchronized_axis(AxisType::XAxis))
                axis->set_range(range);
        }
    }

    inline virtual const SciQLopPlotRange& x_axis_range() const Q_DECL_OVERRIDE
    {
        return _x_axis_range;
    }

    inline virtual void set_time_axis_range(const SciQLopPlotRange& range) Q_DECL_OVERRIDE
    {
        _time_axis_range = range;
        for (auto plot : plots())
        {
            if (auto* axis = plot->time_axis())
                axis->set_range(range);
        }
    }

    inline virtual const SciQLopPlotRange& time_axis_range() const Q_DECL_OVERRIDE
    {
        return _time_axis_range;
    }

    SciQLopPlotCollectionBehavior*
    register_behavior(SciQLopPlotCollectionBehavior* behavior) Q_DECL_OVERRIDE;

    SciQLopPlotCollectionBehavior* behavior(const QString& type_name) const Q_DECL_OVERRIDE;

    void remove_behavior(const QString& type_name) Q_DECL_OVERRIDE;

    void organize_plots();
    //! Gives \a widget \a height pixels, taken from or given to the others in proportion.
    void set_widget_height(QWidget* widget, int height);
    void give_fair_share(QWidget* added, QList<int> previous);

    inline virtual QList<QColor> color_palette() const noexcept override { return _color_palette; }

    inline virtual void set_color_palette(const QList<QColor>& palette) noexcept override
    {
        _color_palette = palette;
    }


#ifdef BINDINGS_H
#define Q_SIGNAL
signals:
#endif
    Q_SIGNAL void plot_list_changed(const QList<QPointer<SciQLopPlotInterface>>& plots);
    //! The library's own per-plot setup (behaviors, panel legend, theme, span creator), emitted
    //! before any public signal: a user slot may delete the plot, and later receivers of the same
    //! signal would get a dangling pointer.
    Q_SIGNAL void plot_joined(SciQLopPlotInterface* plot);
    Q_SIGNAL void plot_added(SciQLopPlotInterface* plot);
    Q_SIGNAL void plot_removed(SciQLopPlotInterface* plot);
    Q_SIGNAL void plot_moved(SciQLopPlotInterface* plot, int to);
    Q_SIGNAL void plot_inserted(SciQLopPlotInterface* plot, int at);

    Q_SIGNAL void panel_added(SciQLopPlotPanelInterface* panel);
    Q_SIGNAL void panel_removed(SciQLopPlotPanelInterface* panel);
    Q_SIGNAL void panel_moved(SciQLopPlotPanelInterface* panel, int to);
    Q_SIGNAL void panel_inserted(SciQLopPlotPanelInterface* panel, int at);

};
