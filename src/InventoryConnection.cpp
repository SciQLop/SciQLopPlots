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
#include "SciQLopPlots/Products/InventoryConnection.hpp"
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>

namespace
{
//! The items of a JSON list, cut at its top-level commas.
QList<QByteArray> split_json_list(const QByteArray& json)
{
    QList<QByteArray> items;
    const QByteArray body = json.mid(1, json.size() - 2);
    int depth = 0;
    bool quoted = false;
    qsizetype start = 0;
    for (qsizetype i = 0; i < body.size(); ++i)
    {
        const char c = body[i];
        if (quoted)
        {
            if (c == '\\')
                ++i;
            else if (c == '"')
                quoted = false;
        }
        else if (c == '"')
            quoted = true;
        else if (c == '[' || c == '{')
            ++depth;
        else if (c == ']' || c == '}')
            --depth;
        else if (c == ',' && depth == 0)
        {
            items.append(body.mid(start, i - start).trimmed());
            start = i + 1;
        }
    }
    if (const auto last = body.mid(start).trimmed(); !last.isEmpty())
        items.append(last);
    return items;
}

//! A string, a number (the store writes NaN and Infinity as Python does) or a boolean; nothing for the rest.
std::optional<QVariant> json_scalar(const QByteArray& item)
{
    if (item.startsWith('"'))
        return QJsonDocument::fromJson('[' + item + ']').array().at(0).toString();
    if (item == "true" || item == "false")
        return item == "true";
    if (item == "NaN")
        return std::numeric_limits<double>::quiet_NaN();
    if (item == "Infinity" || item == "-Infinity")
        return item.startsWith('-') ? -HUGE_VAL : HUGE_VAL;
    bool ok = false;
    if (const auto integer = item.toLongLong(&ok); ok)
        return integer;
    if (const auto real = item.toDouble(&ok); ok)
        return real;
    return std::nullopt;
}

//! Python hands a list of strings to Qt as a QStringList: same here, so both kinds of nodes read alike.
std::optional<QVariant> flat_list(const QByteArray& json)
{
    QVariantList values;
    bool all_strings = true;
    for (const auto& item : split_json_list(json))
    {
        const auto value = json_scalar(item);
        if (!value)
            return std::nullopt;
        all_strings &= value->typeId() == QMetaType::QString;
        values.append(*value);
    }
    if (all_strings && !values.isEmpty())
        return QVariant(values).toStringList();
    return values;
}

std::optional<QVariant> to_variant(const InvDbValue& value)
{
    switch (value.kind)
    {
        case INV_STR:
            return QString::fromUtf8(value.text.ptr, static_cast<qsizetype>(value.text.len));
        case INV_INT:
            return static_cast<qlonglong>(value.int_value);
        case INV_FLOAT:
            return value.float_value;
        case INV_BOOL:
            return value.int_value != 0;
        case INV_LIST:
        case INV_TUPLE:
            return flat_list(QByteArray(value.text.ptr, static_cast<qsizetype>(value.text.len)));
        default:
            return std::nullopt;
    }
}
}

InventoryConnection::InventoryConnection(const InventoryDbApi* api, std::function<void()> changed)
        : InventoryReader(*api), m_changed(std::move(changed))
{
    if (m_api.abi_version != INVENTORY_DB_ABI_VERSION)
        throw std::invalid_argument("mount_inventory: this inventory's C interface has another version");
    if (m_api.connect(api, &m_connection) != INV_OK)
        throw std::runtime_error("mount_inventory: cannot connect to the inventory");
    const bool ready = _check(m_api.subscribe(m_connection, &InventoryConnection::_notify, this, &m_subscription))
        && _check(m_api.current_version(m_connection, &m_version)) && _check(m_api.pin(m_connection, m_version));
    if (!ready)
    {
        m_api.disconnect(m_connection);
        throw std::runtime_error("mount_inventory: cannot read the inventory");
    }
}

InventoryConnection::~InventoryConnection()
{
    m_api.disconnect(m_connection); // drops pins and subscriptions, and waits for a notification in progress
}

bool InventoryReader::_check(int32_t status) const
{
    if (status != INV_OK && status != INV_NOT_FOUND)
        qWarning() << "Products inventory: a call failed with status" << status;
    return status == INV_OK;
}

void InventoryConnection::_notify(void* self)
{
    static_cast<InventoryConnection*>(self)->m_changed();
}

InventoryReader InventoryConnection::latest() const
{
    return _at(INVENTORY_DB_CURRENT);
}

InventoryReader InventoryReader::_at(uint64_t version) const
{
    InventoryReader reader(m_api);
    reader.m_connection = m_connection; // not a copy: update() may be writing m_version
    reader.m_version = version;
    return reader;
}

void InventoryConnection::stop_notifications()
{
    _check(m_api.unsubscribe(m_connection, m_subscription)); // waits for a notification in progress
}

