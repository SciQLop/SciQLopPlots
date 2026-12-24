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
#include <functional>
#include <magic_enum/magic_enum.hpp>
#include <optional>

namespace
{
using namespace inventory_rules;

const QStringList PRODUCT_KINDS { "ParameterIndex", "TemplatedParameterIndex", "VirtualProduct" };
const QStringList HIDDEN_KINDS { "CatalogIndex", "TimetableIndex", "ComponentIndex", "ArgumentListIndex",
                                 "ArgumentIndex" };
//! They load on first use.
const QStringList LAZY_KINDS { "HapiServerIndex", "HapiDatasetIndex" };
//! Time series of positions, which carry no description of their components.
const QStringList TRAJECTORY_PROVIDERS { "ssc", "UiowaEphTool", "cdpp3dview" };
const char* const PARAMETER_TYPE = "_parameter_type";
const char* const DISPLAY_NAME = "_display_name";
//! 3x3 matrices, read for frame rotations: nothing to plot.
const QString TRANSFORMS = "cdpp3dview/Transforms/";

//! A product of an archive has an id there; what others publish is only what its metadata tells.
bool is_of_an_archive(const InventoryReader& inventory, NodeId node)
{
    return !inventory.text(node, INV_TEXT_UID).isEmpty();
}

QString description(const InventoryReader& inventory, NodeId node)
{
    const auto text = inventory.metadata(node, "desc").toString();
    return text.isEmpty() ? inventory.metadata(node, "description").toString() : text;
}

//! Descriptions of the folders above \a node, top first, up to its archive, left out.
QString instrument_description(const InventoryReader& inventory, NodeId node)
{
    QStringList descriptions;
    for (auto folder = inventory.parent(node);
         folder != InventoryReader::root && !is_archive(inventory, folder); folder = inventory.parent(folder))
        if (const auto text = description(inventory, folder); !text.isEmpty())
            descriptions.prepend(text);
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

QStringList amda_components(const InventoryReader& inventory, NodeId node)
{
    QStringList names;
    for (const auto child : inventory.children(node))
        if (inventory.text(child, INV_TEXT_KIND) == QLatin1String("ComponentIndex"))
            names.append(inventory.text(child, INV_TEXT_NAME));
    return names;
}

//! One metadata value of a product: from its metadata when already read, else from the inventory.
using Lookup = std::function<QVariant(const char* key)>;

QStringList components(const InventoryReader& inventory, NodeId node, const QString& provider, const Lookup& metadata)
{
    const QStringList itself { inventory.text(node, INV_TEXT_NAME) };
    if (provider == QLatin1String("amda"))
    {
        if (const auto names = amda_components(inventory, node); !names.isEmpty())
            return names;
        if (metadata("display_type").toString().toLower() == QLatin1String("timeseries"))
            return itself;
    }
    const auto labels = metadata("LABL_PTR_1");
    if (labels.typeId() == QMetaType::QString)
        return python_string_list(labels.toString()).value_or(labels.toString().split(','));
    if (labels.isValid() && labels.canConvert<QStringList>())
        return labels.toStringList();
    if (const auto axis = metadata("LABLAXIS"); axis.typeId() == QMetaType::QString)
        return axis.toString().startsWith('[') ? axis.toString().split(',') : QStringList { axis.toString() };
    if (TRAJECTORY_PROVIDERS.contains(provider))
        return { "x", "y", "z" };
    return itself;
}

//! The type the product declares, else what its display type and components tell.
ParameterType parameter_type(const Lookup& metadata, qsizetype component_count)
{
    if (const auto declared = metadata(PARAMETER_TYPE).toString().toStdString(); !declared.empty())
        return magic_enum::enum_cast<ParameterType>(declared).value_or(ParameterType::NotAParameter);
    auto display = metadata("display_type");
    if (!display.isValid())
        display = metadata("DISPLAY_TYPE");
    if (display.toString().trimmed().startsWith("spectrogram", Qt::CaseInsensitive))
        return ParameterType::Spectrogram;
    if (component_count <= 1)
        return ParameterType::Scalar;
    return component_count == 3 ? ParameterType::Vector : ParameterType::Multicomponents;
}
}

namespace inventory_rules
{
bool is_product(const InventoryReader& inventory, NodeId node)
{
    return PRODUCT_KINDS.contains(inventory.text(node, INV_TEXT_KIND));
}

bool is_archive(const InventoryReader& inventory, NodeId node)
{
    const auto provider = inventory.text(node, INV_TEXT_PROVIDER);
    return !provider.isEmpty() && inventory.text(node, INV_TEXT_UID) == provider && !is_product(inventory, node);
}

QString speasy_id(const InventoryReader& inventory, NodeId node)
{
    return inventory.text(node, INV_TEXT_PROVIDER) + '/' + inventory.text(node, INV_TEXT_UID);
}

bool is_unloaded(const InventoryReader& inventory, NodeId node)
{
    return LAZY_KINDS.contains(inventory.text(node, INV_TEXT_KIND))
        && !inventory.metadata(node, "hapi_loaded").toBool();
}

bool is_visible(const InventoryReader& inventory, NodeId node)
{
    const auto kind = inventory.text(node, INV_TEXT_KIND);
    if (PRODUCT_KINDS.contains(kind))
        return !speasy_id(inventory, node).startsWith(TRANSFORMS);
    if (HIDDEN_KINDS.contains(kind))
        return false;
    const auto children = inventory.children(node);
    return std::any_of(children.begin(), children.end(),
                       [&](NodeId child) { return is_visible(inventory, child); })
        || is_unloaded(inventory, node);
}

QList<NodeId> visible_children(const InventoryReader& inventory, NodeId node)
{
    auto children = inventory.children(node);
    children.removeIf([&](NodeId child) { return !is_visible(inventory, child); });
    return children;
}

QString shown_name(const InventoryReader& inventory, NodeId node)
{
    return inventory.text(node, is_archive(inventory, node) ? INV_TEXT_KEY : INV_TEXT_DISPLAY);
}

QString label(const InventoryReader& inventory, NodeId node)
{
    return inventory.metadata(node, DISPLAY_NAME).toString();
}

QString provider(const InventoryReader& inventory, NodeId node)
{
    return inventory.text(node, INV_TEXT_PROVIDER);
}

void for_each_product(const InventoryReader& inventory, NodeId folder,
                      const std::function<void(NodeId, NodeId)>& visit)
{
    for (const auto child : inventory.children(folder))
    {
        const auto kind = inventory.text(child, INV_TEXT_KIND);
        if (PRODUCT_KINDS.contains(kind))
        {
            if (is_visible(inventory, child))
                visit(child, folder);
        }
        else if (!HIDDEN_KINDS.contains(kind))
            for_each_product(inventory, child, visit);
    }
}

Content product_content(const InventoryReader& inventory, NodeId node)
{
    Content content { inventory.metadata(node) };
    auto& metadata = content.metadata;
    const Lookup lookup = [&metadata](const char* key) { return metadata.value(QLatin1String(key)); };
    if (!is_of_an_archive(inventory, node))
    {
        content.type = parameter_type(lookup, metadata.value("components").toStringList().size());
        metadata.removeIf([](const auto& item) { return item.key().startsWith('_'); });
        return content;
    }
    metadata.removeIf([](const auto& item) { return item.key().startsWith('_'); });
    const auto provider = inventory.text(node, INV_TEXT_PROVIDER);
    const auto names = components(inventory, node, provider, lookup);
    content.type = parameter_type(lookup, names.size());
    metadata["uid"] = inventory.text(node, INV_TEXT_UID);
    metadata["components"] = names;
    metadata["provider"] = provider;
    metadata["speasy_id"] = metadata["stable_id"] = speasy_id(inventory, node);
    if (const auto text = instrument_description(inventory, node); !text.isEmpty())
        metadata["instrument_description"] = text;
    return content;
}

const QStringList& computed_fields()
{
    static const QStringList fields { "components", "uid", "speasy_id", "stable_id", "instrument_description" };
    return fields;
}

QString field_value(const InventoryReader& inventory, NodeId node, const QString& field)
{
    const Lookup lookup = [&](const char* key) { return inventory.metadata(node, key); };
    const bool of_an_archive = is_of_an_archive(inventory, node);
    const auto names = [&]
    {
        return of_an_archive ? components(inventory, node, provider(inventory, node), lookup)
                             : lookup("components").toStringList();
    };
    if (field == QLatin1String("provider"))
        return provider(inventory, node);
    if (field == QLatin1String("type"))
    {
        const auto name = magic_enum::enum_name(parameter_type(lookup, names().size()));
        return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
    }
    if (!of_an_archive)
        return inventory.metadata(node, field.toUtf8()).toString();
    if (field == QLatin1String("components"))
        return QVariant(names()).toString();
    if (field == QLatin1String("uid"))
        return inventory.text(node, INV_TEXT_UID);
    if (field == QLatin1String("speasy_id") || field == QLatin1String("stable_id"))
        return speasy_id(inventory, node);
    if (field == QLatin1String("instrument_description"))
        return instrument_description(inventory, node);
    return inventory.metadata(node, field.toUtf8()).toString();
}

Content folder_content(const InventoryReader& inventory, NodeId node)
{
    const auto text = description(inventory, node);
    return text.isEmpty() ? Content {} : Content { { { "description", text } } };
}
}
