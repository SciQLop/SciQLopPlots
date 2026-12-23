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
#include <QSet>
#include <QString>
#include <QVariant>
#include <functional>

//! Reads one version of an inventory store through its C interface: it holds integers, no pointer into the store.
//! Usable from any thread, as long as its connection is open.
class InventoryReader
{
protected:
    InventoryDbApi m_api;
    uint64_t m_connection = 0;
    uint64_t m_version = 0;

    explicit InventoryReader(const InventoryDbApi& api) : m_api(api) { }
    InventoryReader _at(uint64_t version) const;
    bool _check(int32_t status) const;

public:
    using NodeId = uint64_t;
    static constexpr NodeId root = INVENTORY_DB_ROOT;

    struct Hit
    {
        NodeId node;
        int score;
    };

    QList<NodeId> children(NodeId node) const;
    //! The root's own parent, and an unknown node's, is the root.
    NodeId parent(NodeId node) const;
    QString text(NodeId node, InvText which) const;
    //! Strings, numbers and flat lists of them; anything else is left out.
    QMap<QString, QVariant> metadata(NodeId node) const;
    QVariant metadata(NodeId node, const QByteArray& key) const;
    void collect_metadata_keys(NodeId node, QSet<QByteArray>& keys) const;
    //! Products matching a query in the search bar's syntax. The first call builds the store's index (about 1 s).
    QList<Hit> search(const QString& query) const;
    //! Raw BM25 score of the products holding a word of \a text; same index.
    QList<std::pair<NodeId, double>> word_scores(const QString& text) const;
};

//! The connection itself, on one pinned version. The only code calling the C interface, with InventoryReader.
class InventoryConnection : public InventoryReader
{
    std::function<void()> m_changed;
    uint64_t m_subscription = 0;

    static void _notify(void* self);

public:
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

    //! Moves to the latest version. Not while another thread reads through this object: give it latest() instead.
    Changes update();

    //! Reads whatever version is the latest at each call.
    InventoryReader latest() const;

    //! \a changed won't be called after this returns.
    void stop_notifications();
};
