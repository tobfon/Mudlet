/***************************************************************************
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

#pragma once

#include "T2DMap.h"

#include <QString>

// Clicks on TMapOverlays items, handed to scripts as events: sysMapOverlayClicked(id, "left" | "double", areaId)
// and sysMapOverlayMenu(id, entry, areaId). A click waits out the double click interval so a double click raises
// only "double".
class MapOverlayHandler : public T2DMap::IInteractionHandler
{
public:
    explicit MapOverlayHandler(T2DMap& mapWidget);

    bool matches(const T2DMap::MapInteractionContext& context) const override;
    bool handle(T2DMap::MapInteractionContext& context) override;
    // True if the double click was on an item
    bool handleDoubleClick(const QPoint& widgetPosition);
    // From hover events, which need no mouse tracking: lights the item under the pointer, a hand cursor and its tooltip
    void hover(const QPoint& widgetPosition);
    void leave();
    // The id of the item lit in this view's area, empty for none
    QString hoveredId() const;

private:
    int itemAt(const QPoint& widgetPosition) const;
    void raise(const QString& eventName, const QString& id, const QString& detail, int areaId);
    void showMenu(int index, const QPoint& widgetPosition);

    T2DMap& mMapWidget;
    // Counts clicks, so a click's delayed event is dropped once a double click follows it
    int mClickSerial = 0;
    bool mCursorSet = false;
    // Per view, as two views may show the same area; by id, as a script may rebuild its items at any time
    QString mHoveredId;
    int mHoveredArea = -1;
};
