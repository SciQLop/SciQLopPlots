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
#include "SciQLopPlots/Debug.hpp"
#include "SciQLopPlots/Products/ProductsNode.hpp"
#include "SciQLopPlots/Products/InventoryMount.hpp"
#include "SciQLopPlots/Products/ProductsModel.hpp"
#include "SciQLopPlots/Icons/icons.hpp"
#include <QDebug>
#include <QMutexLocker>
#include <QThread>

ProductsModelNode* ProductsModelNode::_root_node()
{
    ProductsModelNode* node = this;
    while (node->parent_node() != nullptr)
        node = node->parent_node();
    return node;
}

ProductsModelNode::ProductsModelNode(const QString& name, const QMap<QString, QVariant>& metadata,
                                     const QString& icon, QObject* parent)
        : ProductsModelNode(name, "", metadata, ProductsModelNodeType::FOLDER,
                            ParameterType::NotAParameter, icon, parent)
{
}

ProductsModelNode::ProductsModelNode(const QString& name, const QString& provider,
                                     const QMap<QString, QVariant>& metadata,
                                     ProductsModelNodeType node_type, ParameterType parameter_type,
                                     const QString& icon, QObject* parent)
        : QObject(parent)
        , m_node_type(node_type)
        , m_icon(icon)
        , m_provider(provider)
{
    this->setObjectName(name);
    _set_content(metadata, parameter_type);
}

ProductsModelNode::ProductsModelNode(InventoryMount* mount, quint64 inventory_id, const QString& name,
                                     const QString& provider, ProductsModelNodeType node_type, const QString& icon)
        : QObject(nullptr)
        , m_mount(mount)
        , m_inventory_id(inventory_id)
        , m_children_loaded(node_type == ProductsModelNodeType::PARAMETER)
        , m_content_loaded(false)
        , m_node_type(node_type)
        , m_icon(icon)
        , m_parameter_type(ParameterType::NotAParameter)
        , m_provider(provider)
{
    this->setObjectName(name);
}

ProductsModelNode::~ProductsModelNode()
{
    if (auto* mount = m_mount.load())
        mount->node_destroyed(m_inventory_id);
}

void ProductsModelNode::_load_children()
{
    if (m_children_loaded || m_mount == nullptr || QThread::currentThread() != thread())
        return;
    m_children_loaded = true;
    _insert_children(0, m_mount.load()->make_children(m_inventory_id));
}

std::unique_lock<QMutex> ProductsModelNode::_lock() const
{
    while (auto* mount = m_mount.load())
    {
        std::unique_lock lock(mount->content_mutex);
        if (m_mount.load() == mount)
            return lock;
    }
    return {};
}

QString ProductsModelNode::display_name() const
{
    const auto lock = _lock();
    return m_display_name.isEmpty() ? objectName() : m_display_name;
}

void ProductsModelNode::set_display_name(const QString& display_name)
{
    const auto lock = _lock();
    m_display_name = display_name;
}

QString ProductsModelNode::provider() const
{
    const auto lock = _lock();
    return m_provider;
}

template <typename T>
T ProductsModelNode::_content(const T& member) const
{
    const auto lock = _lock();
    if (lock && !m_content_loaded)
    {
        const auto content = m_mount.load()->content(m_inventory_id, m_node_type == ProductsModelNodeType::PARAMETER);
        _set_content(content.metadata, content.type);
        m_content_loaded = true;
    }
    return member;
}

QString ProductsModelNode::tooltip() const
{
    return _content(m_tooltip);
}

QString ProductsModelNode::raw_text() const
{
    return _content(m_raw_text);
}

QMap<QString, QVariant> ProductsModelNode::metadata() const
{
    return _content(m_metadata);
}

QVariant ProductsModelNode::metadata(const QString& key) const
{
    return metadata().value(key);
}

ParameterType ProductsModelNode::parameter_type() const
{
    return _content(m_parameter_type);
}

void ProductsModelNode::_insert_children(int row, const QList<ProductsModelNode*>& children)
{
    for (int i = 0; i < children.size(); ++i)
    {
        m_children.insert(row + i, children[i]);
        children[i]->setParent(this);
    }
    for (int i = row; i < m_children.size(); ++i)
        m_children[i]->m_row = i;
}

void ProductsModelNode::_set_content(const QMap<QString, QVariant>& metadata, ParameterType parameter_type) const
{
    m_metadata = metadata;
    m_parameter_type = parameter_type;
    const auto description = describe_product(name(), metadata);
    m_tooltip = description.tooltip;
    m_raw_text = description.raw_text;
}

ProductDescription describe_product(const QString& name, const QMap<QString, QVariant>& metadata)
{
    ProductDescription description { "<h3>" + name + "</h3>", name };
    for (const auto& [key, value] : metadata.asKeyValueRange())
    {
        const auto text = value.toString();
        description.tooltip.append("<br/><b>" + key + ":</b> " + text);
        description.raw_text.append(' ' + key + ": " + text);
    }
    return description;
}

// No silent same-name replacement here: structural changes on a node that is
// already in the ProductsModel must be announced through the model
// (begin/endRemoveRows) — _insert_node handles the re-publish case.
bool ProductsModelNode::add_child(ProductsModelNode* child)
{
    sqp::require_object(child, "add_child: child");
    // Qt refuses to parent across threads, which would leave the child listed but unowned.
    if (child->thread() != thread())
    {
        qWarning() << "ProductsModelNode::add_child: refusing" << child->name()
                   << "- it lives in another thread than" << name();
        return false;
    }
    child->m_row = m_children.size();
    m_children.append(child);
    child->setParent(this);
    return true;
}

QStringList ProductsModelNode::path()
{
    QStringList path;
    ProductsModelNode* node = this;
    while (node != nullptr)
    {
        path.prepend(node->objectName());
        node = node->parent_node();
    }
    return path;
}

void ProductsModelNode::set_icon(const QString& name)
{
    if (m_icon == name)
        return;
    m_icon = name;
    // Published nodes hang under the model's root node, whose QObject parent is the model.
    if (auto* model = qobject_cast<ProductsModel*>(_root_node()->parent()))
        model->node_data_changed(this, { Qt::DecorationRole });
}

const QIcon& ProductsModelNode::icon()
{
    return Icons::get_icon(m_icon);
}

void ProductsModelNode::set_tooltip(const QString& tooltip)
{
    _content(m_tooltip); // a first read would replace it
    const auto lock = _lock();
    m_tooltip = tooltip;
}

