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
#include "SciQLopPlots/Products/ProductsView.hpp"
#include "SciQLopPlots/Products/ProductsFlatFilterModel.hpp"
#include "SciQLopPlots/Products/ProductsModel.hpp"
#include "SciQLopPlots/Products/ProductsTreeFilterModel.hpp"
#include "SciQLopPlots/Products/ProductsScoreDelegate.hpp"
#include "SciQLopPlots/Products/QueryLineEdit.hpp"
#include "SciQLopPlots/Products/QueryParser.hpp"
#include <QAbstractItemView>
#include "SciQLopPlots/Products/InventoryMount.hpp"
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <magic_enum/magic_enum.hpp>
#include <memory>

ProductsView::ProductsView(QWidget* parent) : QWidget(parent)
{
    this->setWindowTitle("Products");
    auto* layout = new QVBoxLayout(this);

    m_query_line_edit = new QueryLineEdit(this);
    layout->addWidget(m_query_line_edit);

    auto* toolbar = new QHBoxLayout();
    m_view_toggle = new QToolButton(this);
    m_view_toggle->setText("List");
    m_view_toggle->setToolTip("Toggle tree/list view");
    m_view_toggle->setCheckable(true);
    m_view_toggle->hide();
    toolbar->addWidget(m_view_toggle);

    m_result_count = new QLabel(this);
    m_result_count->hide();
    toolbar->addWidget(m_result_count);
    toolbar->addStretch();
    layout->addLayout(toolbar);

    m_stack = new QStackedWidget(this);

    m_tree_filter = new ProductsTreeFilterModel(this);
    m_tree_filter->setSourceModel(ProductsModel::instance());

    m_tree_view = new QTreeView(this);
    m_tree_view->setModel(m_tree_filter);
    m_tree_view->setHeaderHidden(true);
    m_tree_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree_view->setRootIsDecorated(true);
    m_tree_view->setAlternatingRowColors(true);
    m_tree_view->setDragEnabled(true);
    connect(ProductsModel::instance(), &ProductsModel::load_failed, m_tree_view,
            [this](const QModelIndex& index) { m_tree_view->collapse(m_tree_filter->mapFromSource(index)); });
    m_stack->addWidget(m_tree_view);

    m_flat_filter = new ProductsFlatFilterModel(ProductsModel::instance(), this);
    // Matching is deferred to zero-interval timer batches: the count is only
    // known as rows stream in, never synchronously after set_query.
    connect(m_flat_filter, &QAbstractItemModel::rowsInserted, this,
            &ProductsView::update_result_count);
    connect(m_flat_filter, &QAbstractItemModel::rowsRemoved, this,
            &ProductsView::update_result_count);
    connect(m_flat_filter, &QAbstractItemModel::modelReset, this,
            &ProductsView::update_result_count);

    m_list_view = new QListView(this);
    m_list_view->setModel(m_flat_filter);
    m_list_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list_view->setAlternatingRowColors(true);
    m_list_view->setDragEnabled(true);
    m_stack->addWidget(m_list_view);

    m_score_delegate = new ProductsScoreDelegate(this);
    m_tree_view->setItemDelegate(m_score_delegate);
    m_list_view->setItemDelegate(m_score_delegate);

    m_stack->setCurrentWidget(m_tree_view);
    layout->addWidget(m_stack);

    // Search syntax help is shown as the search-bar hover tooltip (set by
    // QueryLineEdit::refresh_help). No popup/panel — nothing to get stuck.
    connect(m_query_line_edit, &QueryLineEdit::queryChanged, this,
            &ProductsView::on_query_changed);
    connect(m_view_toggle, &QToolButton::toggled, this,
            [this](bool) { toggle_view(); });

    m_completion_refresh_timer = new QTimer(this);
    m_completion_refresh_timer->setSingleShot(true);
    m_completion_refresh_timer->setInterval(1000);
    connect(m_completion_refresh_timer, &QTimer::timeout, this,
            &ProductsView::refresh_completions);
    for (auto signal : { &QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved })
        connect(ProductsModel::instance(), signal, this,
                [this]() { m_completion_refresh_timer->start(); });
    connect(ProductsModel::instance(), &ProductsModel::inventory_changed, this,
            [this]() { m_completion_refresh_timer->start(); });

    refresh_completions();
}

void ProductsView::on_query_changed(const Query& query)
{
    bool has_query = !query.free_text_tokens.isEmpty() || !query.filters.isEmpty();

    m_tree_filter->set_query(query);
    m_flat_filter->set_query(query);
    emit free_text_query_changed(query.free_text_tokens);

    if (has_query)
    {
        m_view_toggle->show();
        m_result_count->show();
        toggle_view();
    }
    else
    {
        m_view_toggle->hide();
        m_result_count->hide();
        m_stack->setCurrentWidget(m_tree_view);
    }

    update_result_count();
}

void ProductsView::toggle_view()
{
    // The tree is the default while filtering; the flat list is opt-in.
    QWidget* current = m_view_toggle->isChecked() ? static_cast<QWidget*>(m_list_view)
                                                  : static_cast<QWidget*>(m_tree_view);
    m_stack->setCurrentWidget(current);
}

