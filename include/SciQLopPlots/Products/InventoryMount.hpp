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
#pragma once
#include "SciQLopPlots/Products/InventoryConnection.hpp"
#include "SciQLopPlots/Products/InventoryRules.hpp"
#include "SciQLopPlots/Products/InventorySearch.hpp"
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <atomic>
#include <memory>

class ProductsModel;
class ProductsModelNode;
enum class ProductsModelNodeType;

//! Shows an inventory store below a node of the products model. It creates the nodes when they are asked for, and
//! applies the inventory's changes to those that exist. Lives on the model's thread.
class InventoryMount : public QObject
{
    using NodeId = InventoryConnection::NodeId;

    ProductsModel* m_model;
    QPointer<ProductsModelNode> m_host;
    QMap<QString, QVariant> m_folders; //!< per folder path: "description", "icon"
    QHash<NodeId, ProductsModelNode*> m_nodes;
    std::atomic<bool> m_sync_queued { false };
    bool m_syncing = false;
    std::shared_ptr<InventoryConnection> m_inventory; //!< shared with searches in progress
    InventorySearch* m_search;

    void _queue_sync();
    void _sync();
    void _sync_visibility_above(NodeId id);
    void _reconcile(ProductsModelNode* node);
    QList<QPointer<ProductsModelNode>> _follow_namesakes(ProductsModelNode* node, const QList<NodeId>& ids);
    void _reconcile_loaded_nodes(ProductsModelNode* node);
    ProductsModelNode* _find(NodeId id) const;
    ProductsModelNode* _make_node(NodeId id);
    void _describe(ProductsModelNode* node) const;
    bool _is_mine(const ProductsModelNode* child) const;
    bool _holds_nodes_of_others(const ProductsModelNode* node) const;
    QList<QPointer<ProductsModelNode>> _take_over(ProductsModelNode* node, const QList<NodeId>& ids);
    void _leave_to_others(ProductsModelNode* folder);
    void _drop(ProductsModelNode* parent, ProductsModelNode* child);
    ProductsModelNodeType _node_type(NodeId id) const;
    QVariant _folder_info(NodeId id, const QString& what) const;

public:
    //! Throws when the inventory can't be read. \a folders dresses some of them: {"a//b": {"description", "icon"}}.
    InventoryMount(ProductsModel* model, ProductsModelNode* host, const InventoryDbApi* api,
                   const QMap<QString, QVariant>& folders);
    ~InventoryMount() override;

    //! Shows the inventory's latest changes now rather than at the next turn of the event loop. Does nothing on
    //! another thread, nor from a slot called because of these changes.
    void apply_changes();

    //! Called by the nodes.
    QList<ProductsModelNode*> make_children(NodeId id);
    inventory_rules::Content content(NodeId id, bool is_product) const;
    void node_destroyed(NodeId id);

    //! What to load for \a node to have children, as Speasy names it; empty when there is nothing to load.
    QString unloaded_id(const ProductsModelNode* node) const;

    //! Someone replaced a child of \a parent, one of this mount's folders, by a node of theirs.
    void child_replaced(ProductsModelNode* parent);

    qsizetype node_count() const { return m_nodes.size(); }

    //! For the GUI thread. Not once the host is gone.
    const InventoryReader& inventory() const { return *m_inventory; }
    ProductsModelNode* host() const;

    //! \a done runs later on the GUI thread, or never: when \a receiver died, or asked for something else first.
    void search(const Query& query, bool every_candidate, QObject* receiver,
                std::function<void(const InventorySearchResult&)> done);
    //! The metadata keys of its products, and the products themselves. Same rules as search().
    void list_fields(QObject* receiver,
                     std::function<void(const QSet<QString>&, std::shared_ptr<const InventoryProducts>)> done);

    //! Nodes read their content on first use, from any thread: held then, and while the inventory moves to a new
    //! version. Never while emitting: a slot may read a node's content.
    QMutex content_mutex;
};
