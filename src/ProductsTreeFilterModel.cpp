#include "SciQLopPlots/Products/ProductsTreeFilterModel.hpp"
#include "SciQLopPlots/Products/InventoryMount.hpp"
#include "SciQLopPlots/Products/ProductsModel.hpp"
#include "SciQLopPlots/Products/SubsequenceMatcher.hpp"
#include <QDateTime>
#include <QTimer>
#include <algorithm>
#include <cpp_utils/threading/parallel_chunks.hpp>
#include <magic_enum/magic_enum.hpp>
#include <span>
#include <utility>
#include <vector>

ProductsTreeFilterModel::ProductsTreeFilterModel(QObject* parent)
    : QSortFilterProxyModel(parent)
{
    // Not setRecursiveFilteringEnabled(): it walks every row below each folder, which would create all the nodes of
    // a mounted inventory. m_coverage already knows which folders hold a match.
    setDynamicSortFilter(true);
    setFilterCaseSensitivity(Qt::CaseInsensitive);

    m_batch_timer = new QTimer(this);
    m_batch_timer->setInterval(0);
    m_batch_timer->setSingleShot(false);
    connect(m_batch_timer, &QTimer::timeout, this, &ProductsTreeFilterModel::process_score_batch);
}

void ProductsTreeFilterModel::set_query(const Query& query)
{
    m_pending_query = query;
    start_scoring();
}

void ProductsTreeFilterModel::set_max_score_tiers(int max_tiers)
{
    max_tiers = std::max(1, max_tiers);
    if (max_tiers == m_max_score_tiers)
        return;

    m_max_score_tiers = max_tiers;

    // Only the tier *selection* changes -- every leaf's score is already
    // cached in m_node_scores from the last committed query, so this is a
    // cheap re-rank over the (small) set of distinct scores, not a new
    // full-corpus text-scoring pass. Safe to stay synchronous.
    beginFilterChange();
    apply_cutoff_and_coverage(m_node_scores, m_distinct_scores, m_max_score);
    endFilterChange();
}

void ProductsTreeFilterModel::setSourceModel(QAbstractItemModel* source_model)
{
    if (auto* old = sourceModel())
        disconnect(old, nullptr, this, nullptr);

    QSortFilterProxyModel::setSourceModel(source_model);

    if (source_model)
    {
        connect(source_model, &QAbstractItemModel::rowsInserted, this,
                &ProductsTreeFilterModel::on_source_structure_changed);
        connect(source_model, &QAbstractItemModel::rowsRemoved, this,
                &ProductsTreeFilterModel::on_source_structure_changed);
        connect(source_model, &QAbstractItemModel::modelReset, this,
                &ProductsTreeFilterModel::on_source_structure_changed);
        if (auto* products = qobject_cast<ProductsModel*>(source_model))
            connect(products, &ProductsModel::inventory_changed, this,
                    &ProductsTreeFilterModel::on_source_structure_changed);
        connect(source_model, &QAbstractItemModel::rowsAboutToBeRemoved, this,
                &ProductsTreeFilterModel::on_source_rows_about_to_be_removed);
    }
    on_source_structure_changed();
}

void ProductsTreeFilterModel::on_source_structure_changed()
{
    // Coverage is counted again with the new scores: until then, folders go on showing what they showed.
    m_structure_changed = true;
    start_scoring();
}

void ProductsTreeFilterModel::on_source_rows_about_to_be_removed(const QModelIndex& parent,
                                                                 int first, int last)
{
    // ProductsModel::_insert_node deletes replaced subtrees right after
    // rowsRemoved, while start_scoring() only clears the *pending* hashes —
    // the committed score state would keep keying on freed nodes until the
    // next finish_scoring(), and remerge_committed()/set_max_score_tiers()
    // walk those keys' parent chains. Purge the removed subtree's pointers
    // up front so no committed hash can dangle.
    auto* source = sourceModel();
    if (!source)
        return;
    for (int row = first; row <= last; ++row)
    {
        auto* node = static_cast<ProductsModelNode*>(source->index(row, 0, parent).internalPointer());
        if (!node)
            continue;
        SearchableProducts removed;
        removed.add(node);
        for (auto* leaf : std::as_const(removed.nodes))
        {
            m_node_scores.remove(leaf);
            m_node_raw_signals.remove(leaf);
        }
        for (const auto* inventory : std::as_const(removed.inventories))
        {
            m_node_scores.removeIf([&](const auto& item) { return item.key().is_of(inventory); });
            m_node_raw_signals.removeIf([&](const auto& item) { return item.key().is_of(inventory); });
        }
    }
}