void ProductsView::update_result_count()
{
    int count = m_flat_filter->rowCount();
    m_result_count->setText(QString("%1 result%2").arg(count).arg(count != 1 ? "s" : ""));
}

void ProductsView::refresh_completions()
{
    QStringList field_names = { "provider", "type", "after", "before" };
    QMap<QString, QStringList> field_values;
    QStringList product_names;

    QStringList type_values;
    for (auto val : magic_enum::enum_values<ParameterType>())
    {
        if (val != ParameterType::NotAParameter)
            type_values.append(
                QString::fromStdString(std::string(magic_enum::enum_name(val))).toLower());
    }
    field_values["type"] = type_values;

    QSet<QString> providers;
    QSet<QString> metadata_keys;

    const auto products = SearchableProducts::in(ProductsModel::instance());
    for (const auto* node : products.nodes)
    {
        product_names.append(node->name());
        if (!node->provider().isEmpty())
            providers.insert(node->provider());
        const auto metadata = node->metadata();
        for (const auto& [key, value] : metadata.asKeyValueRange())
        {
            if (!field_names.contains(key))
                metadata_keys.insert(key);
            if (const auto text = value.toString(); !text.isEmpty())
                field_values[key].append(text);
        }
    }
    field_values["provider"] = providers.values();
    for (const auto& key : metadata_keys)
        field_names.append(key);

    for (auto it = field_values.begin(); it != field_values.end(); ++it)
        it.value().removeDuplicates();

    m_query_line_edit->set_completions(field_names, field_values, product_names);
    m_query_line_edit->set_value_source({});
    set_known_fields(field_names);
    complete_from_inventories(products.inventories, field_names, field_values, product_names);
}

void ProductsView::set_known_fields(const QStringList& field_names)
{
    QSet<QString> known_fields_set;
    for (const auto& f : field_names)
        known_fields_set.insert(f.toLower());
    m_query_line_edit->set_known_fields(known_fields_set);
}

//! Field names come once the background read ends; their values are read when asked for: copying them all would take
//! as much memory as the nodes this avoids.
void ProductsView::complete_from_inventories(const QList<InventoryMount*>& inventories, const QStringList& field_names,
                                             const QMap<QString, QStringList>& field_values,
                                             const QStringList& product_names)
{
    struct Known
    {
        QStringList field_names;
        QList<std::pair<QPointer<InventoryMount>, std::shared_ptr<const InventoryProducts>>> inventories;
    };
    const auto known = std::make_shared<Known>(Known { field_names, {} });
    const auto values = [known, built_in = QStringList { "type", "after", "before" }](const QString& field)
    {
        QStringList found;
        if (!built_in.contains(field))
            for (const auto& [mount, products] : std::as_const(known->inventories))
                if (mount && mount->host())
                    found += distinct_values(mount->inventory(), *products, field);
        found.removeDuplicates();
        return found;
    };
    for (auto* inventory : inventories)
        inventory->list_fields(
            this,
            [=, this](const QSet<QString>& fields, std::shared_ptr<const InventoryProducts> products)
            {
                known->inventories.append({ inventory, std::move(products) });
                for (const auto& field : fields)
                    if (!known->field_names.contains(field))
                        known->field_names.append(field);
                m_query_line_edit->set_completions(known->field_names, field_values, product_names);
                m_query_line_edit->set_value_source(values);
                set_known_fields(known->field_names);
            });
}

void ProductsView::set_search_help(const QString& html)
{
    m_query_line_edit->set_help_text(html);
}

QString ProductsView::search_help() const
{
    return m_query_line_edit->help_text();
}

void ProductsView::set_external_scores(const QString& signal_name,
                                        const QHash<QString, QVariant>& scores)
{
    m_tree_filter->set_external_scores(signal_name, scores);
    m_flat_filter->set_external_scores(signal_name, scores);
}

void ProductsView::set_signal_enabled(const QString& signal_name, bool enabled)
{
    m_tree_filter->set_signal_enabled(signal_name, enabled);
    m_flat_filter->set_signal_enabled(signal_name, enabled);
}

bool ProductsView::signal_enabled(const QString& signal_name) const
{
    return m_tree_filter->signal_enabled(signal_name);
}

QStringList ProductsView::registered_signals() const
{
    return m_tree_filter->registered_signals();
}

void ProductsView::set_score_merge_strategy(ScoreMergeStrategy strategy)
{
    m_tree_filter->set_score_merge_strategy(strategy);
    m_flat_filter->set_score_merge_strategy(strategy);
}

ScoreMergeStrategy ProductsView::score_merge_strategy() const
{
    return m_tree_filter->score_merge_strategy();
}

void ProductsView::set_signal_weight(const QString& signal_name, double weight)
{
    m_tree_filter->set_signal_weight(signal_name, weight);
    m_flat_filter->set_signal_weight(signal_name, weight);
}

double ProductsView::signal_weight(const QString& signal_name) const
{
    return m_tree_filter->signal_weight(signal_name);
}

void ProductsView::set_override_signal(const QString& signal_name)
{
    m_tree_filter->set_override_signal(signal_name);
    m_flat_filter->set_override_signal(signal_name);
}

QString ProductsView::override_signal() const
{
    return m_tree_filter->override_signal();
}
