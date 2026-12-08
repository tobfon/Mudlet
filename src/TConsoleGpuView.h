#ifndef MUDLET_TCONSOLEGPUVIEW_H
#define MUDLET_TCONSOLEGPUVIEW_H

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

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QRhiWidget>
#include <rhi/qshader.h>

#include <memory>
#include <vector>

class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiResourceUpdateBatch;
class QRhiTextureRenderTarget;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;

// Shows a console's cached screen through the GPU instead of copying it onto the
// widget. The texture mirrors the whole double-height ring the cached screen
// lives in, so a scroll only moves which rows are shown and a frame sends just
// the rows that were painted.
class TConsoleGpuView : public QRhiWidget
{
    Q_OBJECT

public:
    explicit TConsoleGpuView(QWidget* parent);
    ~TConsoleGpuView() override;

    // The window of the ring starting at ringTop now shows the frame; rows
    // firstRow to endRow of it (device rows) are the ones painted since the last.
    void present(const QImage& ring, int ringTop, int windowRows, int firstRow, int endRow, const QColor& clearColor);
    // As present(), but those rows come from a scratch image that the ring must
    // not keep: they are sent back from the ring with the next present().
    void presentTransient(const QImage& ring, const QImage& scratch, int ringTop, int windowRows, int firstRow, int endRow, const QColor& clearColor);
    // The ring moved rows within itself, before the frame about to be presented was painted.
    void moveRows(int from, int to, int rows);
    // Everything must be sent again.
    void invalidate() { mNeedsAll = true; }
    // Shown over the frame from device row top down, in place of the ring; a null image for none.
    void setOverlay(const QImage& image, int top);
    // The caret drawn at the prompt, in device pixels with y down, for the cursor shader; null for none.
    void setCursor(const QRectF& rect, const QColor& color, const QColor& textColor, const QColor& foreground, const QColor& background, bool focused);
    // The brightness of the picture behind the text, 0 to 1
    void setBackdropDim(float dim)
    {
        mBackdropDim = dim;
        update();
    }

protected:
    void initialize(QRhiCommandBuffer* cb) override;
    void render(QRhiCommandBuffer* cb) override;
    void releaseResources() override;

private:
    // Rows sent to ringRow, or with moveFrom set, rows moved there within the texture
    struct Upload
    {
        int ringRow;
        int rows;
        int width;
        int stride;
        QByteArray bytes;
        int moveFrom = -1;
    };
    void adopt(const QImage& ring, int ringTop, int windowRows, const QColor& clearColor);
    void queueRows(const QImage& source, int sourceRow, int ringRow, int rows);
    void bindRing();
    void ensureOffscreen(const QSize& size);
    void prepareBackdrop(const QSize& size, QRhiResourceUpdateBatch* batch);
    float now() const { return float(mClock.nsecsElapsed() / 1e9); }

    std::vector<Upload> mUploads;
    QSize mRingSize;
    int mRingTop = 0;
    int mWindowRows = 0;
    QColor mClearColor = Qt::black;
    bool mNeedsAll = true;
    // Ring rows holding a transient frame, which the next present() sends back
    int mTransientFirst = -1;
    int mTransientEnd = -1;
    QImage mOverlayImage;
    int mOverlayTop = 0;
    bool mOverlayDirty = false;

    std::unique_ptr<QRhiTexture> mRing;
    std::unique_ptr<QRhiTexture> mOverlay;
    // MUDLET_CONSOLE_IMAGE behind the text, scaled for mBackdropFor
    QImage mBackdropSource;
    std::unique_ptr<QRhiTexture> mBackdrop;
    QSize mBackdropFor;
    float mBackdropDim = 0.45f;
    // Holds moved rows on their way, as a copy within one texture must not overlap
    std::unique_ptr<QRhiTexture> mScratch;
    std::unique_ptr<QRhiSampler> mSampler;
    std::unique_ptr<QRhiBuffer> mUniforms;
    std::unique_ptr<QRhiShaderResourceBindings> mBindings;
    std::unique_ptr<QRhiGraphicsPipeline> mPipeline;

    // A Ghostty cursor shader runs over the frame: the frame goes to mTextTex first.
    // Rectangles as Ghostty takes them: x, bottom y (y down), width, height.
    QShader mCursorShader;
    bool mCursorShaderTried = false;
    float mCurrent[4] = {0, 0, 0, 0};
    float mPrevious[4] = {0, 0, 0, 0};
    float mChangeTime = -100.0f;
    float mFocusTime = -100.0f;
    bool mFocused = false;
    QColor mCursorColor;
    QColor mCursorTextColor;
    QColor mForeground;
    QColor mBackground;
    QElapsedTimer mClock;
    std::unique_ptr<QRhiTexture> mTextTex;
    std::unique_ptr<QRhiTextureRenderTarget> mTextRt;
    std::unique_ptr<QRhiRenderPassDescriptor> mTextRp;
    std::unique_ptr<QRhiGraphicsPipeline> mOffscreenPipeline;
    std::unique_ptr<QRhiBuffer> mCursorUniforms;
    std::unique_ptr<QRhiShaderResourceBindings> mCursorBindings;
    std::unique_ptr<QRhiGraphicsPipeline> mCursorPipeline;
};

#endif // MUDLET_TCONSOLEGPUVIEW_H
