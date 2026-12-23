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
#include "SciQLopPlots/Products/ProductsNode.hpp"
#include <QAbstractItemModel>
#include <QMimeData>
#include <QObject>

struct InventoryDbApi;

inline constexpr auto PRODUCT_FILTER_ROLE = Qt::UserRole + 1;

class ProductsModel : public QAbstractItemModel
{
    Q_OBJECT
    friend class InventoryMount;
    ProductsModelNode* m_rootNode;

    QModelIndex make_index(ProductsModelNode* node);

    void _insert_node(ProductsModelNode* node, ProductsModelNode* parent);

    void _insert_children(ProductsModelNode* parent, int row, const QList<ProductsModelNode*>& children);

    //! Announces the removal before the node is freed: the filter models purge their
    //! per-node state from rowsAboutToBeRemoved, so `delete` must come last.
    void _remove_child(ProductsModelNode* parent, int row);

    //! The node at \a path, created with the folders above it when missing.
    ProductsModelNode* _make_path(const QStringList& path);

    //! Walks \a path like node() does: empty segments and one leading root name are skipped.
    ProductsModelNode* _resolve(const QStringList& path) const;

    void _add_text_mime_data(QMimeData* mime_data, const QModelIndexList& indexes) const;

public:
    ProductsModel(QObject* parent = nullptr);
    ~ProductsModel() = default;

    QModelIndex index(int row, int column,
                      const QModelIndex& parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex& index) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    bool hasChildren(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    QMimeData* mimeData(const QModelIndexList& indexes) const override;

    static QList<QStringList> decode_mime_data(const QMimeData* mime_data);

    /*!
     * \brief add_node Insert \a obj under \a path, replacing a same-named node.
     *
     * Called from another thread it does not block: \a obj is moved to the model
     * thread and inserted later, so node() and rowCount() only see it once the
     * model thread has processed events. A node that cannot be moved (it already
     * has a QObject parent) is refused with a warning.
     *
     * \return true if \a obj was inserted, or queued to be inserted on the model
     * thread; false if it was refused. The caller keeps ownership on false.
     */
    Q_SLOT bool add_node(QStringList path, ProductsModelNode* obj);

    /*!
     * \brief remove_node Delete the node at \a path and everything below it.
     *
     * The path is read like node()'s, so `remove_node(node.path())` works. A missing
     * path, or the root, is ignored. Empty parent folders are left in place: a folder
     * may have been published on purpose, remove it explicitly if unwanted.
     * Called from another thread it does not block: the removal runs later on the
     * model thread, so node() only stops finding it once that thread has processed
     * events. Python wrappers of the removed nodes become invalid.
     */
    Q_SLOT void remove_node(QStringList path);

    /*!
     * \brief mount_inventory Show an inventory store (speasy-inventory-store) below \a path.
     *
     * The store is read in place: a node is created when a view or node() asks for it. Later changes of the
     * inventory are applied on the model's thread. From Python, \a inventory is the store's `Inventory`.
     *
     * \param provider the provider() of its products.
     * \param archives what to show for each first-level key: {key: {"description": ..., "icon": ...}}.
     *
     * Call it from the model's thread. remove_node(path) unmounts it.
     */
    void mount_inventory(const QStringList& path, const InventoryDbApi* inventory, const QString& provider,
                         const QMap<QString, QVariant>& archives);

    //! What corpus_snapshot() tells of an inventory, mounted at \a path (its nodes' names, joined by spaces). Needs no
    //! node nor the model: for any thread, as reading everything takes about a second. Python runs meanwhile.
    static QHash<QString, QString> inventory_texts(const InventoryDbApi* inventory, const QString& path);

    //! Nodes created so far for the inventory mounted at \a path.
    qsizetype loaded_node_count(const QStringList& path) const;

    //! Tells the views that \a node's \a roles changed. Safe from any thread: the signal
    //! is emitted on the model's thread, and dropped if the node is gone by then.
    void node_data_changed(ProductsModelNode* node, const QList<int>& roles);

    static ProductsModelNode* node(const QStringList& path);

    inline static QString mime_type() { return "application/x-product"; }

    static ProductsModel* instance();

#ifdef BINDINGS_H
#define Q_SIGNAL
signals:
#endif
    //! The content of a mounted inventory changed, maybe only where no node exists yet: rowsInserted and rowsRemoved
    //! tell about nodes.
    Q_SIGNAL void inventory_changed();
};
