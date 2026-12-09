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

#include "TGlowEffect.h"

#include <QImage>
#include <QPainter>

#include <algorithm>
#include <vector>

namespace {
// Logical pixels the glow may reach past the widget's edge
constexpr qreal csmReach = 10.0;

// Each 4x4 block averaged into one pixel, weighed by its brightness as in the console's bloom:
// grey a haze, bright colours a halo. One pass over the source.
QImage glowSeed(const QImage& source)
{
    constexpr int block = 4;
    const int width = std::max(1, source.width() / block);
    const int height = std::max(1, source.height() / block);
    QImage seed(width, height, QImage::Format_ARGB32_Premultiplied);
    std::vector<int> sums(static_cast<size_t>(width) * 4);
    for (int y = 0; y < height; ++y) {
        std::fill(sums.begin(), sums.end(), 0);
        const int rows = std::min(block, source.height() - y * block);
        for (int r = 0; r < rows; ++r) {
            const auto* line = reinterpret_cast<const QRgb*>(source.constScanLine(y * block + r));
            for (int x = 0; x < width * block && x < source.width(); ++x) {
                const QRgb pixel = line[x];
                int* sum = &sums[static_cast<size_t>(x / block) * 4];
                sum[0] += qRed(pixel);
                sum[1] += qGreen(pixel);
                sum[2] += qBlue(pixel);
                sum[3] += qAlpha(pixel);
            }
        }
        const int count = std::max(1, rows * block);
        auto* out = reinterpret_cast<QRgb*>(seed.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const int* sum = &sums[static_cast<size_t>(x) * 4];
            const int red = sum[0] / count, green = sum[1] / count, blue = sum[2] / count, alpha = sum[3] / count;
            // smoothstep(0, 0.3, peak) in whole numbers
            const int t = std::min(255, std::max({red, green, blue}) * 255 / 77);
            const int weight = t * t * (3 * 255 - 2 * t) / (255 * 255);
            out[x] = qRgba(red * weight / 255, green * weight / 255, blue * weight / 255, alpha * weight / 255);
        }
    }
    return seed;
}
} // namespace

TGlowEffect::TGlowEffect(QObject* parent)
: QGraphicsEffect(parent)
{
}

void TGlowEffect::setStrength(qreal strength)
{
    strength = std::max(0.0, strength);
    if (strength != mStrength) {
        mStrength = strength;
        update();
    }
}

QRectF TGlowEffect::boundingRectFor(const QRectF& rect) const
{
    return rect.adjusted(-csmReach, -csmReach, csmReach, csmReach);
}

void TGlowEffect::draw(QPainter* painter)
{
    if (mStrength <= 0.0) {
        drawSource(painter);
        return;
    }
    QPoint offset;
    const QPixmap pixmap = sourcePixmap(Qt::DeviceCoordinates, &offset, QGraphicsEffect::PadToEffectiveBoundingRect);
    if (pixmap.isNull()) {
        return;
    }
    // Small copies grown back smoothly as they are drawn make a wide, soft blur for little work: a
    // close halo and a wider haze
    const QImage near = glowSeed(pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied));
    const QImage far = near.scaled(std::max(1, near.width() / 3), std::max(1, near.height() / 3), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const QRectF full(offset, QSizeF(pixmap.size()) / pixmap.devicePixelRatio());

    const QTransform restore = painter->worldTransform();
    const bool smooth = painter->testRenderHint(QPainter::SmoothPixmapTransform);
    painter->setWorldTransform(QTransform());
    painter->drawPixmap(offset, pixmap);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->setCompositionMode(QPainter::CompositionMode_Plus);
    painter->setOpacity(std::min(1.0, 0.45 * mStrength));
    painter->drawImage(full, near);
    painter->setOpacity(std::min(1.0, 0.35 * mStrength));
    painter->drawImage(full, far);
    painter->setOpacity(1.0);
    painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, smooth);
    painter->setWorldTransform(restore);
}
