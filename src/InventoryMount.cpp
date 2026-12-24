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
#include <algorithm>

namespace
{
using NodePointer = QPointer<ProductsModelNode>;

//! To go through children while slots hear of changes: a slot may remove any node, even the mount's own.
QList<NodePointer> watched(const QList<ProductsModelNode*>& nodes)
{
    return { nodes.begin(), nodes.end() };
}
}

InventoryMount::InventoryMount(ProductsModel* model, ProductsModelNode* host, const InventoryDbApi* api,
                               const QMap<QString, QVariant>& folders)
        : QObject(model)
        , m_model(model)
        , m_host(host)
        , m_folders(folders)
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
    if (!m_host)
        return;
    for (const auto id : changes.children)
    {
        if (auto* node = _find(id); node && node->m_children_loaded)
            _reconcile(node);
        _sync_visibility_above(id);
        if (!m_host)
            return;
    }
    for (const auto id : changes.content)
    {
        _sync_visibility_above(id); // a dataset can load without any parameter
        if (!m_host)
            return;
        if (auto* node = m_nodes.value(id))
            m_model->node_data_changed(node, {});
    }
    Q_EMIT m_model->inventory_changed();
}

void InventoryMount::search(const Query& query, bool every_candidate, QObject* receiver,
                            std::function<void(const InventorySearchResult&)> done)
{
    m_search->search({ query, m_host->path().join(' '), every_candidate }, receiver, std::move(done));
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
    while (m_host && id != InventoryConnection::root)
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
    const NodePointer alive(node);
    if (node->m_children_loaded)
    {
        _reconcile(node);
        if (!alive)
            return;
        for (const auto& child : watched(node->loaded_children()))
            if (child && _is_mine(child))
                _reconcile_loaded_nodes(child);
        if (!alive)
            return;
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
QList<QPointer<ProductsModelNode>> InventoryMount::_follow_namesakes(ProductsModelNode* node, const QList<NodeId>& ids)
{
    const QSet<NodeId> wanted(ids.begin(), ids.end());
    QHash<QString, ProductsModelNode*> vanished;
    for (auto* child : node->loaded_children())
        if (_is_mine(child) && !wanted.contains(child->m_inventory_id))
            vanished.insert(child->name(), child);
    QList<QPointer<ProductsModelNode>> moved;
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
        _describe(child);
        moved.append(child);
    }
    return moved;
}

bool InventoryMount::_is_mine(const ProductsModelNode* child) const
{
    return child->m_mount == this && child->m_inventory_id != InventoryConnection::root;
}

bool InventoryMount::_holds_nodes_of_others(const ProductsModelNode* node) const
{
    const auto& children = node->loaded_children();
    return std::any_of(children.begin(), children.end(), [this](const ProductsModelNode* child)
                       { return !_is_mine(child) || _holds_nodes_of_others(child); });
}

//! Others may add a folder before this inventory has one there. A path names one node, so theirs becomes that folder;
//! a product is replaced, as when it is published again. Returns the folders taken over.
QList<QPointer<ProductsModelNode>> InventoryMount::_take_over(ProductsModelNode* node, const QList<NodeId>& ids)
{
    QHash<QString, NodePointer> others;
    for (auto* child : node->loaded_children())
        if (child->m_mount == nullptr)
            others.insert(child->name(), child);
    QList<QPointer<ProductsModelNode>> taken;
    if (others.isEmpty())
        return taken;
    for (const auto id : ids)
    {
        // take: two siblings may show one name, and only the first gets the node.
        const auto child = m_nodes.contains(id) ? NodePointer {}
                                                : others.take(inventory_rules::shown_name(*m_inventory, id));
        if (!child)
            continue;
        if (child->node_type() == ProductsModelNodeType::FOLDER && _node_type(id) == ProductsModelNodeType::FOLDER)
        {
            const QMutexLocker lock(&content_mutex);
            child->m_inventory_id = id;
            child->m_mount = this;
            m_nodes.insert(id, child);
            taken.append(child);
        }
        else
            m_model->_remove_child(node, node->child_row(child));
        if (!m_host)
            break;
    }
    return taken;
}

//! The inventory has no such folder anymore, but others have nodes in it: it stays, as one of theirs.
void InventoryMount::_leave_to_others(ProductsModelNode* folder)
{
    const NodePointer alive(folder);
    for (const auto& child : watched(folder->loaded_children()))
        if (child && _is_mine(child))
            _drop(folder, child);
    if (!alive || !m_host)
        return;
    folder->metadata(); // read before the inventory is out of reach
    const QMutexLocker lock(&content_mutex);
    m_nodes.remove(folder->m_inventory_id);
    folder->m_inventory_id = InventoryConnection::root;
    folder->m_mount = nullptr;
}

void InventoryMount::_drop(ProductsModelNode* parent, ProductsModelNode* child)
{
    if (_holds_nodes_of_others(child))
        _leave_to_others(child);
    else
        m_model->_remove_child(parent, parent->child_row(child));
}

//! Nodes added by others stay where they are: only this mount's children are compared.
void InventoryMount::_reconcile(ProductsModelNode* node)
{
    const auto ids = inventory_rules::visible_children(*m_inventory, node->m_inventory_id);
    const QSet<NodeId> wanted(ids.begin(), ids.end());
    const auto moved = _follow_namesakes(node, ids);
    const NodePointer alive(node);
    const auto taken = _take_over(node, ids);
    if (!alive)
        return;
    auto children = watched(node->loaded_children());
    std::reverse(children.begin(), children.end()); // the rows after a removed one are renumbered
    for (const auto& child : children)
        if (child && _is_mine(child) && !wanted.contains(child->m_inventory_id))
            _drop(node, child);
    if (!alive || !m_host)
        return;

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
            if (!alive || !m_host)
                return;
            row = node->child_row(existing) + 1;
        }
        else
            missing.append(_make_node(id));
    }
    insert_missing();

    for (const auto& child : moved)
        if (child)
            _reconcile_loaded_nodes(child);
    for (const auto& child : taken)
        if (child)
            _reconcile(child);
}

