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
#include "SciQLopPlots/Products/QueryParser.hpp"
#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <functional>
#include <memory>

//! The products an inventory shows, and how many each folder holds. Read once per version of the inventory.
struct InventoryProducts
{
    using NodeId = InventoryReader::NodeId;

    QList<NodeId> products; //!< in tree order
    QHash<NodeId, NodeId> folders; //!< of each product
    QHash<NodeId, int> totals; //!< products below each folder, the root included

    explicit InventoryProducts(const InventoryReader& inventory);
};

struct InventorySearchRequest
{
    Query query;
    QString path; //!< where the inventory shows, joined by ' '
    //! Also gives the products passing the filters whose text doesn't match, with a zero score, and every path:
    //! what it takes to add scores computed elsewhere, which go by path.
    bool every_candidate = false;
};

struct InventorySearchHit
{
    InventoryReader::NodeId product;
    InventoryReader::NodeId folder;
    int score;
    QString path; //!< joined by ' '; only with every_candidate
};

struct InventorySearchResult
{
    QList<InventorySearchHit> hits;
    std::shared_ptr<const InventoryProducts> inventory;
};

//! Path (joined by ' ', starting with \a path) and searchable text of every product. About a second.
QList<std::pair<QString, QString>> product_texts(const InventoryReader& inventory, const QString& path);

//! Raw BM25 score of the products holding a word of \a text, by the same paths.
QHash<QString, double> product_word_scores(const InventoryReader& inventory, const QString& path, const QString& text);

//! The values of a metadata field, each once. Reads every product: about 50 ms for Speasy's inventory.
QStringList distinct_values(const InventoryReader& inventory, const InventoryProducts& products, const QString& field);

//! Reads an inventory in the background, one task at a time: a search takes up to a second. Lives on the GUI thread.
class InventorySearch : public QObject
{
    struct Cache; //!< what tasks keep for the next ones, until the inventory changes
    using Done = std::function<void()>;
    using Work = std::function<Done(const InventoryReader&, Cache&)>;

    struct Task
    {
        QPointer<QObject> receiver;
        Work work;
    };

    std::shared_ptr<const InventoryConnection> m_connection;
    std::shared_ptr<Cache> m_cache;
    QList<Task> m_waiting;
    QPointer<QObject> m_receiver;
    QFutureWatcher<Done> m_running;
    bool m_busy = false; //!< until the result is delivered, which is later than m_running.isRunning()

    void _submit(QObject* receiver, Work work);
    void _start_next();

public:
    InventorySearch(std::shared_ptr<const InventoryConnection> connection, QObject* parent);

    //! \a done runs on the GUI thread, unless \a receiver died or asked for something else before this started.
    void search(const InventorySearchRequest& request, QObject* receiver,
                std::function<void(const InventorySearchResult&)> done);

    //! The metadata keys of its products, and the products themselves.
    void list_fields(QObject* receiver,
                     std::function<void(const QSet<QString>&, std::shared_ptr<const InventoryProducts>)> done);

    //! The inventory changed: forget what was read.
    void invalidate();
};
