#include "SciQLopPlots/Products/ProductsFlatFilterModel.hpp"
#include "SciQLopPlots/Products/InventoryMount.hpp"
#include "SciQLopPlots/Products/ProductsModel.hpp"
#include "SciQLopPlots/Products/SubsequenceMatcher.hpp"
#include <QDataStream>
#include <QDateTime>
#include <QIODevice>
#include <algorithm>
#include <cpp_utils/threading/parallel_chunks.hpp>
#include <magic_enum/magic_enum.hpp>
#include <span>
#include <vector>

ProductsFlatFilterModel::ProductsFlatFilterModel(ProductsModel* source, QObject* parent)
    : QAbstractListModel(parent), m_source(source)
{
    m_batch_timer = new QTimer(this);
    m_batch_timer->setInterval(0);
    m_batch_timer->setSingleShot(false);
    connect(m_batch_timer, &QTimer::timeout, this, &ProductsFlatFilterModel::process_batch);

    m_rebuild_timer = new QTimer(this);
    m_rebuild_timer->setInterval(0);
    m_rebuild_timer->setSingleShot(true);
    connect(m_rebuild_timer, &QTimer::timeout, this, &ProductsFlatFilterModel::rebuild);

    m_refresh_timer = new QTimer(this);
    m_refresh_timer->setInterval(0);
    m_refresh_timer->setSingleShot(true);
    connect(m_refresh_timer, &QTimer::timeout, this,
            [this]()
            {
                if (rowCount() > 0)
                    Q_EMIT dataChanged(index(0), index(rowCount() - 1), m_changed_roles);
                m_changed_roles.clear();
            });
    connect(m_source, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles)
            {
                for (int role : roles)
                    if (!m_changed_roles.contains(role))
                        m_changed_roles.append(role);
                if (!m_refresh_timer->isActive())
                    m_refresh_timer->start();
            });

    const auto schedule_rebuild = [this]() { m_rebuild_timer->start(); };
    connect(m_source, &QAbstractItemModel::rowsInserted, this, schedule_rebuild);
    connect(m_source, &QAbstractItemModel::rowsRemoved, this, schedule_rebuild);
    connect(m_source, &QAbstractItemModel::modelReset, this, schedule_rebuild);
    connect(m_source, &ProductsModel::inventory_changed, this, schedule_rebuild);

    // Removals can't wait for the coalesced rebuild: ProductsModel::_insert_node
    // deletes the replaced subtree right after endRemoveRows(), so anything we
    // still hold would dangle until the timer fires. Drop the pointers now (cheap,
    // no corpus walk) and let the timer do the expensive re-collection.
    const auto drop_now = [this]()
    {
        drop_results();
        m_rebuild_timer->start();
    };
    connect(m_source, &QAbstractItemModel::rowsAboutToBeRemoved, this, drop_now);
    connect(m_source, &QAbstractItemModel::modelAboutToBeReset, this, drop_now);
}

void ProductsFlatFilterModel::set_query(const Query& query)
{
    m_query = query;
    rebuild();
}

int ProductsFlatFilterModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
        return 0;
    return m_results.size();
}

QVariant ProductsFlatFilterModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_results.size())
        return {};

    const auto& product = m_results[index.row()].product;

    if (role == ProductsRelevanceScoreRole)
    {
        if (m_query.free_text_tokens.isEmpty() || m_max_score <= 0)
            return {};
        return qRound(m_results[index.row()].score * 100.0 / m_max_score);
    }

    switch (role)
    {
    case Qt::DisplayRole:
        // Same split as ProductsModel::data: the label is presentation, while
        // UserRole is the node's key. Collapsing them here made a product read
        // as its bare path leaf again the moment the user typed a query.
        return product.display_name();
    case Qt::UserRole:
        return product.name();
    case Qt::DecorationRole:
        return product.icon();
    case Qt::ToolTipRole:
        return product.tooltip();
    default:
        return {};
    }
}