void InventoryMount::child_replaced(ProductsModelNode* parent)
{
    if (m_syncing) // by a slot, in the middle of a reconciliation: once it ends
    {
        QMetaObject::invokeMethod(
            this, [this, parent = QPointer(parent)] { if (parent) child_replaced(parent); }, Qt::QueuedConnection);
        return;
    }
    if (!m_inventory || (!_is_mine(parent) && parent != m_host))
        return;
    m_syncing = true;
    _reconcile(parent);
    m_syncing = false;
    apply_changes();
}

ProductsModelNode* InventoryMount::_find(NodeId id) const
{
    return id == InventoryConnection::root ? m_host.data() : m_nodes.value(id);
}

QVariant InventoryMount::_folder_info(NodeId id, const QString& what) const
{
    if (m_folders.isEmpty())
        return {};
    QStringList path;
    for (; id != InventoryConnection::root; id = m_inventory->parent(id))
        path.prepend(inventory_rules::shown_name(*m_inventory, id));
    return m_folders.value(path.join("//")).toMap().value(what);
}

//! What a node shows without reading its content.
void InventoryMount::_describe(ProductsModelNode* node) const
{
    if (node->node_type() != ProductsModelNodeType::PARAMETER)
        return;
    node->m_provider = inventory_rules::provider(*m_inventory, node->m_inventory_id);
    node->m_display_name = inventory_rules::label(*m_inventory, node->m_inventory_id);
}

ProductsModelNode* InventoryMount::_make_node(NodeId id)
{
    const auto type = _node_type(id);
    const auto icon = type == ProductsModelNodeType::FOLDER ? _folder_info(id, "icon").toString() : QString {};
    auto* node = new ProductsModelNode(this, id, inventory_rules::shown_name(*m_inventory, id), {}, type, icon);
    _describe(node);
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
    if (const auto description = _folder_info(id, "description"); description.isValid())
        return { { { "description", description } } };
    return inventory_rules::folder_content(*m_inventory, id);
}

QString InventoryMount::unloaded_id(const ProductsModelNode* node) const
{
    if (!m_inventory || !_is_mine(node) || !inventory_rules::is_unloaded(*m_inventory, node->m_inventory_id))
        return {};
    return inventory_rules::speasy_id(*m_inventory, node->m_inventory_id);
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
