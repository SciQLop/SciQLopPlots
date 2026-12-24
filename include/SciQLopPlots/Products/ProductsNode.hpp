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
#include "SciQLopPlots/Debug.hpp"
#include "SciQLopPlots/enums.hpp"
#include <QMutex>
#include <QIcon>
#include <QMap>
#include <QObject>
#include <QVariant>
#include <atomic>
#include <mutex>

class InventoryMount;
class ProductsModel;

enum class ProductsModelNodeType
{
    ROOT,
    PARAMETER,
    FOLDER
};

//! What a node shows about itself: its tooltip, and the text the search reads.
struct ProductDescription
{
    QString tooltip;
    QString raw_text;
};
ProductDescription describe_product(const QString& name, const QMap<QString, QVariant>& metadata);

class ProductsModelNode : public QObject
{
    Q_OBJECT
    friend class InventoryMount;
    friend class ProductsModel;

    // A node of a mounted inventory: its children and its content are read on first use.
    // Atomic: a mount can give a folder back while another thread reads it.
    std::atomic<InventoryMount*> m_mount { nullptr };
    quint64 m_inventory_id = 0;
    bool m_children_loaded = true;
    mutable bool m_content_loaded = true;

    // Its content was asked to whoever fills the inventory. Used by the model, on its thread.
    bool m_loading = false;
    QString m_load_error;

    ProductsModelNode(InventoryMount* mount, quint64 inventory_id, const QString& name, const QString& provider,
                      ProductsModelNodeType node_type, const QString& icon);

    //! Does nothing on another thread than the node's: a node belongs to the thread creating it.
    void _load_children();
    //! A copy of one of the content's members. A mounted inventory changes them on the GUI thread, under a lock.
    template <typename T>
    T _content(const T& member) const;
    //! Holds what a mounted inventory changes, for the time of a read or a write.
    std::unique_lock<QMutex> _lock() const;
    void _set_content(const QMap<QString, QVariant>& metadata, ParameterType parameter_type) const;
    void _insert_children(int row, const QList<ProductsModelNode*>& children);

    QList<ProductsModelNode*> m_children;
    int m_row = -1; // index in the parent's m_children, kept by add_child/take_child
    ProductsModelNodeType m_node_type;

    ProductsModelNode* _root_node();

    mutable QMap<QString, QVariant> m_metadata;

    QString m_icon;
    mutable QString m_tooltip;
    mutable QString m_raw_text;
    // Presentation only. objectName() stays the node's identity: `child(name)`
    // and `ProductsModel::node(path)` resolve a product path by matching it, so
    // renaming a node to prettify its label would move the product instead.
    QString m_display_name;

    mutable ParameterType m_parameter_type;
    QString m_provider;

public:
    ProductsModelNode(const QString& name, const QMap<QString, QVariant>& metadata = {},
                      const QString& icon = "", QObject* parent = nullptr);

    ProductsModelNode(const QString& name, const QString& provider,
                      const QMap<QString, QVariant>& metadata, ProductsModelNodeType node_type,
                      ParameterType parameter_type, const QString& icon = "",
                      QObject* parent = nullptr);

    virtual ~ProductsModelNode();

    ProductsModelNode* parent_node() { return qobject_cast<ProductsModelNode*>(parent()); }

    inline ProductsModelNode* child(int row)
    {
        _load_children();
        return m_children.value(row, nullptr);
    }

    inline ProductsModelNode* child(const QString& name)
    {
        _load_children();
        for (auto child : m_children)
        {
            if (child->objectName() == name)
                return child;
        }
        return nullptr;
    }

    //! O(1): views ask for rows constantly, and folders can hold ~100k products.
    inline int child_row(ProductsModelNode* child)
    {
        return sqp::require_object(child, "child_row: child")->parent() == this ? child->m_row : -1;
    }

    inline ProductsModelNode* take_child(int row)
    {
        if (row < 0 || row >= m_children.size())
            return nullptr;
        auto* child = m_children.takeAt(row);
        child->setParent(nullptr);
        for (int i = row; i < m_children.size(); ++i)
            m_children[i]->m_row = i;
        return child;
    }

    inline int children_count()
    {
        _load_children();
        return m_children.size();
    }

    //! Like children_count() > 0, without creating the children of a mounted inventory's folder.
    inline bool has_children()
    {
        return m_children_loaded ? !m_children.isEmpty() : m_node_type == ProductsModelNodeType::FOLDER;
    }

    //! Without creating those of a mounted inventory's folder.
    inline const QList<ProductsModelNode*>& loaded_children() const { return m_children; }

    //! Set on the node where an inventory is mounted, and on the nodes it created.
    inline InventoryMount* mount() const { return m_mount; }
    //! 0 where the inventory is mounted.
    inline quint64 inventory_id() const { return m_inventory_id; }

    inline QList<ProductsModelNode*> children_nodes()
    {
        _load_children();
        return m_children;
    }

    //! False, and the caller keeps ownership, when \a child lives in another thread.
    bool add_child(ProductsModelNode* child);

    QStringList path();

    void set_icon(const QString& name);

    const QIcon& icon();

    void set_tooltip(const QString& tooltip);

    QString tooltip() const;

    QMap<QString, QVariant> metadata() const;

    QVariant metadata(const QString& key) const;

    inline ProductsModelNodeType node_type() const noexcept { return m_node_type; }

    inline QString name() const noexcept { return objectName(); }

    /// Label shown in the products tree and used as the plot label. Falls back
    /// to `name()` when unset, so a node that never sets one is unchanged.
    QString display_name() const;

    void set_display_name(const QString& display_name);

    QString raw_text() const;

    ParameterType parameter_type() const;

    QString provider() const;
};
