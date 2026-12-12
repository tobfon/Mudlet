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
#include <QStringList>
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

    // Whether the graphics API can be set up on this machine; asked once and remembered
    static bool available();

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
    // What shows through where the frame is see-through, at the view's device size; null for nothing
    void setBackdrop(const QImage& image);
    // Effects run over the text in this order: "bloom", "phosphor" or a Ghostty shader's path, each
    // optionally with a strength after a colon ("bloom:0.6")
    void setEffects(const QStringList& names);
    // A Ghostty cursor shader drawn last, by built-in name or path; empty for none
    void setCursorShader(const QString& name);

signals:
    // No graphics API could be set up, or the frame could not be drawn: the console must draw itself
    void unusable();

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
    static QRhiWidget::Api chosenApi();
    void adopt(const QImage& ring, int ringTop, int windowRows, const QColor& clearColor);
    void queueRows(const QImage& source, int sourceRow, int ringRow, int rows);
    void bindRing();
    void ensureOffscreen(const QSize& size);
    void bakeStages();
    void buildStagePipelines();
    void uploadBackdrop(QRhiResourceUpdateBatch* batch);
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
    QImage mBackdropImage;
    bool mBackdropDirty = false;
    std::unique_ptr<QRhiTexture> mBackdrop;
    // Holds moved rows on their way, as a copy within one texture must not overlap
    std::unique_ptr<QRhiTexture> mScratch;
    std::unique_ptr<QRhiSampler> mSampler;
    std::unique_ptr<QRhiBuffer> mUniforms;
    std::unique_ptr<QRhiShaderResourceBindings> mBindings;
    std::unique_ptr<QRhiGraphicsPipeline> mPipeline;

    // Ghostty shaders run over the frame in turn, the effects and then the cursor: the frame goes
    // to an offscreen texture first, each stage reads one and writes the other, the last the widget.
    // Rectangles as Ghostty takes them: x, bottom y (y down), width, height.
    // The built-in bloom: a Dual Kawase blur, its passes and the textures halving in size between them
    struct Bloom;
    struct Stage
    {
        QShader shader;
        bool cursor = false;
        // the bloom's strength, when this stage is the built-in bloom
        float bloomAmount = 0.0f;
        std::unique_ptr<Bloom> bloom;
        std::unique_ptr<QRhiGraphicsPipeline> pipeline;
        Stage();
        Stage(Stage&&) noexcept;
        Stage& operator=(Stage&&) noexcept;
        ~Stage();
    };
    void buildBloom(Stage& stage);
    void runBloom(QRhiCommandBuffer* cb, Stage& stage, int read, QRhiResourceUpdateBatch*& batch);
    std::vector<Stage> mStages;
    bool mStagesBaked = false;
    bool mStagePipelinesBuilt = false;
    QStringList mEffectNames;
    // the text's brightness from a "brightness:<x>" effect, 1 for as drawn
    float mBrightness = 1.0f;
    QString mCursorShader;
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
    std::unique_ptr<QRhiTexture> mChainTex[2];
    std::unique_ptr<QRhiTextureRenderTarget> mChainRt[2];
    std::unique_ptr<QRhiRenderPassDescriptor> mChainRp[2];
    std::unique_ptr<QRhiGraphicsPipeline> mOffscreenPipeline;
    // Smooth, with the smaller copies an effect reads its glow from
    std::unique_ptr<QRhiSampler> mChainSampler;
    // The same Ghostty values; the effects' copy has its effects flag always on
    std::unique_ptr<QRhiBuffer> mCursorUniforms;
    std::unique_ptr<QRhiBuffer> mEffectUniforms;
    // [the cursor's buffer or the effects'][the texture read]
    std::unique_ptr<QRhiShaderResourceBindings> mStageBindings[2][2];
};

#endif // MUDLET_TCONSOLEGPUVIEW_H