void ProductsTreeFilterModel::recompute_total_leaf_counts()
{
    m_coverage.clear();
    for (auto* node : SearchableProducts::in(sourceModel()).nodes)
        for (auto* ancestor = node->parent_node(); ancestor != nullptr;
             ancestor = ancestor->parent_node())
            m_coverage[ancestor].total += 1;
}

// Scoring is chunked across 0ms QTimer ticks (see start_scoring/
// process_score_batch below) instead of walking the whole corpus
// synchronously here, then swapped into the committed state in one shot by
// finish_scoring() -- see the m_query/m_pending_query split in the header
// for why filterAcceptsRow() and data() never need to know a scoring pass
// is in flight.
bool ProductsTreeFilterModel::filterAcceptsRow(int source_row,
                                                const QModelIndex& source_parent) const
{
    if (m_query.free_text_tokens.isEmpty() && m_query.filters.isEmpty())
        return true;

    auto index = sourceModel()->index(source_row, 0, source_parent);
    auto* node = static_cast<ProductsModelNode*>(index.internalPointer());
    if (!node)
        return false;

    // Only PARAMETER leaves can independently satisfy a query — folders and
    // any other non-leaf node stay visible exclusively when a descendant
    // leaf matches, never because their own (often short, cheap-to-match)
    // path text happens to score well. Mirrors ProductsFlatFilterModel,
    // which never considers non-PARAMETER nodes as candidates in the first
    // place.
    if (node->node_type() != ProductsModelNodeType::PARAMETER)
        return m_coverage.value(node).matched > 0;

    auto it = m_node_scores.constFind(node);
    return it != m_node_scores.constEnd() && it.value() >= m_score_cutoff;
}

QVariant ProductsTreeFilterModel::data(const QModelIndex& index, int role) const
{
    if (role == ProductsRelevanceScoreRole)
    {
        auto* node = static_cast<ProductsModelNode*>(mapToSource(index).internalPointer());
        if (!node || node->node_type() != ProductsModelNodeType::PARAMETER)
            return {};
        if (m_query.free_text_tokens.isEmpty() || m_max_score <= 0)
            return {};
        auto it = m_node_scores.constFind(node);
        if (it == m_node_scores.constEnd() || it.value() <= 0)
            return {};
        return qRound(it.value() * 100.0 / m_max_score);
    }
    if (role == ProductsCoverageRole)
    {
        if (m_query.free_text_tokens.isEmpty())
            return {};
        auto* node = static_cast<ProductsModelNode*>(mapToSource(index).internalPointer());
        if (!node || node->node_type() == ProductsModelNodeType::PARAMETER)
            return {};
        const auto [matched, own_total] = m_coverage.value(node);
        const int total = own_total + m_inventory_totals.value(node);
        if (total == 0)
            return {};
        return QString("%1/%2 (%3%)")
            .arg(matched).arg(total).arg(qRound(matched * 100.0 / total));
    }
    return QSortFilterProxyModel::data(index, role);
}

bool ProductsTreeFilterModel::hasChildren(const QModelIndex& parent) const
{
    // A folder shows when something below it does.
    return parent.isValid() ? sourceModel() != nullptr && sourceModel()->hasChildren(mapToSource(parent))
                            : QSortFilterProxyModel::hasChildren(parent);
}

void ProductsTreeFilterModel::start_scoring()
{
    m_batch_timer->stop();
    ++m_batch_generation;
    m_scores_changed = false;

    m_pending_raw_signals.clear();
    m_pending_signal_maxes.clear();
    m_pending_inventory_totals.clear();

    const auto products = SearchableProducts::in(sourceModel());
    m_pending_leaves = products.nodes;
    m_batch_cursor = 0;
    if (!m_pending_leaves.isEmpty())
        m_batch_timer->start();

    // Without a query every row shows: nothing to ask.
    const bool has_query = !m_pending_query.free_text_tokens.isEmpty() || !m_pending_query.filters.isEmpty();
    m_pending_inventories = has_query ? static_cast<int>(products.inventories.size()) : 0;
    if (has_query)
        for (auto* inventory : products.inventories)
            search_inventory(inventory);
    finish_if_complete();
}

