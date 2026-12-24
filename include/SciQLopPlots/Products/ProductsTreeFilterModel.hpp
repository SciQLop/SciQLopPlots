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
#include "SciQLopPlots/Products/ProductRef.hpp"
#include "SciQLopPlots/Products/QueryParser.hpp"
#include "SciQLopPlots/Products/ProductsScoreRoles.hpp"
#include "SciQLopPlots/Products/ScoreSignalRegistry.hpp"
#include "SciQLopPlots/Products/ScoreMerge.hpp"
#include <QHash>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QVariant>

class ProductsModelNode;
struct InventorySearchResult;

class ProductsTreeFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT

    // See ProductsFlatFilterModel.hpp's BATCH_SIZE comment -- same
    // reasoning (2026-07-22): now that process_score_batch() scores each
    // batch in parallel, a bigger batch barely costs more wall-clock time,
    // while every batch still pays a fixed per-tick cost (QTimer dispatch,
    // thread-pool wait). Kept in sync with the flat model's value rather
    // than independently re-tuned.
    static constexpr int BATCH_SIZE = 2000;

    // Committed state: what filterAcceptsRow()/data() currently expose. Only
    // ever updated atomically, all-at-once, by finish_scoring() -- so a
    // reader never sees scores for one query mixed with a cutoff for
    // another.
    Query m_query;
    int m_max_score_tiers = 2;
    double m_score_cutoff = 0;
    double m_max_score = 0;
    QHash<ProductRef, double> m_node_scores;
    QSet<double> m_distinct_scores;

    struct CoverageInfo
    {
        int matched = 0;
        int total = 0;
    };
    QHash<ProductRef, CoverageInfo> m_coverage; // totals of nodes only
    QHash<ProductRef, int> m_inventory_totals;

    ScoreSignalRegistry m_score_signals;
    ScoreMergeStrategy m_merge_strategy = ScoreMergeStrategy::Max;
    QHash<QString, double> m_signal_weights;
    QString m_override_signal;

    // Raw per-signal scores from the last completed scoring pass, kept
    // after settling so set_score_merge_strategy()/set_signal_weight()/
    // set_override_signal() -- like set_max_score_tiers() already does --
    // can cheaply re-rank without re-running the DP scorer.
    QHash<ProductRef, ProductSignals> m_node_raw_signals;
    QHash<QString, double> m_signal_maxes;

    // Pending state: in-flight background scoring for a query that hasn't
    // been committed yet. filterAcceptsRow()/data() never read these --
    // the view keeps showing the previous committed results until
    // finish_scoring() swaps pending into committed in one shot.
    Query m_pending_query;
    QList<ProductsModelNode*> m_pending_leaves;
    QHash<ProductRef, ProductSignals> m_pending_raw_signals;
    QHash<QString, double> m_pending_signal_maxes;
    QHash<ProductRef, int> m_pending_inventory_totals;
    int m_pending_inventories = 0; // mounted inventories still being searched, in the background
    int m_batch_cursor = 0;
    int m_batch_generation = 0;
    bool m_structure_changed = false;
    QTimer* m_batch_timer;
    bool m_scores_changed = false; // since the search in progress began

public:
    ProductsTreeFilterModel(QObject* parent = nullptr);

    void set_query(const Query& query);

    // The tree has no ranked/flat view to fall back on, so unlike
    // ProductsFlatFilterModel it needs an explicit notion of "how many
    // distinct score tiers count as a match" — a raw score threshold would
    // be meaningless across queries/corpora (see ProductsFlatFilterModel's
    // free_text_score: the scale is small, coarse, and length-dependent).
    void set_max_score_tiers(int max_tiers);
    int max_score_tiers() const noexcept { return m_max_score_tiers; }

    //! From any thread, at any moment: a search in progress ends, then runs once more with these.
    void set_external_scores(const QString& signal_name, const QHash<QString, QVariant>& scores)
    {
        m_score_signals.set_scores(signal_name, scores);
        _search_again();
    }
    void set_signal_enabled(const QString& signal_name, bool enabled)
    {
        m_score_signals.set_signal_enabled(signal_name, enabled);
        _search_again();
    }
    bool signal_enabled(const QString& signal_name) const
    {
        return m_score_signals.signal_enabled(signal_name);
    }
    QStringList registered_signals() const { return m_score_signals.registered_signals(); }

    void set_score_merge_strategy(ScoreMergeStrategy strategy)
    {
        m_merge_strategy = strategy;
        remerge_committed();
    }
    ScoreMergeStrategy score_merge_strategy() const noexcept { return m_merge_strategy; }

    void set_signal_weight(const QString& signal_name, double weight)
    {
        m_signal_weights.insert(signal_name, weight);
        remerge_committed();
    }
    double signal_weight(const QString& signal_name) const
    {
        return m_signal_weights.value(signal_name, 1.0);
    }

    void set_override_signal(const QString& signal_name)
    {
        m_override_signal = signal_name;
        remerge_committed();
    }
    QString override_signal() const { return m_override_signal; }

    QVariant data(const QModelIndex& index, int role) const override;

    //! Doesn't look at the children, which would create the nodes of a mounted inventory.
    bool hasChildren(const QModelIndex& parent = QModelIndex()) const override;

    //! Results of the last query are still to come.
    bool searching() const { return m_batch_timer->isActive() || m_pending_inventories > 0; }

    void setSourceModel(QAbstractItemModel* source_model) override;

protected:
    bool filterAcceptsRow(int source_row, const QModelIndex& source_parent) const override;

private:
    void _search_again()
    {
        QMetaObject::invokeMethod(
            this,
            [this]
            {
                m_scores_changed = searching(); // starting again at once, a search would never end while scores come
                if (!m_scores_changed)
                    set_query(m_pending_query);
            },
            Qt::QueuedConnection);
    }
    bool filters_match(ProductsModelNode* node, const Query& query) const;
    int free_text_score(ProductsModelNode* node, const Query& query) const;
    void recompute_total_leaf_counts();
    void on_source_structure_changed();
    void on_source_rows_about_to_be_removed(const QModelIndex& parent, int first, int last);

    // Kicks off (or restarts) chunked background scoring of every leaf
    // against m_pending_query, BATCH_SIZE nodes per 0ms QTimer tick so the
    // UI thread never blocks for the whole corpus at once.
    void start_scoring();
    void process_score_batch();
    void search_inventory(InventoryMount* inventory);
    void add_inventory_result(InventoryMount* inventory, const InventorySearchResult& result);
    void add_signals(const ProductRef& product, const ProductSignals& scored);
    void finish_if_complete();
    // Atomically swaps the finished pending scoring results into the
    // committed state and reveals them with a single filter invalidation.
    void finish_scoring();
    void apply_cutoff_and_coverage(const QHash<ProductRef, double>& scores,
                                    const QSet<double>& distinct_scores, double max_score);
    void apply_merged_scores();
    void remerge_committed();
};
