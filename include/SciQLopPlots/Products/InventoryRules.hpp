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
#include <functional>

//! How an inventory reads as a products tree: what is a product, what stays out, and the metadata computed for each
//! product. Pure functions of an inventory version, whatever it is made of and wherever a node sits in it.
//!
//! A product without uid belongs to no archive: nothing is computed for it, its metadata tells everything. Two private
//! keys say what metadata has no word for: "_parameter_type" (a ParameterType's name) and "_display_name" (its label).
namespace inventory_rules
{
using NodeId = InventoryReader::NodeId;

struct Content
{
    QMap<QString, QVariant> metadata;
    ParameterType type = ParameterType::NotAParameter;
};

bool is_product(const InventoryReader& inventory, NodeId node);

//! The root of a provider's tree: its uid is its provider's name.
bool is_archive(const InventoryReader& inventory, NodeId node);

//! A HAPI server or dataset whose content Speasy hasn't asked for yet. Its kind counts: the servers Speasy's proxy
//! gives filled are plain folders, and their metadata still says they aren't loaded.
bool is_unloaded(const InventoryReader& inventory, NodeId node);

//! "provider/uid", as Speasy names what its archives hold.
QString speasy_id(const InventoryReader& inventory, NodeId node);

//! Products to plot, and folders with at least one of them, or something to load, somewhere below.
bool is_visible(const InventoryReader& inventory, NodeId node);

//! An archive goes by its key ("cda"), the rest by its display name.
QString shown_name(const InventoryReader& inventory, NodeId node);

//! What to show instead of its name; empty for most.
QString label(const InventoryReader& inventory, NodeId node);

QString provider(const InventoryReader& inventory, NodeId node);

QList<NodeId> visible_children(const InventoryReader& inventory, NodeId node);

//! Every visible product with the folder holding it, in tree order.
void for_each_product(const InventoryReader& inventory, NodeId folder,
                      const std::function<void(NodeId product, NodeId folder)>& visit);

Content product_content(const InventoryReader& inventory, NodeId node);
//! The fields product_content() computes: the store itself doesn't know them.
const QStringList& computed_fields();

//! One field as text, "type" included, without reading the others.
QString field_value(const InventoryReader& inventory, NodeId node, const QString& field);

Content folder_content(const InventoryReader& inventory, NodeId node);
}