void ProductsTreeFilterModel::search_inventory(InventoryMount* inventory)
{
    inventory->search(m_pending_query, m_score_signals.any_enabled(), this,
                      [this, inventory, generation = m_batch_generation](const InventorySearchResult& result)
                      {
                          if (generation == m_batch_generation)
                              add_inventory_result(inventory, result);
                      });
}

void ProductsTreeFilterModel::add_inventory_result(InventoryMount* inventory, const InventorySearchResult& result)
{
    for (const auto& hit : result.hits)
        add_signals(ProductRef(inventory, hit.product),
                    { static_cast<double>(hit.score), m_score_signals.scores_for(hit.path) });
    const auto& totals = result.inventory->totals;
    for (const auto& [folder, total] : totals.asKeyValueRange())
        m_pending_inventory_totals[ProductRef(inventory, folder)] += total;
    for (auto above = ProductRef(inventory->host()).parent(); !above.is_null(); above = above.parent())
        m_pending_inventory_totals[above] += totals.value(InventoryReader::root);
    --m_pending_inventories;
    finish_if_complete();
}

void ProductsTreeFilterModel::add_signals(const ProductRef& product, const ProductSignals& scored)
{
    if (scored.fuzzy <= 0 && scored.external.isEmpty())
        return;
    m_pending_raw_signals.insert(product, scored);
    for (const auto& [name, score] : scored.by_name().asKeyValueRange())
        m_pending_signal_maxes[name] = std::max(m_pending_signal_maxes.value(name, 0.0), score);
}

void ProductsTreeFilterModel::finish_if_complete()
{
    if (searching())
        return;
    finish_scoring();
    if (m_scores_changed)
        start_scoring();
}

// Runs on the UI thread, but bounded to BATCH_SIZE leaves per tick so the
// event loop always gets to breathe (repaint, handle input) between
// batches — this is the actual fix for the freeze: the old code did this
// same DP scoring work but for the *entire* corpus, *synchronously*, up to
// three times per query change (see git history on this file).
void ProductsTreeFilterModel::process_score_batch()
{
    int generation = m_batch_generation;
    int end = std::min(m_batch_cursor + BATCH_SIZE, static_cast<int>(m_pending_leaves.size()));

    // filters_match() is a cheap structured-field compare, not worth
    // dispatching to the pool -- only the expensive per-candidate DP text
    // scorer (free_text_score, O(text length) per query token) is
    // parallelized, across cpp_utils::threading::pool() (process-wide,
    // sized to hardware_concurrency). Safe to call pool().wait() here: the
    // calling (UI) thread blocks until every worker finishes, so nothing
    // can mutate m_pending_query concurrently with these reads.
    std::vector<ProductsModelNode*> candidates;
    candidates.reserve(end - m_batch_cursor);
    for (int i = m_batch_cursor; i < end; ++i)
    {
        auto* node = m_pending_leaves[i];
        if (filters_match(node, m_pending_query))
            candidates.push_back(node);
    }

    const bool has_external = m_score_signals.any_enabled();
    std::vector<int> fuzzy_scores(candidates.size());
    cpp_utils::threading::parallel_chunks_transform(
        candidates, fuzzy_scores.data(), /*min_chunk_size=*/0,
        [this](std::span<ProductsModelNode* const> chunk, int* out)
        {
            for (auto* node : chunk)
                *out++ = free_text_score(node, m_pending_query);
        });

    for (std::size_t idx = 0; idx < candidates.size(); ++idx)
    {
        if (m_batch_generation != generation)
            return;

        auto* node = candidates[idx];
        add_signals(node, { static_cast<double>(fuzzy_scores[idx]),
                            has_external ? m_score_signals.scores_for(node->path().join(' '))
                                         : QHash<QString, double> {} });
    }

    m_batch_cursor = end;

    if (m_batch_cursor >= m_pending_leaves.size())
    {
        m_batch_timer->stop();
        finish_if_complete();
    }
}

