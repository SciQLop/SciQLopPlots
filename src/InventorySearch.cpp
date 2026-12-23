/*------------------------------------------------------------------------------
-- This file is a part of the SciQLop Software
-- Copyright (C) 2026, Plasma Physics Laboratory - CNRS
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
#include "SciQLopPlots/Products/InventorySearch.hpp"
#include "SciQLopPlots/Products/InventoryRules.hpp"
#include "SciQLopPlots/Products/ProductsNode.hpp"
#include <QPromise>
#include <QThreadPool>
#include <algorithm>
#include <cpp_utils/threading/parallel_chunks.hpp>
#include <optional>
#include <span>

namespace
{
using NodeId = InventoryReader::NodeId;

bool is_field(const QueryFilter& filter, const char* name)
{
    return filter.field.compare(QLatin1String(name), Qt::CaseInsensitive) == 0;
}

bool is_computed(const QueryFilter& filter)
{
    return is_field(filter, "type") || inventory_rules::computed_fields().contains(filter.field);
}

QString quoted_if_needed(const QString& text)
{
    const bool plain = std::none_of(text.begin(), text.end(), [](QChar c) { return c.isSpace() || c == ':'; });
    return plain ? text : '"' + text + '"';
}

//! \a query as it could have been typed, without the filters answered here.
QString query_text(const Query& query, bool with_free_text)
{
    QStringList words;
    if (with_free_text)
        for (const auto& token : query.free_text_tokens)
            words.append(quoted_if_needed(token));
    for (const auto& filter : query.filters)
        if (!is_computed(filter))
            words.append(filter.field + ':' + quoted_if_needed(filter.value));
    return words.join(' ');
}

bool computed_filters_match(const InventoryReader& inventory, NodeId product, const QList<QueryFilter>& filters)
{
    const auto value = [&](const QueryFilter& filter)
    { return inventory_rules::field_value(inventory, product, is_field(filter, "type") ? "type" : filter.field); };
    return std::all_of(filters.begin(), filters.end(), [&](const QueryFilter& filter)
                       { return value(filter).compare(filter.value, Qt::CaseInsensitive) == 0; });
}

const QString& folder_path(const InventoryReader& inventory, NodeId folder, QHash<NodeId, QString>& known)
{
    if (const auto it = known.constFind(folder); it != known.constEnd())
        return *it;
    const auto above = folder_path(inventory, inventory.parent(folder), known);
    return *known.insert(folder, above + ' ' + inventory_rules::shown_name(inventory, folder));
}
}

InventoryProducts::InventoryProducts(const InventoryReader& inventory)
{
    inventory_rules::for_each_product(inventory, InventoryReader::root,
                                      [this](NodeId product, NodeId folder)
                                      {
                                          products.append(product);
                                          folders.insert(product, folder);
                                          ++totals[folder];
                                      });
    const auto direct = totals;
    for (const auto& [folder, count] : direct.asKeyValueRange())
        for (auto above = folder; above != InventoryReader::root;)
        {
            above = inventory.parent(above);
            totals[above] += count;
        }
}

struct InventorySearch::Cache
{
    std::shared_ptr<const InventoryProducts> inventory;
    QString text_query;
    QHash<NodeId, int> text_scores;

    const InventoryProducts& products(const InventoryReader& reader)
    {
        if (!inventory)
            inventory = std::make_shared<InventoryProducts>(reader);
        return *inventory;
    }

    //! Of the last query: the tree and the list ask for the same one.
    const QHash<NodeId, int>& scores(const InventoryReader& reader, const QString& query)
    {
        if (text_query != query)
        {
            text_scores.clear();
            for (const auto& hit : reader.search(query))
                text_scores.insert(hit.node, hit.score);
            text_query = query;
        }
        return text_scores;
    }
};

InventorySearch::InventorySearch(std::shared_ptr<const InventoryConnection> connection, QObject* parent)
        : QObject(parent), m_connection(std::move(connection)), m_cache(std::make_shared<Cache>())
{
    connect(&m_running, &QFutureWatcherBase::finished, this,
            [this]
            {
                m_busy = false;
                const auto done = m_running.result();
                if (m_receiver)
                    done();
                _start_next();
            });
}

void InventorySearch::invalidate()
{
    m_cache = std::make_shared<Cache>();
}

void InventorySearch::_submit(QObject* receiver, Work work)
{
    m_waiting.removeIf([receiver](const Task& task) { return !task.receiver || task.receiver == receiver; });
    m_waiting.append({ receiver, std::move(work) });
    _start_next();
}

void InventorySearch::_start_next()
{
    if (m_waiting.isEmpty() || m_busy)
        return;
    m_busy = true;
    const auto task = m_waiting.takeFirst();
    m_receiver = task.receiver;
    // The task owns all it reads: the inventory may be unmounted meanwhile.
    auto promise = std::make_shared<QPromise<Done>>();
    promise->start();
    m_running.setFuture(promise->future());
    QThreadPool::globalInstance()->start(
        [promise, work = task.work, connection = m_connection, cache = m_cache]
        {
            promise->addResult(work(connection->latest(), *cache));
            promise->finish();
        });
}

void InventorySearch::search(const InventorySearchRequest& request, QObject* receiver,
                             std::function<void(const InventorySearchResult&)> done)
{
    _submit(receiver,
            [request, done = std::move(done)](const InventoryReader& reader, Cache& cache) -> Done
            {
                InventorySearchResult result;
                const auto& inventory = cache.products(reader);
                result.inventory = cache.inventory;
                const auto& query = request.query;
                const auto text = query_text(query, true);
                const auto filters = query_text(query, false);
                const bool has_text = !query.free_text_tokens.isEmpty();
                QList<QueryFilter> computed;
                std::copy_if(query.filters.begin(), query.filters.end(), std::back_inserter(computed), is_computed);

                const auto& scores = text.isEmpty() ? QHash<NodeId, int> {} : cache.scores(reader, text);
                QSet<NodeId> candidates;
                if (request.every_candidate && has_text && !filters.isEmpty())
                    for (const auto& hit : reader.search(filters))
                        candidates.insert(hit.node);
                const auto score = [&](NodeId product) -> std::optional<int>
                {
                    if (text.isEmpty())
                        return 1;
                    if (const auto it = scores.constFind(product); it != scores.constEnd())
                        return *it;
                    if (request.every_candidate && has_text && (filters.isEmpty() || candidates.contains(product)))
                        return 0;
                    return std::nullopt;
                };

                QHash<NodeId, QString> paths { { InventoryReader::root, request.path } };
                for (const auto product : inventory.products)
                {
                    const auto found = score(product);
                    if (!found || (!computed.isEmpty() && !computed_filters_match(reader, product, computed)))
                        continue;
                    const auto folder = inventory.folders.value(product);
                    result.hits.append({ product, folder, *found,
                                         request.every_candidate
                                             ? folder_path(reader, folder, paths) + ' '
                                                 + inventory_rules::shown_name(reader, product)
                                             : QString {} });
                }
                return [result, done] { done(result); };
            });
}

void InventorySearch::list_fields(
    QObject* receiver, std::function<void(const QSet<QString>&, std::shared_ptr<const InventoryProducts>)> done)
{
    _submit(receiver,
            [done = std::move(done)](const InventoryReader& reader, Cache& cache) -> Done
            {
                QSet<QByteArray> keys;
                for (const auto product : cache.products(reader).products)
                    reader.collect_metadata_keys(product, keys);
                const auto& computed = inventory_rules::computed_fields();
                QSet<QString> fields(computed.begin(), computed.end());
                for (const auto& key : std::as_const(keys))
                    if (!key.startsWith('_'))
                        fields.insert(QString::fromUtf8(key));
                return [fields, inventory = cache.inventory, done] { done(fields, inventory); };
            });
}

QStringList distinct_values(const InventoryReader& inventory, const InventoryProducts& products, const QString& field)
{
    QStringList values;
    QSet<QString> known;
    for (const auto product : products.products)
    {
        const auto value = inventory_rules::field_value(inventory, product, field);
        if (!value.isEmpty() && !known.contains(value))
        {
            known.insert(value);
            values.append(value);
        }
    }
    return values;
}

QList<std::pair<QString, QString>> product_texts(const InventoryReader& inventory, const QString& path)
{
    const InventoryProducts all(inventory);
    QHash<NodeId, QString> paths { { InventoryReader::root, path } };
    for (const auto folder : all.folders)
        folder_path(inventory, folder, paths);
    QList<std::pair<QString, QString>> texts(all.products.size());
    cpp_utils::threading::parallel_chunks_transform(
        all.products, texts.data(), /*min_chunk_size=*/0,
        [&](std::span<const NodeId> products, std::pair<QString, QString>* text)
        {
            for (const auto product : products)
            {
                const auto name = inventory_rules::shown_name(inventory, product);
                const auto metadata = inventory_rules::product_content(inventory, product).metadata;
                *text++ = { paths.value(all.folders.value(product)) + ' ' + name,
                            describe_product(name, metadata).raw_text };
            }
        });
    return texts;
}

QHash<QString, double> product_word_scores(const InventoryReader& inventory, const QString& path, const QString& text)
{
    QHash<NodeId, QString> paths { { InventoryReader::root, path } };
    QHash<QString, double> scores;
    for (const auto& [product, score] : inventory.word_scores(text))
        scores.insert(folder_path(inventory, inventory.parent(product), paths) + ' '
                          + inventory_rules::shown_name(inventory, product),
                      score);
    return scores;
}