Qt::ItemFlags ProductsFlatFilterModel::flags(const QModelIndex& index) const
{
    auto f = QAbstractListModel::flags(index);
    if (index.isValid())
        f |= Qt::ItemIsDragEnabled;
    return f;
}

QMimeData* ProductsFlatFilterModel::mimeData(const QModelIndexList& indexes) const
{
    auto* mime = new QMimeData();
    QByteArray encodedData;
    QDataStream stream(&encodedData, QIODevice::WriteOnly);
    QStringList textParts;
    for (const auto& index : indexes)
    {
        if (!index.isValid() || index.row() >= m_results.size())
            continue;
        auto p = m_results[index.row()].product.path();
        stream << p;
        textParts.append(p.join("//"));
    }
    mime->setData(ProductsModel::mime_type(), encodedData);
    mime->setText(textParts.join("\n"));
    return mime;
}

QStringList ProductsFlatFilterModel::mimeTypes() const
{
    return { ProductsModel::mime_type() };
}

Qt::DropActions ProductsFlatFilterModel::supportedDragActions() const
{
    return Qt::CopyAction;
}

void ProductsFlatFilterModel::drop_results()
{
    m_batch_timer->stop();
    ++m_batch_generation;

    beginResetModel();
    m_results.clear();
    m_max_score = 0;
    m_node_raw_signals.clear();
    m_signal_maxes.clear();
    endResetModel();

    m_pending_leaves.clear();
    m_pending_inventories = 0;
    m_pending_raw_signals.clear();
    m_pending_signal_maxes.clear();
    m_batch_cursor = 0;
}

void ProductsFlatFilterModel::rebuild()
{
    drop_results();
    m_rebuild_timer->stop();
    m_scores_changed = false;

    const auto products = SearchableProducts::in(m_source);
    for (auto* node : products.nodes)
        m_pending_leaves.append({ node, node->path().join(' '), node->raw_text() });
    if (!m_pending_leaves.isEmpty())
        m_batch_timer->start();
    m_pending_inventories = static_cast<int>(products.inventories.size());
    for (auto* inventory : products.inventories)
        search_inventory(inventory);
}

void ProductsFlatFilterModel::search_inventory(InventoryMount* inventory)
{
    inventory->search(m_query, m_score_signals.any_enabled(), this,
                      [this, inventory, generation = m_batch_generation](const InventorySearchResult& result)
                      {
                          if (generation == m_batch_generation)
                              add_inventory_result(inventory, result);
                      });
}

void ProductsFlatFilterModel::add_inventory_result(InventoryMount* inventory, const InventorySearchResult& result)
{
    QList<ScoredProduct> matches;
    for (const auto& hit : result.hits)
        add_signals(ProductRef(inventory, hit.product),
                    { static_cast<double>(hit.score), m_score_signals.scores_for(hit.path) }, matches);
    append_results(matches);
    --m_pending_inventories;
    finalize_if_complete();
}

QHash<QString, QString> ProductsFlatFilterModel::corpus_snapshot(bool with_inventories) const
{
    const auto products = SearchableProducts::in(m_source);
    QHash<QString, QString> snapshot;
    for (auto* node : products.nodes)
        snapshot.insert(node->path().join(' '), node->raw_text());
    if (!with_inventories)
        return snapshot;
    for (const auto* inventory : products.inventories)
        for (const auto& [path, text] : product_texts(inventory->inventory(), inventory->host()->path().join(' ')))
            snapshot.insert(path, text);
    return snapshot;
}

