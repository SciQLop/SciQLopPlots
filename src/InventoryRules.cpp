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
#include "SciQLopPlots/Products/InventoryRules.hpp"
#include <algorithm>
#include <optional>

namespace
{
using namespace inventory_rules;

const QStringList PRODUCT_KINDS { "ParameterIndex", "TemplatedParameterIndex" };
const QStringList HIDDEN_KINDS { "CatalogIndex", "TimetableIndex", "ComponentIndex", "ArgumentListIndex",
                                 "ArgumentIndex" };
//! Time series of positions, which carry no description of their components.
const QStringList TRAJECTORY_PROVIDERS { "ssc", "UiowaEphTool", "cdpp3dview" };
//! 3x3 matrices, read for frame rotations: nothing to plot.
const QString TRANSFORMS = "cdpp3dview/Transforms/";

QString speasy_id(const InventoryConnection& inventory, NodeId node)
{
    return inventory.text(node, INV_TEXT_PROVIDER) + '/' + inventory.text(node, INV_TEXT_UID);
}

QString description(const QMap<QString, QVariant>& metadata)
{
    const auto text = metadata.value("desc").toString();
    return text.isEmpty() ? metadata.value("description").toString() : text;
}

//! Descriptions of the folders above \a node, top first. The archive itself is left out.
QString instrument_description(const InventoryConnection& inventory, NodeId node)
{
    QStringList descriptions;
    for (auto folder = inventory.parent(node); folder != InventoryConnection::root;)
    {
        const auto above = inventory.parent(folder);
        if (above != InventoryConnection::root)
            if (const auto text = description(inventory.metadata(folder)); !text.isEmpty())
                descriptions.prepend(text);
        folder = above;
    }
    QString joined;
    for (const auto& text : std::as_const(descriptions))
        joined = (joined + ' ' + text).trimmed();
    return joined;
}

//! "['Bx', 'By']" as Python reads it; nothing when \a text is no list of quoted strings.
std::optional<QStringList> python_string_list(const QString& text)
{
    auto body = text.trimmed();
    if ((body.startsWith('[') && body.endsWith(']')) || (body.startsWith('(') && body.endsWith(')')))
        body = body.mid(1, body.size() - 2).trimmed();
    QStringList items;
    qsizetype i = 0;
    while (i < body.size())
    {
        const auto quote = body[i];
        if (quote != '\'' && quote != '"')
            return std::nullopt;
        QString item;
        for (++i; i < body.size() && body[i] != quote; ++i)
        {
            if (body[i] == '\\' && i + 1 < body.size())
                ++i;
            item += body[i];
        }
        if (i++ >= body.size())
            return std::nullopt;
        items.append(item);
        while (i < body.size() && body[i].isSpace())
            ++i;
        if (i < body.size() && body[i++] != ',')
            return std::nullopt;
        while (i < body.size() && body[i].isSpace())
            ++i;
    }
    return items;
}

QStringList amda_components(const InventoryConnection& inventory, NodeId node)
{
    QStringList names;
    for (const auto child : inventory.children(node))
        if (inventory.text(child, INV_TEXT_KIND) == QLatin1String("ComponentIndex"))
            names.append(inventory.text(child, INV_TEXT_NAME));
    return names;
}

QStringList components(const InventoryConnection& inventory, NodeId node, const QString& provider,
                       const QMap<QString, QVariant>& metadata)
{
    const QStringList itself { inventory.text(node, INV_TEXT_NAME) };
    if (provider == QLatin1String("amda"))
    {
        if (const auto names = amda_components(inventory, node); !names.isEmpty())
            return names;
        if (metadata.value("display_type").toString().toLower() == QLatin1String("timeseries"))
            return itself;
    }
    const auto labels = metadata.value("LABL_PTR_1");
    if (labels.typeId() == QMetaType::QString)
        return python_string_list(labels.toString()).value_or(labels.toString().split(','));
    if (labels.isValid() && labels.canConvert<QStringList>())
        return labels.toStringList();
    if (const auto axis = metadata.value("LABLAXIS"); axis.typeId() == QMetaType::QString)
        return axis.toString().startsWith('[') ? axis.toString().split(',') : QStringList { axis.toString() };
    if (TRAJECTORY_PROVIDERS.contains(provider))
        return { "x", "y", "z" };
    return itself;
}

ParameterType parameter_type(const QMap<QString, QVariant>& metadata, qsizetype component_count)
{
    const auto display = metadata.contains("display_type") ? metadata["display_type"] : metadata.value("DISPLAY_TYPE");
    if (display.toString().trimmed().startsWith("spectrogram", Qt::CaseInsensitive))
        return ParameterType::Spectrogram;
    if (component_count <= 1)
        return ParameterType::Scalar;
    return component_count == 3 ? ParameterType::Vector : ParameterType::Multicomponents;
}
}

namespace inventory_rules
{
bool is_product(const InventoryConnection& inventory, NodeId node)
{
    return PRODUCT_KINDS.contains(inventory.text(node, INV_TEXT_KIND));
}

bool is_visible(const InventoryConnection& inventory, NodeId node)
{
    const auto kind = inventory.text(node, INV_TEXT_KIND);
    if (PRODUCT_KINDS.contains(kind))
        return !speasy_id(inventory, node).startsWith(TRANSFORMS);
    if (HIDDEN_KINDS.contains(kind))
        return false;
    const auto children = inventory.children(node);
    return std::any_of(children.begin(), children.end(),
                       [&](NodeId child) { return is_visible(inventory, child); });
}

QList<NodeId> visible_children(const InventoryConnection& inventory, NodeId node)
{
    auto children = inventory.children(node);
    children.removeIf([&](NodeId child) { return !is_visible(inventory, child); });
    return children;
}

Content product_content(const InventoryConnection& inventory, NodeId node)
{
    Content content { inventory.metadata(node) };
    auto& metadata = content.metadata;
    metadata.removeIf([](const auto& item) { return item.key().startsWith('_'); });
    const auto provider = inventory.text(node, INV_TEXT_PROVIDER);
    const auto names = components(inventory, node, provider, metadata);
    content.type = parameter_type(metadata, names.size());
    metadata["uid"] = inventory.text(node, INV_TEXT_UID);
    metadata["components"] = names;
    metadata["provider"] = provider;
    metadata["speasy_id"] = metadata["stable_id"] = speasy_id(inventory, node);
    if (const auto text = instrument_description(inventory, node); !text.isEmpty())
        metadata["instrument_description"] = text;
    return content;
}

Content folder_content(const InventoryConnection& inventory, NodeId node)
{
    const auto text = description(inventory.metadata(node));
    return text.isEmpty() ? Content {} : Content { { { "description", text } } };
}
}
