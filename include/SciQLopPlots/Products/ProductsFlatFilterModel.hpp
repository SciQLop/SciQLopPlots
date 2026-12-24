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
#include <QAbstractListModel>
#include <QMimeData>
#include <QTimer>
#include <QVariant>

class ProductsModel;
class ProductsModelNode;
struct InventorySearchResult;

class ProductsFlatFilterModel : public QAbstractListModel
{
    Q_OBJECT
    ProductsModel* m_source;
    Query m_query;

    struct ScoredProduct
    {
        ProductRef product;
        double score;
    };
    QList<ScoredProduct> m_results;
    double m_max_score = 0;

    ScoreSignalRegistry m_score_signals;
    ScoreMergeStrategy m_merge_strategy = ScoreMergeStrategy::Max;
    QHash<QString, double> m_signal_weights;
    QString m_override_signal;

    // Per-leaf raw signal scores from the last completed text-scoring
    // pass, kept after settling so set_score_merge_strategy()/
    // set_signal_weight()/set_override_signal() can cheaply re-merge
    // without re-running the DP scorer over the whole corpus -- mirrors
    // ProductsTreeFilterModel's set_max_score_tiers cheap-rerank pattern.
    QHash<ProductRef, ProductSignals> m_node_raw_signals;
    QHash<QString, double> m_signal_maxes;

    struct LeafEntry
    {
        ProductsModelNode* node;
        QString path_text;
        QString meta_text;
    };
    QList<LeafEntry> m_pending_leaves;
    int m_pending_inventories = 0; // mounted inventories still being searched, in the background
    int m_batch_cursor = 0;
    int m_batch_generation = 0;
    QTimer* m_batch_timer;
    bool m_scores_changed = false; // since the search in progress began
    // Coalesces source-model change notifications: a bulk ingest fires
    // rowsInserted once per product, and rebuilding per notification is
    // O(products^2). One rebuild per event-loop turn instead.
    QTimer* m_rebuild_timer;
    // Same coalescing for source dataChanged (e.g. 100k icon changes): one
    // whole-range dataChanged per event-loop turn, not a row lookup per change.
    QTimer* m_refresh_timer;
    QList<int> m_changed_roles;

    // Scratch state accumulated across batches; committed into
    // m_node_raw_signals/m_signal_maxes only once the whole corpus has
    // been scanned (see finalize_batch()).
    QHash<ProductRef, ProductSignals> m_pending_raw_signals;
    QHash<QString, double> m_pending_signal_maxes;

    // Was 200 (2026-07-15, pre-parallelization): sized purely to keep each
    // synchronous UI-thread tick cheap. Now that process_batch() scores
    // each batch in parallel (2026-07-22), a bigger batch's WALL-CLOCK
    // cost barely grows with size, while each batch still pays a fixed
    // per-tick cost (QTimer dispatch, thread-pool wait, beginInsertRows/
    // endInsertRows) -- 200 meant paying that cost ~386 times for the real
    // 77k-entry corpus, measured to be the dominant remaining cost after
    // parallelization (a 10x size increase cut real total settle time from
    // ~3.06s to well under 1s in that measurement). 2000 keeps any single
    // batch's parallel work in the tens-of-ms range (no perceptible
    // stutter) while cutting the per-tick overhead payments ~10x.
    static constexpr int BATCH_SIZE = 2000;

public:
    ProductsFlatFilterModel(ProductsModel* source, QObject* parent = nullptr);

    void set_query(const Query& query);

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

    // Full unfiltered corpus, independent of the current query -- used by
    // SmartSearchController (Python) to (re)index a search method without
    // needing to walk ProductsModelNode itself.
    //! Without \a with_inventories, only the nodes given to ProductsModel::add_node: a few, against an inventory's
    //! hundred thousand, which ProductsModel::inventory_texts() reads from another thread.
    QHash<QString, QString> corpus_snapshot(bool with_inventories = true) const;

    //! Results of the last query are still to come.
    bool searching() const
    {
        return m_batch_timer->isActive() || m_rebuild_timer->isActive() || m_pending_inventories > 0;
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    QStringList mimeTypes() const override;
    Qt::DropActions supportedDragActions() const override;

private:
    void _search_again()
    {
        QMetaObject::invokeMethod(
            this,
            [this]
            {
                m_scores_changed = searching(); // starting again at once, a search would never end while scores come
                if (!m_scores_changed)
                    set_query(m_query);
            },
            Qt::QueuedConnection);
    }
    void rebuild();
    // Drops every node pointer held by the model. Must run synchronously
    // while the nodes are still alive (see the removal connections).
    void drop_results();
    void process_batch();
    void search_inventory(InventoryMount* inventory);
    void add_inventory_result(InventoryMount* inventory, const InventorySearchResult& result);
    // Keeps the signals and, when they make a match, adds it to matches.
    void add_signals(const ProductRef& product, const ProductSignals& scored, QList<ScoredProduct>& matches);
    void append_results(const QList<ScoredProduct>& matches);
    void finalize_if_complete();
    void finalize_batch();
    void remerge_committed();
    void sort_and_remap_results();
    bool filters_match(ProductsModelNode* node) const;
    // Scores path and metadata text separately and keeps the max per token
    // instead of concatenating them into one candidate string -- otherwise a
    // node with rich metadata (e.g. CDAWeb's verbose ISTP-style attributes)
    // gets its length penalty inflated by text that has nothing to do with
    // whether the path itself is a clean match.
    int free_text_score(const QString& path_text, const QString& meta_text) const;
};
