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
#include "SciQLopPlots/Products/inventory_db.h"
#include <QList>
#include <QString>
#include <QVariant>
#include <functional>

//! One pinned version of an inventory store, read through its C interface: it holds integers, no pointer into the
//! store. The only code calling that interface. Reads work from any thread; construction, update and destruction
//! belong to one.
class InventoryConnection
{
    InventoryDbApi m_api;
    uint64_t m_connection = 0;
    uint64_t m_version = 0;
    std::function<void()> m_changed;

    bool _check(int32_t status) const;
    static void _notify(void* self);

public:
    using NodeId = uint64_t;
    static constexpr NodeId root = INVENTORY_DB_ROOT;

    //! What happened since the previous version: hosts whose children changed, nodes whose content changed.
    struct Changes
    {
        QList<NodeId> children;
        QList<NodeId> content;
        bool everything = false; //!< too many changes to list them
    };

    //! \a api must be valid during the call only. \a changed runs on the thread that changes the inventory.
    InventoryConnection(const InventoryDbApi* api, std::function<void()> changed);
    ~InventoryConnection();
    InventoryConnection(const InventoryConnection&) = delete;
    InventoryConnection& operator=(const InventoryConnection&) = delete;

    //! Moves to the latest version.
    Changes update();

    QList<NodeId> children(NodeId node) const;
    //! The root's own parent, and an unknown node's, is the root.
    NodeId parent(NodeId node) const;
    QString text(NodeId node, InvText which) const;
    //! Strings, numbers and flat lists of them; anything else is left out.
    QMap<QString, QVariant> metadata(NodeId node) const;
};