void ProductsTreeFilterModel::finish_scoring()
{
    beginFilterChange();
    if (std::exchange(m_structure_changed, false))
        recompute_total_leaf_counts();
    m_query = m_pending_query;
    m_node_raw_signals = m_pending_raw_signals;
    m_signal_maxes = m_pending_signal_maxes;
    m_inventory_totals = m_pending_inventory_totals;
    apply_merged_scores();
    endFilterChange();
}

// Re-runs merge_scores() over every already-scored leaf's cached raw
// signals, then re-applies the tier cutoff -- no re-scoring of free text
// needed, so this stays synchronous even for a large corpus (same
// rationale as set_max_score_tiers()).
void ProductsTreeFilterModel::remerge_committed()
{
    if (m_node_raw_signals.isEmpty())
        return;
    beginFilterChange();
    apply_merged_scores();
    endFilterChange();
}

void ProductsTreeFilterModel::apply_merged_scores()
{
    QHash<ProductRef, double> merged_scores;
    QSet<double> distinct_scores;
    double max_score = 0;
    for (auto it = m_node_raw_signals.constBegin(); it != m_node_raw_signals.constEnd(); ++it)
    {
        auto merged = merge_scores(it.value().by_name(), m_merge_strategy, m_signal_weights, m_signal_maxes,
                                    m_override_signal);
        if (merged && *merged > 0.0)
        {
            merged_scores.insert(it.key(), *merged);
            distinct_scores.insert(*merged);
            max_score = std::max(max_score, *merged);
        }
    }
    apply_cutoff_and_coverage(merged_scores, distinct_scores, max_score);
}

// Raw free-text scores are a small, coarse, query/corpus-dependent scale
// (see free_text_score's length-penalty normalization) — there's no
// absolute value that means "good enough" across different queries. So
// instead of thresholding on score directly, we rank the distinct score
// values found for the current query and keep only the top
// m_max_score_tiers of them.
void ProductsTreeFilterModel::apply_cutoff_and_coverage(
    const QHash<ProductRef, double>& scores, const QSet<double>& distinct_scores,
    double max_score)
{
    m_node_scores = scores;
    m_distinct_scores = distinct_scores;
    m_max_score = max_score;
    m_score_cutoff = 0;

    for (auto it = m_coverage.begin(); it != m_coverage.end(); ++it)
        it.value().matched = 0;

    if (distinct_scores.isEmpty())
        return;

    QList<double> sorted_scores = distinct_scores.values();
    std::sort(sorted_scores.begin(), sorted_scores.end(), std::greater<double>());
    int tier_index = std::min(m_max_score_tiers, static_cast<int>(sorted_scores.size())) - 1;
    m_score_cutoff = sorted_scores[tier_index];

    QHash<ProductRef, int> matched_in;
    for (auto it = scores.constBegin(); it != scores.constEnd(); ++it)
        if (it.value() >= m_score_cutoff)
            ++matched_in[it.key().parent()];
    for (const auto& [folder, matched] : matched_in.asKeyValueRange())
        for (auto above = folder; !above.is_null(); above = above.parent())
            m_coverage[above].matched += matched;
}

bool ProductsTreeFilterModel::filters_match(ProductsModelNode* node, const Query& query) const
{
    for (const auto& filter : query.filters)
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

// Path and metadata are scored separately and the max is kept per token,
// instead of concatenating them into one candidate string -- otherwise a
// node with rich metadata (e.g. CDAWeb's verbose ISTP-style attributes)
// gets its length penalty inflated by text that has nothing to do with
// whether the path itself is a clean match.
int ProductsTreeFilterModel::free_text_score(ProductsModelNode* node, const Query& query) const
{
    if (query.free_text_tokens.isEmpty())
        return 1;

    QString path_text = node->path().join(' ');
    const QString& meta_text = node->raw_text();
    int total = 0;
    for (const auto& token : query.free_text_tokens)
    {
        int s = std::max(subsequence_score(token, path_text), subsequence_score(token, meta_text));
        if (s == 0)
            return 0;
        total += s;
    }
    return total;
}
