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

#include "TMapOverlays.h"

void TMapOverlays::setItem(const int areaId, const Item& item)
{
    QList<Item>& list = mItems[areaId];
    for (Item& existing : list) {
        if (existing.id == item.id) {
            existing = item;
            return;
        }
    }
    list.append(item);
}

bool TMapOverlays::removeItem(const int areaId, const QString& id)
{
    auto it = mItems.find(areaId);
    if (it == mItems.end()) {
        return false;
    }
    return it->removeIf([&id](const Item& item) {
        return item.id == id;
    }) > 0;
}

void TMapOverlays::clearItems(const std::optional<int> areaId)
{
    if (areaId) {
        mItems.remove(*areaId);
    } else {
        mItems.clear();
    }
}

void TMapOverlays::forgetArea(const int areaId)
{
    mItems.remove(areaId);
    mParts.remove(areaId);
}

void TMapOverlays::clear()
{
    mItems.clear();
    mParts.clear();
}

const QList<TMapOverlays::Item>& TMapOverlays::items(const int areaId) const
{
    static const QList<Item> cNone;
    auto it = mItems.constFind(areaId);
    return it == mItems.cend() ? cNone : it.value();
}

int TMapOverlays::itemAt(const int areaId, const int z, const QPointF& mapPoint) const
{
    const QList<Item>& list = items(areaId);
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).z == z && list.at(i).rect.contains(mapPoint)) {
            return i;
        }
    }
    return -1;
}
