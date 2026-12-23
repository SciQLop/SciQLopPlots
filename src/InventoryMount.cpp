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
#include "SciQLopPlots/Products/InventoryMount.hpp"
#include "SciQLopPlots/Products/ProductsModel.hpp"
#include <QSet>
#include <QThread>

InventoryMount::InventoryMount(ProductsModel* model, ProductsModelNode* host, const InventoryDbApi* api,
                               const QString& provider, const QMap<QString, QVariant>& archives)
        : QObject(model)
        , m_model(model)
        , m_host(host)
        , m_provider(provider)
        , m_archives(archives)
        , m_inventory(std::make_shared<InventoryConnection>(api, [this] { _queue_sync(); }))
        , m_search(new InventorySearch(m_inventory, this))
{
    host->m_mount = this;
    host->m_inventory_id = InventoryConnection::root;
    _reconcile(host);
}

InventoryMount::~InventoryMount()
{
    if (m_inventory)
        m_inventory->stop_notifications();
    for (auto* node : std::as_const(m_nodes))
        node->m_mount = nullptr;
    if (m_host)
        m_host->m_mount = nullptr;
}

void InventoryMount::_queue_sync()
{
    if (!m_sync_queued.exchange(true))
        QMetaObject::invokeMethod(this, [this] { apply_changes(); }, Qt::QueuedConnection);
}

void InventoryMount::apply_changes()
{
    if (m_syncing || QThread::currentThread() != thread())
        return;
    m_syncing = true;
    while (m_sync_queued.exchange(false))
        _sync();
    m_syncing = false;
}

// The nodes are compared with the latest version, once for any number of changes, instead of replaying each change:
// positions in the log count hidden nodes too.
void InventoryMount::_sync()
{
    if (!m_inventory || !m_host)
        return;
    InventoryConnection::Changes changes;
    {
        const QMutexLocker lock(&content_mutex);
        changes = m_inventory->update();
        for (const auto id : changes.content)
            if (auto* node = m_nodes.value(id))
                node->m_content_loaded = false;
    }
    m_search->invalidate();
    if (changes.everything)
        _reconcile_loaded_nodes(m_host);
    for (const auto id : changes.children)
    {
        if (auto* node = _find(id); node && node->m_children_loaded)
            _reconcile(node);
        _sync_visibility_above(id);
    }
    for (const auto id : changes.content)
        if (auto* node = m_nodes.value(id))
            m_model->node_data_changed(node, {});
    Q_EMIT m_model->inventory_changed();
}

void InventoryMount::search(const Query& query, bool every_candidate, QObject* receiver,
                            std::function<void(const InventorySearchResult&)> done)
{
    m_search->search({ query, m_host->path().join(' '), m_provider, every_candidate }, receiver, std::move(done));
}

void InventoryMount::list_fields(
    QObject* receiver, std::function<void(const QSet<QString>&, std::shared_ptr<const InventoryProducts>)> done)
{
    m_search->list_fields(receiver, std::move(done));
}

ProductsModelNode* InventoryMount::host() const
{
    return m_host;
}

//! A folder shows once it holds a product, and goes with its last one: so may the folders above it.
void InventoryMount::_sync_visibility_above(NodeId id)
{
    while (id != InventoryConnection::root)
    {
        const auto above = m_inventory->parent(id);
        if (auto* parent = _find(above); parent && parent->m_children_loaded)
        {
            if (m_nodes.contains(id) == inventory_rules::is_visible(*m_inventory, id))
                return;
            _reconcile(parent);
        }
        id = above;
    }
}

//! \a node and what is loaded below it. Its content is read again, but only now that its id is up to date: a plot
//! reading it meanwhile gets the previous one.
void InventoryMount::_reconcile_loaded_nodes(ProductsModelNode* node)
{
    if (node->m_children_loaded)
    {
        _reconcile(node);
        for (auto* child : node->loaded_children())
            if (_is_mine(child))
                _reconcile_loaded_nodes(child);
    }
    if (_is_mine(node))
    {
        const QMutexLocker lock(&content_mutex);
        node->m_content_loaded = false;
    }
    m_model->node_data_changed(node, {});
}

ProductsModelNodeType InventoryMount::_node_type(NodeId id) const
{
    return inventory_rules::is_product(*m_inventory, id) ? ProductsModelNodeType::PARAMETER
                                                         : ProductsModelNodeType::FOLDER;
}