InventoryConnection::Changes InventoryConnection::update()
{
    struct Log
    {
        Changes changes;
        uint64_t version;
    } log { {}, m_version };
    const auto status = m_api.changes(
        m_connection, m_version,
        [](void* ctx, const InvDbChange* change)
        {
            auto* log = static_cast<Log*>(ctx);
            auto& hosts = change->kind == INV_CHANGE_DATA ? log->changes.content : log->changes.children;
            if (!hosts.contains(change->host))
                hosts.append(change->host);
            log->version = change->version;
        },
        &log);
    if (status == INV_RESET_NEEDED)
    {
        log.changes = { {}, {}, true };
        _check(m_api.current_version(m_connection, &log.version));
    }
    else if (!_check(status))
        return {};
    if (log.version == m_version)
        return log.changes;
    if (!_check(m_api.pin(m_connection, log.version)))
    {
        // Others kept changing it, and that version went out of reach: start from the latest.
        log.changes = { {}, {}, true };
        if (!_check(m_api.current_version(m_connection, &log.version))
            || !_check(m_api.pin(m_connection, log.version)))
            return {};
    }
    _check(m_api.unpin(m_connection, m_version));
    m_version = log.version;
    return log.changes;
}

QList<InventoryReader::NodeId> InventoryReader::children(NodeId node) const
{
    InvNodeInfo info {};
    if (!_check(m_api.node(m_connection, m_version, node, &info)) || info.child_count == 0)
        return {};
    QList<NodeId> ids(info.child_count);
    uint32_t count = 0;
    static_assert(sizeof(NodeId) == sizeof(uint64_t));
    if (!_check(m_api.children(m_connection, m_version, node, ids.data(), info.child_count, &count)))
        return {};
    ids.resize(count);
    return ids;
}

InventoryReader::NodeId InventoryReader::parent(NodeId node) const
{
    InvNodeInfo info {};
    if (!_check(m_api.node(m_connection, m_version, node, &info)) || info.parent == INVENTORY_DB_NO_NODE)
        return root;
    return info.parent;
}

QString InventoryReader::text(NodeId node, InvText which) const
{
    QString result;
    _check(m_api.text(
        m_connection, m_version, node, which, [](void* ctx, const char* text, size_t size)
        { *static_cast<QString*>(ctx) = QString::fromUtf8(text, static_cast<qsizetype>(size)); }, &result));
    return result;
}

QMap<QString, QVariant> InventoryReader::metadata(NodeId node) const
{
    QMap<QString, QVariant> result;
    _check(m_api.meta_all(
        m_connection, m_version, node,
        [](void* ctx, const char* key, size_t size, const InvDbValue* value)
        {
            if (const auto variant = to_variant(*value))
                static_cast<QMap<QString, QVariant>*>(ctx)->insert(
                    QString::fromUtf8(key, static_cast<qsizetype>(size)), *variant);
        },
        &result));
    return result;
}

QVariant InventoryReader::metadata(NodeId node, const QByteArray& key) const
{
    QVariant result;
    _check(m_api.meta(
        m_connection, m_version, node, key.constData(), static_cast<size_t>(key.size()),
        [](void* ctx, const char*, size_t, const InvDbValue* value)
        { *static_cast<QVariant*>(ctx) = to_variant(*value).value_or(QVariant {}); }, &result));
    return result;
}

void InventoryReader::collect_metadata_keys(NodeId node, QSet<QByteArray>& keys) const
{
    _check(m_api.meta_all(
        m_connection, m_version, node,
        [](void* ctx, const char* key, size_t size, const InvDbValue*)
        {
            auto& keys = *static_cast<QSet<QByteArray>*>(ctx);
            if (!keys.contains(QByteArray::fromRawData(key, static_cast<qsizetype>(size))))
                keys.insert(QByteArray(key, static_cast<qsizetype>(size)));
        },
        &keys));
}

QList<InventoryReader::Hit> InventoryReader::search(const QString& query) const
{
    QList<Hit> hits;
    const auto utf8 = query.toUtf8();
    _check(m_api.search(
        m_connection, m_version, utf8.constData(), static_cast<size_t>(utf8.size()),
        [](void* ctx, const uint64_t* nodes, const double* scores, uint32_t count)
        {
            auto& hits = *static_cast<QList<Hit>*>(ctx);
            hits.reserve(hits.size() + count);
            for (uint32_t i = 0; i < count; ++i)
                hits.append({ nodes[i], static_cast<int>(scores[i]) });
        },
        &hits));
    return hits;
}

QList<std::pair<InventoryReader::NodeId, double>> InventoryReader::word_scores(const QString& text) const
{
    QList<std::pair<NodeId, double>> scored;
    const auto utf8 = text.toUtf8();
    _check(m_api.bm25(
        m_connection, m_version, utf8.constData(), static_cast<size_t>(utf8.size()),
        [](void* ctx, const uint64_t* nodes, const double* scores, uint32_t count)
        {
            auto& scored = *static_cast<QList<std::pair<NodeId, double>>*>(ctx);
            scored.reserve(scored.size() + count);
            for (uint32_t i = 0; i < count; ++i)
                scored.append({ nodes[i], scores[i] });
        },
        &scored));
    return scored;
}