void ProductsFlatFilterModel::process_batch()
{
    int generation = m_batch_generation;
    int end = std::min(m_batch_cursor + BATCH_SIZE, static_cast<int>(m_pending_leaves.size()));

    // filters_match() is a cheap structured-field compare, not worth
    // dispatching to the pool -- only the expensive per-candidate DP text
    // scorer (free_text_score, O(text length) per query token) is
    // parallelized, across cpp_utils::threading::pool() (process-wide,
    // sized to hardware_concurrency).
    std::vector<LeafEntry*> candidates;
    candidates.reserve(end - m_batch_cursor);
    for (int i = m_batch_cursor; i < end; ++i)
    {
        auto& leaf = m_pending_leaves[i];
        if (filters_match(leaf.node))
            candidates.push_back(&leaf);
    }

    std::vector<int> fuzzy_scores(candidates.size());
    cpp_utils::threading::parallel_chunks_transform(
        candidates, fuzzy_scores.data(), /*min_chunk_size=*/0,
        [this](std::span<LeafEntry* const> chunk, int* out)
        {
            for (auto* leaf : chunk)
                *out++ = free_text_score(leaf->path_text, leaf->meta_text);
        });

    QList<ScoredProduct> batch_results;
    for (std::size_t idx = 0; idx < candidates.size(); ++idx)
    {
        if (m_batch_generation != generation)
            return;

        auto* leaf = candidates[idx];
        add_signals(leaf->node,
                    { static_cast<double>(fuzzy_scores[idx]), m_score_signals.scores_for(leaf->path_text) },
                    batch_results);
    }
    append_results(batch_results);

    m_batch_cursor = end;

    if (m_batch_cursor >= m_pending_leaves.size())
    {
        m_batch_timer->stop();
        finalize_if_complete();
    }
}

void ProductsFlatFilterModel::add_signals(const ProductRef& product, const ProductSignals& scored,
                                          QList<ScoredProduct>& matches)
{
    if (scored.fuzzy <= 0 && scored.external.isEmpty())
        return;
    const auto by_name = scored.by_name();
    m_pending_raw_signals.insert(product, scored);
    for (const auto& [name, score] : by_name.asKeyValueRange())
        m_pending_signal_maxes[name] = std::max(m_pending_signal_maxes.value(name, 0.0), score);

    // Provisional merge using the running max-so-far, so results keep
    // streaming in progressively during the scan (as today) -- raw
    // scores >0 always normalize to >0 regardless of which max is
    // used, so a leaf shown here never has to be retracted, only
    // re-ranked, once finalize_batch() recomputes with the true maxes.
    const auto merged
        = merge_scores(by_name, m_merge_strategy, m_signal_weights, m_pending_signal_maxes, m_override_signal);
    if (merged && *merged > 0.0)
    {
        matches.append({ product, *merged });
        m_max_score = std::max(m_max_score, *merged);
    }
}

void ProductsFlatFilterModel::append_results(const QList<ScoredProduct>& matches)
{
    if (matches.isEmpty())
        return;
    const int first = m_results.size();
    beginInsertRows(QModelIndex(), first, first + matches.size() - 1);
    m_results.append(matches);
    endInsertRows();
}

void ProductsFlatFilterModel::finalize_if_complete()
{
    if (m_batch_timer->isActive() || m_pending_inventories > 0)
        return;
    finalize_batch();
    if (m_scores_changed)
        rebuild();
}

void ProductsFlatFilterModel::finalize_batch()
{
    m_batch_timer->stop();

    m_node_raw_signals = m_pending_raw_signals;
    m_signal_maxes = m_pending_signal_maxes;
    m_pending_raw_signals.clear();
    m_pending_signal_maxes.clear();

    m_max_score = 0;
    for (auto& scored : m_results)
    {
        auto merged = merge_scores(m_node_raw_signals.value(scored.product).by_name(), m_merge_strategy,
                                    m_signal_weights, m_signal_maxes, m_override_signal);
        scored.score = merged.value_or(0.0);
        m_max_score = std::max(m_max_score, scored.score);
    }

    sort_and_remap_results();
}