//! A refreshed archive comes back with new ids. Plots hold their product's node, and views their open folders, so the
//! children of \a node that vanished but have a namesake among the new \a ids become that one. Returns them.
QList<ProductsModelNode*> InventoryMount::_follow_namesakes(ProductsModelNode* node, const QList<NodeId>& ids)
{
    const QSet<NodeId> wanted(ids.begin(), ids.end());
    QHash<QString, ProductsModelNode*> vanished;
    for (auto* child : node->loaded_children())
        if (_is_mine(child) && !wanted.contains(child->m_inventory_id))
            vanished.insert(child->name(), child);
    QList<ProductsModelNode*> moved;
    if (vanished.isEmpty())
        return moved;
    for (const auto id : ids)
    {
        if (m_nodes.contains(id))
            continue;
        auto* child = vanished.value(inventory_rules::shown_name(*m_inventory, id));
        if (child == nullptr || child->node_type() != _node_type(id))
            continue;
        const QMutexLocker lock(&content_mutex);
        m_nodes.remove(child->m_inventory_id);
        m_nodes.insert(id, child);
        child->m_inventory_id = id;
        moved.append(child);
    }
    return moved;
}

bool InventoryMount::_is_mine(const ProductsModelNode* child) const
{
    return child->m_mount == this && child->m_inventory_id != InventoryConnection::root;
}

//! Nodes added by others stay where they are: only this mount's children are compared.
void InventoryMount::_reconcile(ProductsModelNode* node)
{
    const auto ids = inventory_rules::visible_children(*m_inventory, node->m_inventory_id);
    const QSet<NodeId> wanted(ids.begin(), ids.end());
    const auto moved = _follow_namesakes(node, ids);

    for (int row = node->children_count() - 1; row >= 0; --row)
        if (auto* child = node->child(row); _is_mine(child) && !wanted.contains(child->m_inventory_id))
            m_model->_remove_child(node, row);

    int row = 0;
    while (row < node->children_count() && !_is_mine(node->child(row)))
        ++row;
    QList<ProductsModelNode*> missing;
    const auto insert_missing = [&]
    {
        m_model->_insert_children(node, row, missing);
        row += static_cast<int>(missing.size());
        missing.clear();
    };
    for (const auto id : ids)
    {
        if (auto* existing = m_nodes.value(id))
        {
            insert_missing();
            row = node->child_row(existing) + 1;
        }
        else
            missing.append(_make_node(id));
    }
    insert_missing();

    for (auto* child : moved)
        _reconcile_loaded_nodes(child);
}

ProductsModelNode* InventoryMount::_find(NodeId id) const
{
    return id == InventoryConnection::root ? m_host.data() : m_nodes.value(id);
}

bool InventoryMount::_is_archive(NodeId id) const
{
    return m_inventory->parent(id) == InventoryConnection::root;
}

QVariant InventoryMount::_archive_info(NodeId id, const QString& what) const
{
    return m_archives.value(m_inventory->text(id, INV_TEXT_KEY)).toMap().value(what);
}

ProductsModelNode* InventoryMount::_make_node(NodeId id)
{
    const bool archive = _is_archive(id);
    const auto type = _node_type(id);
    auto* node = new ProductsModelNode(this, id, inventory_rules::shown_name(*m_inventory, id),
                                       type == ProductsModelNodeType::PARAMETER ? m_provider : QString {}, type,
                                       archive ? _archive_info(id, "icon").toString() : QString {});
    m_nodes.insert(id, node);
    return node;
}

QList<ProductsModelNode*> InventoryMount::make_children(NodeId id)
{
    QList<ProductsModelNode*> nodes;
    if (m_inventory)
        for (const auto child : inventory_rules::visible_children(*m_inventory, id))
            nodes.append(_make_node(child));
    return nodes;
}

inventory_rules::Content InventoryMount::content(NodeId id, bool is_product) const
{
    if (!m_inventory)
        return {};
    if (is_product)
        return inventory_rules::product_content(*m_inventory, id);
    if (_is_archive(id))
    {
        const auto description = _archive_info(id, "description");
        return description.isValid() ? inventory_rules::Content { { { "description", description } } }
                                     : inventory_rules::Content {};
    }
    return inventory_rules::folder_content(*m_inventory, id);
}

void InventoryMount::node_destroyed(NodeId id)
{
    if (id != InventoryConnection::root)
    {
        m_nodes.remove(id);
        return;
    }
    // The mount point is gone, its nodes follow. They still point here, so the mount itself goes last.
    m_inventory->stop_notifications();
    const QMutexLocker lock(&content_mutex);
    m_inventory.reset();
    deleteLater();
}
