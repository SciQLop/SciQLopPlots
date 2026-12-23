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
#include "SciQLopPlots/Products/ProductRef.hpp"
#include "SciQLopPlots/Products/ProductsModel.hpp"
#include "SciQLopPlots/Products/InventoryMount.hpp"
#include "SciQLopPlots/Products/ProductsNode.hpp"
#include <QAbstractItemModel>

ProductRef::ProductRef(ProductsModelNode* node)
{
    if (node != nullptr && node->mount() != nullptr && node->inventory_id() != InventoryReader::root)
    {
        m_mount = node->mount();
        m_id = node->inventory_id();
    }
    else
        m_node = node;
}

ProductRef::ProductRef(InventoryMount* mount, quint64 id)
{
    if (id == InventoryReader::root)
        m_node = mount->host();
    else
    {
        m_mount = mount;
        m_id = id;
    }
}

ProductRef ProductRef::parent() const
{
    if (m_mount != nullptr)
        return ProductRef(m_mount, m_mount->inventory().parent(m_id));
    return m_node != nullptr ? ProductRef(m_node->parent_node()) : ProductRef {};
}

QString ProductRef::name() const
{
    return m_mount != nullptr ? inventory_rules::shown_name(m_mount->inventory(), m_id) : m_node->name();
}

QString ProductRef::display_name() const
{
    if (m_mount == nullptr)
        return m_node->display_name();
    const auto label = inventory_rules::label(m_mount->inventory(), m_id);
    return label.isEmpty() ? name() : label;
}

QString ProductRef::tooltip() const
{
    if (m_mount == nullptr)
        return m_node->tooltip();
    return describe_product(name(), inventory_rules::product_content(m_mount->inventory(), m_id).metadata).tooltip;
}

QIcon ProductRef::icon() const
{
    return m_mount != nullptr ? QIcon {} : m_node->icon();
}

QStringList ProductRef::path() const
{
    if (m_mount == nullptr)
        return m_node->path();
    auto path = parent().path();
    path.append(name());
    return path;
}

SearchableProducts SearchableProducts::in(const QAbstractItemModel* products)
{
    SearchableProducts found;
    // From the root, where an inventory may be mounted too: it may have no row yet.
    if (const auto* model = qobject_cast<const ProductsModel*>(products))
        found.add(model->root());
    return found;
}

void SearchableProducts::add(ProductsModelNode* node)
{
    const bool of_an_inventory = node->mount() != nullptr && node->inventory_id() != InventoryReader::root;
    if (node->mount() != nullptr && !of_an_inventory)
        inventories.append(node->mount());
    if (node->node_type() == ProductsModelNodeType::PARAMETER)
    {
        if (!of_an_inventory)
            nodes.append(node);
        return;
    }
    // Others may have added products below an inventory's folder: those have nodes.
    for (auto* child : node->loaded_children())
        add(child);
}
