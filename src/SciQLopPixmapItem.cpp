/*------------------------------------------------------------------------------
-- This file is a part of the SciQLop Software
-- Copyright (C) 2025, Plasma Physics Laboratory - CNRS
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
#include "SciQLopPlots/Items/SciQLopPixmapItem.hpp"

#include <cmath>

// Not QCPItemPixmap::draw: it flips the image when bottomRight is above topLeft, which is where a
// rectangle in data units has it on an axis that goes up.
void impl::PixmapItem::draw(QCPPainter* painter)
{
    const QRectF target = getFinalRect();
    const auto pen = mainPen();
    const double margin = pen.style() == Qt::NoPen ? 0. : std::ceil(pen.widthF());
    // Only the visible part is scaled, so a deep zoom costs no more than the plot area.
    const QRectF visible = target & QRectF(clipRect());
    if (!visible.isEmpty() && !mPixmap.isNull())
    {
        const double sx = mPixmap.width() / target.width();
        const double sy = mPixmap.height() / target.height();
        const QRectF source((visible.left() - target.left()) * sx, (visible.top() - target.top()) * sy,
                            visible.width() * sx, visible.height() * sy);
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(visible, mPixmap, source);
        painter->restore();
    }
    if (margin > 0.
        && target.adjusted(-margin, -margin, margin, margin).intersects(QRectF(clipRect())))
    {
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(target);
    }
}

void impl::PixmapItem::move(double dx, double dy)
{
    this->topLeft->setPixelPosition({ this->topLeft->pixelPosition().x() + dx, this->topLeft->pixelPosition().y() + dy });
    this->bottomRight->setPixelPosition({ this->bottomRight->pixelPosition().x() + dx, this->bottomRight->pixelPosition().y() + dy });
    this->replot();
    emit moved(this->topLeft->coords().x(), this->topLeft->coords().y());
}

