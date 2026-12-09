#ifndef MUDLET_TGLOWEFFECT_H
#define MUDLET_TGLOWEFFECT_H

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
 ***************************************************************************/

#include <QGraphicsEffect>

// A bloom for a widget: its bright parts glow softly in their own colours, as the GPU console's
// bloom does for the text. Drawn on the CPU each time the widget is.
class TGlowEffect : public QGraphicsEffect
{
    Q_OBJECT

public:
    explicit TGlowEffect(QObject* parent = nullptr);

    // How much glow is added: 1 as the console's "bloom", 0 none
    void setStrength(qreal strength);
    qreal strength() const { return mStrength; }
    QRectF boundingRectFor(const QRectF& rect) const override;

protected:
    void draw(QPainter* painter) override;

private:
    qreal mStrength = 1.0;
};

#endif // MUDLET_TGLOWEFFECT_H
