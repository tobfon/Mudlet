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

#include "GroupedTest.h"
#include <TMapOverlays.h>

#include <QtTest/QtTest>

// TMapOverlays is pure data: what scripts lay over an area's view, kept per area
class TMapOverlaysTest : public QObject
{
    Q_OBJECT

    static TMapOverlays::Item box(const QString& id, const QRectF& rect, const int z = 0)
    {
        TMapOverlays::Item item;
        item.id = id;
        item.rect = rect;
        item.z = z;
        return item;
    }

private slots:
    void setItemReplacesTheSameId()
    {
        TMapOverlays overlays;
        overlays.setItem(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.setItem(1, box(QStringLiteral("b"), QRectF(2, 0, 1, 1)));
        TMapOverlays::Item moved = box(QStringLiteral("a"), QRectF(5, 5, 1, 1));
        moved.text = QStringLiteral("moved");
        overlays.setItem(1, moved);

        const QList<TMapOverlays::Item>& items = overlays.items(1);
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).id, QStringLiteral("a"));
        QCOMPARE(items.at(0).text, QStringLiteral("moved"));
        QCOMPARE(items.at(0).rect, QRectF(5, 5, 1, 1));
    }

    void areasAreKeptApart()
    {
        TMapOverlays overlays;
        overlays.setItem(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.setItem(2, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        QVERIFY(overlays.removeItem(1, QStringLiteral("a")));
        QVERIFY(overlays.items(1).isEmpty());
        QCOMPARE(overlays.items(2).size(), 1);
        QVERIFY(!overlays.removeItem(1, QStringLiteral("a")));
        QVERIFY(!overlays.removeItem(3, QStringLiteral("a")));
        QVERIFY(overlays.items(3).isEmpty());
    }

    void itemAtFindsTheTopmostOnTheLevel()
    {
        TMapOverlays overlays;
        overlays.setItem(1, box(QStringLiteral("under"), QRectF(0, 0, 2, 2)));
        overlays.setItem(1, box(QStringLiteral("over"), QRectF(1, 1, 2, 2)));
        overlays.setItem(1, box(QStringLiteral("upstairs"), QRectF(0, 0, 4, 4), 1));

        QCOMPARE(overlays.itemAt(1, 0, QPointF(1.5, 1.5)), 1);
        QCOMPARE(overlays.itemAt(1, 0, QPointF(0.5, 0.5)), 0);
        QCOMPARE(overlays.itemAt(1, 0, QPointF(3.5, 3.5)), -1);
        QCOMPARE(overlays.itemAt(1, 1, QPointF(3.5, 3.5)), 2);
        QCOMPARE(overlays.itemAt(2, 0, QPointF(1.5, 1.5)), -1);
    }

    void clearItemsTakesOneAreaOrAll()
    {
        TMapOverlays overlays;
        overlays.setItem(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.setItem(2, box(QStringLiteral("b"), QRectF(0, 0, 1, 1)));
        overlays.clearItems(1);
        QVERIFY(overlays.items(1).isEmpty());
        QCOMPARE(overlays.items(2).size(), 1);
        overlays.clearItems(std::nullopt);
        QVERIFY(overlays.items(2).isEmpty());
    }

    void aPartIsKeptUntilCleared()
    {
        TMapOverlays overlays;
        QVERIFY(overlays.part(1).rooms.isEmpty());
        overlays.setPart(1, {{10, 11, 12}, QStringLiteral("north half")});
        QCOMPARE(overlays.part(1).rooms, QSet<int>({10, 11, 12}));
        QCOMPARE(overlays.part(1).caption, QStringLiteral("north half"));
        QVERIFY(overlays.part(2).rooms.isEmpty());
        overlays.clearPart(1);
        QVERIFY(overlays.part(1).rooms.isEmpty());
        QVERIFY(overlays.part(1).caption.isEmpty());
    }

    // A deleted area's items and part must not reach a later area given the same id
    void forgetAreaAndClearDropItemsAndParts()
    {
        TMapOverlays overlays;
        overlays.setItem(1, box(QStringLiteral("a"), QRectF(0, 0, 1, 1)));
        overlays.setPart(1, {{10}, QString()});
        overlays.setItem(2, box(QStringLiteral("b"), QRectF(0, 0, 1, 1)));
        overlays.setPart(2, {{20}, QString()});

        overlays.forgetArea(1);
        QVERIFY(overlays.items(1).isEmpty());
        QVERIFY(overlays.part(1).rooms.isEmpty());
        QCOMPARE(overlays.items(2).size(), 1);
        QCOMPARE(overlays.part(2).rooms, QSet<int>({20}));

        overlays.clear();
        QVERIFY(overlays.items(2).isEmpty());
        QVERIFY(overlays.part(2).rooms.isEmpty());
    }
};

MUDLET_GROUPED_TEST_GUILESS_MAIN(TMapOverlaysTest)

#include "TMapOverlaysTest.moc"
