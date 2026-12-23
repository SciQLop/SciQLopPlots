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
#include "SciQLopPlots/enums.hpp"

//! How Speasy's inventory reads as a products tree: what is a product, what stays out, and the metadata computed for
//! each product. Pure functions of an inventory version.
namespace inventory_rules
{
using NodeId = InventoryConnection::NodeId;

struct Content
{
    QMap<QString, QVariant> metadata;
    ParameterType type = ParameterType::NotAParameter;
};

bool is_product(const InventoryConnection& inventory, NodeId node);

//! Products to plot, and folders with at least one of them somewhere below.
bool is_visible(const InventoryConnection& inventory, NodeId node);

QList<NodeId> visible_children(const InventoryConnection& inventory, NodeId node);

Content product_content(const InventoryConnection& inventory, NodeId node);
Content folder_content(const InventoryConnection& inventory, NodeId node);
}
