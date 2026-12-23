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
#include <QHash>
#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

class InventoryMount;
class ProductsModelNode;
class QAbstractItemModel;

//! A product or a folder in search results: a node, or an entry of a mounted inventory that may have no node yet.
//! Naming thousands of them creates none.
class ProductRef
{
    ProductsModelNode* m_node = nullptr;
    InventoryMount* m_mount = nullptr;
    quint64 m_id = 0;

public:
    ProductRef() = default;
    ProductRef(ProductsModelNode* node);
    ProductRef(InventoryMount* mount, quint64 id);

    bool is_of(const InventoryMount* inventory) const { return m_mount == inventory; }
    bool is_null() const { return m_node == nullptr && m_mount == nullptr; }
    bool operator==(const ProductRef&) const = default;
    friend size_t qHash(const ProductRef& ref, size_t seed = 0) noexcept
    {
        return qHashMulti(seed, ref.m_node, ref.m_mount, ref.m_id);
    }

    ProductRef parent() const;
    QString name() const;
    QString display_name() const;
    QString tooltip() const;
    QIcon icon() const;
    QStringList path() const;
};

//! What a search goes through: nodes one by one, inventories as a whole.
struct SearchableProducts
{
    QList<ProductsModelNode*> nodes;
    QList<InventoryMount*> inventories;

    static SearchableProducts in(const QAbstractItemModel* products);
    void add(ProductsModelNode* node);
};
