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
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <atomic>
#include <memory>

class ProductsModel;
class ProductsModelNode;

//! Shows an inventory store below a node of the products model. It creates the nodes when they are asked for, and
//! applies the inventory's changes to those that exist. Lives on the model's thread.
class InventoryMount : public QObject
{
    using NodeId = InventoryConnection::NodeId;

    ProductsModel* m_model;
    QPointer<ProductsModelNode> m_host;
    QString m_provider;
    QMap<QString, QVariant> m_archives; //!< per archive key: "description", "icon"
    QHash<NodeId, ProductsModelNode*> m_nodes;
    std::atomic<bool> m_sync_queued { false };
    std::unique_ptr<InventoryConnection> m_inventory;

    void _queue_sync();
    void _sync();
    void _sync_visibility_above(NodeId id);
    void _reconcile(ProductsModelNode* node);
    void _reconcile_loaded_nodes(ProductsModelNode* node);
    ProductsModelNode* _find(NodeId id) const;
    ProductsModelNode* _make_node(NodeId id);
    bool _is_archive(NodeId id) const;
    QVariant _archive_info(NodeId id, const QString& what) const;

public:
    //! Throws when the inventory can't be read. \a archives describes the first level: {key: {"description", "icon"}}.
    InventoryMount(ProductsModel* model, ProductsModelNode* host, const InventoryDbApi* api, const QString& provider,
                   const QMap<QString, QVariant>& archives);
    ~InventoryMount() override;

    //! Called by the nodes.
    QList<ProductsModelNode*> make_children(NodeId id);
    inventory_rules::Content content(NodeId id, bool is_product) const;
    void node_destroyed(NodeId id);

    qsizetype node_count() const { return m_nodes.size(); }

    QMutex content_mutex; //!< nodes read their content on first use, from any thread
};
