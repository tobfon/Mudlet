#ifndef MUDLET_TMAPOVERLAYS_H
#define MUDLET_TMAPOVERLAYS_H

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

#include <QColor>
#include <QHash>
#include <QList>
#include <QPolygonF>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

/*
 * What scripts lay over an area's 2D view, none of it saved with the map:
 * - overlay items: boxes with text and lines, drawn scaled with the map, lit on hover and clickable, but never
 *   selected or moved; a click raises sysMapOverlayClicked, a right-click offers the item's menu entries;
 * - a part: the rooms of the area the view shows, the others left undrawn and unclickable, with a caption.
 * Which items and parts there are is the script's business; rooms keep their area throughout.
 */
class TMapOverlays
{
public:
    struct Item
    {
        QString id;
        int z = 0;
        // Room units, y northward as room coordinates are
        QRectF rect;
        QString text;
        QString tooltip;
        QColor fill{40, 90, 170};
        QColor border{130, 165, 225};
        QColor textColor{Qt::white};
        QColor lineColor{150, 175, 220, 200};
        bool dashed = false;
        // Polylines in room units, drawn under every item
        QList<QPolygonF> lines;
        QStringList menu;
    };

    struct Part
    {
        QSet<int> rooms;
        QString caption;
    };

    void setItem(int areaId, const Item& item);
    bool removeItem(int areaId, const QString& id);
    // All areas' items when areaId is nullopt
    void clearItems(std::optional<int> areaId);
    const QList<Item>& items(int areaId) const;
    // The topmost item on that level at the point, or -1
    int itemAt(int areaId, int z, const QPointF& mapPoint) const;

    void setPart(int areaId, const Part& part) { mParts.insert(areaId, part); }
    void clearPart(int areaId) { mParts.remove(areaId); }
    // Empty rooms: the area is shown whole
    Part part(int areaId) const { return mParts.value(areaId); }

    // When the area is deleted, and for every area when the map is cleared or another loaded
    void forgetArea(int areaId);
    void clear();

private:
    QHash<int, QList<Item>> mItems;
    QHash<int, Part> mParts;
};

#endif // MUDLET_TMAPOVERLAYS_H
