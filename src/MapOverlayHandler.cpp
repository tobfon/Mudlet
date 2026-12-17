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

#include "MapOverlayHandler.h"

#include "Host.h"
#include "TEvent.h"
#include "TMap.h"
#include "TMapOverlays.h"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>
#include <QToolTip>

MapOverlayHandler::MapOverlayHandler(T2DMap& mapWidget)
: mMapWidget(mapWidget)
{
}

int MapOverlayHandler::itemAt(const QPoint& widgetPosition) const
{
    TMap* pMap = mMapWidget.mpMap;
    if (!pMap || !pMap->mapOverlays()) {
        return -1;
    }
    const auto mapPoint = mMapWidget.mapPointAt(widgetPosition);
    return mapPoint ? pMap->mapOverlays()->itemAt(mMapWidget.mAreaID, mMapWidget.mMapCenterZ, *mapPoint) : -1;
}

void MapOverlayHandler::raise(const QString& eventName, const QString& id, const QString& detail, const int areaId)
{
    if (!mMapWidget.mpHost) {
        return;
    }
    TEvent event{};
    event.mArgumentList << eventName << id << detail << QString::number(areaId);
    event.mArgumentTypeList << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_STRING << ARGUMENT_TYPE_NUMBER;
    mMapWidget.mpHost->raiseEvent(event);
}

bool MapOverlayHandler::matches(const T2DMap::MapInteractionContext& context) const
{
    if (!context.event || context.isDialogLocked || context.isCustomLineDrawing || context.isRoomBeingMoved || context.isSizingLabel || context.isMoveLabelActive) {
        return false;
    }
    const QEvent::Type type = context.event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease) {
        return false;
    }
    if (context.button != Qt::LeftButton && context.button != Qt::RightButton) {
        return false;
    }
    const int index = itemAt(context.widgetPosition);
    if (index < 0) {
        return false;
    }
    // An item without menu entries leaves the right button to the map's own menu
    return context.button == Qt::LeftButton || !mMapWidget.mpMap->mapOverlays()->items(mMapWidget.mAreaID).at(index).menu.isEmpty();
}

bool MapOverlayHandler::handle(T2DMap::MapInteractionContext& context)
{
    const int index = itemAt(context.widgetPosition);
    if (index < 0) {
        return false;
    }
    const QEvent::Type type = context.event->type();
    if (context.button == Qt::RightButton) {
        if (type == QEvent::MouseButtonRelease) {
            showMenu(index, context.widgetPosition);
        }
        return true;
    }
    if (type != QEvent::MouseButtonPress) {
        return true;
    }
    const int serial = ++mClickSerial;
    const QString id = mMapWidget.mpMap->mapOverlays()->items(mMapWidget.mAreaID).at(index).id;
    const int areaId = mMapWidget.mAreaID;
    QPointer<T2DMap> map(&mMapWidget);
    QTimer::singleShot(QApplication::doubleClickInterval(), &mMapWidget, [this, map, serial, id, areaId]() {
        if (map && serial == mClickSerial) {
            raise(qsl("sysMapOverlayClicked"), id, qsl("left"), areaId);
        }
    });
    return true;
}

bool MapOverlayHandler::handleDoubleClick(const QPoint& widgetPosition)
{
    const int index = itemAt(widgetPosition);
    if (index < 0) {
        return false;
    }
    ++mClickSerial;
    raise(qsl("sysMapOverlayClicked"), mMapWidget.mpMap->mapOverlays()->items(mMapWidget.mAreaID).at(index).id, qsl("double"), mMapWidget.mAreaID);
    return true;
}

void MapOverlayHandler::hover(const QPoint& widgetPosition)
{
    TMap* pMap = mMapWidget.mpMap;
    if (!pMap || !pMap->mapOverlays()) {
        return;
    }
    // Not during a drag or while a room or label is being moved: those own the cursor
    const bool busy = QApplication::mouseButtons() != Qt::NoButton || mMapWidget.mRoomBeingMoved || mMapWidget.mMoveLabel;
    const int index = busy ? -1 : itemAt(widgetPosition);
    if (index < 0) {
        leave();
        return;
    }
    const TMapOverlays::Item& item = pMap->mapOverlays()->items(mMapWidget.mAreaID).at(index);
    if (item.id == mHoveredId && mMapWidget.mAreaID == mHoveredArea) {
        return;
    }
    mHoveredId = item.id;
    mHoveredArea = mMapWidget.mAreaID;
    mMapWidget.setCursor(Qt::PointingHandCursor);
    mCursorSet = true;
    if (item.tooltip.isEmpty()) {
        QToolTip::hideText();
    } else {
        QToolTip::showText(mMapWidget.mapToGlobal(widgetPosition), item.tooltip, &mMapWidget);
    }
    mMapWidget.update();
}

void MapOverlayHandler::leave()
{
    if (mCursorSet) {
        mMapWidget.unsetCursor();
        mCursorSet = false;
    }
    if (mHoveredId.isEmpty()) {
        return;
    }
    QToolTip::hideText();
    mHoveredId.clear();
    mHoveredArea = -1;
    mMapWidget.update();
}

QString MapOverlayHandler::hoveredId() const
{
    return mHoveredArea == mMapWidget.mAreaID ? mHoveredId : QString();
}

void MapOverlayHandler::showMenu(const int index, const QPoint& widgetPosition)
{
    const TMapOverlays::Item& item = mMapWidget.mpMap->mapOverlays()->items(mMapWidget.mAreaID).at(index);
    if (item.menu.isEmpty()) {
        return;
    }
    auto* popup = new QMenu(&mMapWidget);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    mMapWidget.registerContextMenu(popup);
    const QString id = item.id;
    const int areaId = mMapWidget.mAreaID;
    for (const QString& entry : item.menu) {
        if (entry.isEmpty()) {
            popup->addSeparator();
            continue;
        }
        auto* action = popup->addAction(entry);
        QObject::connect(action, &QAction::triggered, &mMapWidget, [this, id, entry, areaId]() {
            raise(qsl("sysMapOverlayMenu"), id, entry, areaId);
        });
    }
    mMapWidget.mPopupMenu = true;
    popup->popup(mMapWidget.mapToGlobal(widgetPosition));
    mMapWidget.update();
}