// Re-runs merge_scores() over every leaf that has ever passed
// filters_match() for the current query (m_node_raw_signals is a superset
// of m_results: it includes leaves whose merged score is currently 0), using
// the current strategy/weights/override -- no re-scoring of free text
// needed. Unlike finalize_batch(), the row *set* can genuinely change here
// (e.g. switching to Override can shrink or grow which leaves match), so
// this uses a full model reset rather than the persistent-index-preserving
// sort finalize_batch() uses for its narrower "same rows, new order" case.
void ProductsFlatFilterModel::remerge_committed()
{
    if (m_node_raw_signals.isEmpty())
        return;

    beginResetModel();
    m_results.clear();
    m_max_score = 0;
    for (auto it = m_node_raw_signals.constBegin(); it != m_node_raw_signals.constEnd(); ++it)
    {
        auto merged = merge_scores(it.value().by_name(), m_merge_strategy, m_signal_weights, m_signal_maxes,
                                    m_override_signal);
        if (merged && *merged > 0.0)
        {
            m_results.append({ it.key(), *merged });
            m_max_score = std::max(m_max_score, *merged);
        }
    }
    std::sort(m_results.begin(), m_results.end(),
              [](const ScoredProduct& a, const ScoredProduct& b) { return a.score > b.score; });
    endResetModel();
}

void ProductsFlatFilterModel::sort_and_remap_results()
{
    // Sort by score descending — emit layoutChanged so views update order.
    // The layout-change contract requires remapping persistent indexes
    // (selections taken while batches streamed) or they silently retarget
    // to whatever lands on their old row after the sort.
    emit layoutAboutToBeChanged();
    const QModelIndexList old_indexes = persistentIndexList();
    QList<ProductRef> old_products;
    old_products.reserve(old_indexes.size());
    for (const auto& idx : old_indexes)
        old_products.append(m_results[idx.row()].product);

    std::sort(m_results.begin(), m_results.end(),
              [](const ScoredProduct& a, const ScoredProduct& b) { return a.score > b.score; });

    if (!old_indexes.isEmpty())
    {
        QHash<ProductRef, int> new_rows;
        new_rows.reserve(m_results.size());
        for (int row = 0; row < m_results.size(); ++row)
            new_rows.insert(m_results[row].product, row);
        QModelIndexList new_indexes;
        new_indexes.reserve(old_indexes.size());
        for (qsizetype i = 0; i < old_indexes.size(); ++i)
            new_indexes.append(
                index(new_rows.value(old_products[i], -1), old_indexes[i].column()));
        changePersistentIndexList(old_indexes, new_indexes);
    }
    emit layoutChanged();
}

bool ProductsFlatFilterModel::filters_match(ProductsModelNode* node) const
{
    for (const auto& filter : m_query.filters)
    {
        if (filter.field.compare("after", Qt::CaseInsensitive) == 0)
        {
            if (!filter.parsed_date.isValid())
                return false;
            auto stop_date = node->metadata("stop_date").toString();
            if (stop_date.isEmpty())
                return false;
            auto node_date = QDateTime::fromString(stop_date, Qt::ISODate);
            if (!node_date.isValid() || node_date < filter.parsed_date)
                return false;
            continue;
        }

        if (filter.field.compare("before", Qt::CaseInsensitive) == 0)
        {
            if (!filter.parsed_date.isValid())
                return false;
            auto start_date = node->metadata("start_date").toString();
            if (start_date.isEmpty())
                return false;
            auto node_date = QDateTime::fromString(start_date, Qt::ISODate);
            if (!node_date.isValid() || node_date > filter.parsed_date)
                return false;
            continue;
        }

        QString node_value;
        if (filter.field.compare("provider", Qt::CaseInsensitive) == 0)
            node_value = node->provider();
        else if (filter.field.compare("type", Qt::CaseInsensitive) == 0)
            node_value = QString::fromStdString(
                             std::string(magic_enum::enum_name(node->parameter_type())))
                             .toLower();
        else
            node_value = node->metadata(filter.field).toString();

        if (node_value.compare(filter.value, Qt::CaseInsensitive) != 0)
            return false;
    }
    return true;
}

int ProductsFlatFilterModel::free_text_score(const QString& path_text,
                                              const QString& meta_text) const
{
    if (m_query.free_text_tokens.isEmpty())
        return 1;

    int total = 0;
    for (const auto& token : m_query.free_text_tokens)
    {
        int s = std::max(subsequence_score(token, path_text), subsequence_score(token, meta_text));
        if (s == 0)
            return 0;
        total += s;
    }
    return total;
}
