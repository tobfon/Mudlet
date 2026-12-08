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

#include "TConsoleGpuView.h"

#include <QDebug>
#include <QFile>
#include <QRegularExpression>
#include <rhi/qrhi.h>
#include <rhi/qshaderbaker.h>

#include <algorithm>
#include <cstring>

namespace {
QShader loadShader(const QString& name)
{
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}
constexpr quint32 csmUniformSize = 80;
constexpr quint32 csmCursorUniformSize = 160;
// Seconds the cursor shader keeps drawing after the caret moves or the focus changes
constexpr float csmAnimating = 2.0f;

QString readText(const QString& name)
{
    QFile file(name);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

// A Ghostty custom shader, from MUDLET_CURSOR_SHADER or the built-in lantern cursor, wrapped in
// Ghostty's uniforms and baked for whichever graphics API is in use. Invalid when there is none.
QShader bakeCursorShader()
{
    const QString path = qEnvironmentVariable("MUDLET_CURSOR_SHADER");
    if (path == QLatin1String("none")) {
        return {};
    }
    QString body = readText(path.isEmpty() ? QStringLiteral(":/gpuconsole/shaders/ghostty/lantern-cursor.glsl") : path);
    if (body.isEmpty()) {
        qWarning() << "TConsoleGpuView: no cursor shader at" << path;
        return {};
    }
    // Settings a shader can carry for a platform: Y_UP comes from the API in use, Windows does
    // no Display P3 conversion, a game's prompt ends further right than a shell's, and a tighter halo
    body.remove(QRegularExpression(QStringLiteral(R"(const\s+bool\s+Y_UP\s*=\s*\w+\s*;)")));
    body.replace(QRegularExpression(QStringLiteral(R"(const\s+bool\s+DISPLAY_P3\s*=\s*true)")), QStringLiteral("const bool DISPLAY_P3 = false"));
    body.replace(QRegularExpression(QStringLiteral(R"(const\s+float\s+NEWLINE_COLUMNS\s*=\s*[0-9.]+)")), QStringLiteral("const float NEWLINE_COLUMNS = 40.0"));
    body.replace(QRegularExpression(QStringLiteral(R"(const\s+float\s+GLOW_RADIUS\s*=\s*[0-9.]+)")), QStringLiteral("const float GLOW_RADIUS = 0.5"));
    const QString source = readText(QStringLiteral(":/gpuconsole/shaders/ghostty/ghostty_head.glsl")) + body
                           + readText(QStringLiteral(":/gpuconsole/shaders/ghostty/ghostty_tail.glsl"));
    QShaderBaker baker;
    baker.setSourceString(source.toUtf8(), QShader::FragmentStage);
    baker.setGeneratedShaders({{QShader::SpirvShader, QShaderVersion(100)},
                               {QShader::GlslShader, QShaderVersion(330)},
                               {QShader::GlslShader, QShaderVersion(300, QShaderVersion::GlslEs)},
                               {QShader::HlslShader, QShaderVersion(50)},
                               {QShader::MslShader, QShaderVersion(12)}});
    baker.setGeneratedShaderVariants({QShader::StandardShader});
    QShader shader = baker.bake();
    if (!shader.isValid()) {
        qWarning().noquote() << "TConsoleGpuView: the cursor shader did not compile:" << baker.errorMessage();
    }
    return shader;
}

void putColor(float* into, const QColor& color)
{
    into[0] = float(color.redF());
    into[1] = float(color.greenF());
    into[2] = float(color.blueF());
    into[3] = 1.0f;
}
} // namespace

TConsoleGpuView::TConsoleGpuView(QWidget* parent)
: QRhiWidget(parent)
{
    // The console underneath keeps every mouse and key event
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    const QByteArray api = qgetenv("MUDLET_GPU_API");
    if (api == "opengl") {
        setApi(QRhiWidget::Api::OpenGL);
    } else if (api == "vulkan") {
        setApi(QRhiWidget::Api::Vulkan);
    } else if (api == "d3d12") {
        setApi(QRhiWidget::Api::Direct3D12);
    }
    mClock.start();
    // A picture behind the text, e.g. MUDLET_CONSOLE_IMAGE=C:/pics/castle.jpg, at MUDLET_CONSOLE_IMAGE_DIM brightness
    if (const QString path = qEnvironmentVariable("MUDLET_CONSOLE_IMAGE"); !path.isEmpty()) {
        mBackdropSource = QImage(path);
        bool ok = false;
        const float dim = qEnvironmentVariable("MUDLET_CONSOLE_IMAGE_DIM").toFloat(&ok);
        if (ok && dim >= 0.0f && dim <= 1.0f) {
            mBackdropDim = dim;
        }
        if (mBackdropSource.isNull()) {
            qWarning().noquote() << "TConsoleGpuView: could not load the console image" << path;
        }
    }
}

// The picture scaled to cover the whole view, cropped evenly, at device pixels
void TConsoleGpuView::prepareBackdrop(const QSize& size, QRhiResourceUpdateBatch* batch)
{
    if (mBackdropSource.isNull() || size.isEmpty() || (mBackdrop && mBackdropFor == size)) {
        return;
    }
    mBackdropFor = size;
    const QImage scaled = mBackdropSource.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QImage cropped = scaled.copy((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2, size.width(), size.height())
                                   .convertToFormat(QImage::Format_RGBA8888);
    mBackdrop.reset(rhi()->newTexture(QRhiTexture::RGBA8, size));
    mBackdrop->create();
    batch->uploadTexture(mBackdrop.get(), cropped);
    bindRing();
}

void TConsoleGpuView::setCursor(const QRectF& rect, const QColor& color, const QColor& textColor, const QColor& foreground, const QColor& background, bool focused)
{
    const float t = now();
    const float ghostty[4] = {float(rect.x()), float(rect.bottom()), float(rect.width()), float(rect.height())};
    const bool moved = !std::equal(ghostty, ghostty + 4, mCurrent);
    if (moved) {
        const bool first = mCurrent[2] == 0 || rect.isNull();
        std::copy(first ? ghostty : mCurrent, (first ? ghostty : mCurrent) + 4, mPrevious);
        std::copy(ghostty, ghostty + 4, mCurrent);
        if (!first) {
            mChangeTime = t;
        }
    }
    if (focused != mFocused) {
        mFocused = focused;
        if (focused) {
            mFocusTime = t;
        }
    }
    mCursorColor = color;
    mCursorTextColor = textColor;
    mForeground = foreground;
    mBackground = background;
    if (mCursorShader.isValid()) {
        update();
    }
}

void TConsoleGpuView::ensureOffscreen(const QSize& size)
{
    if (mTextTex && mTextTex->pixelSize() == size) {
        return;
    }
    mTextRt.reset();
    mTextTex.reset(rhi()->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
    mTextTex->create();
    mTextRt.reset(rhi()->newTextureRenderTarget({mTextTex.get()}));
    mTextRp.reset(mTextRt->newCompatibleRenderPassDescriptor());
    mTextRt->setRenderPassDescriptor(mTextRp.get());
    mTextRt->create();
    mCursorBindings.reset(rhi()->newShaderResourceBindings());
    mCursorBindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, mCursorUniforms.get()),
                                  QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, mTextTex.get(), mSampler.get())});
    mCursorBindings->create();
    // Both depend on the render pass and bindings just replaced
    mOffscreenPipeline.reset();
    mCursorPipeline.reset();
}

TConsoleGpuView::~TConsoleGpuView() = default;

void TConsoleGpuView::adopt(const QImage& ring, int ringTop, int windowRows, const QColor& clearColor)
{
    if (ring.size() != mRingSize) {
        mRingSize = ring.size();
        mNeedsAll = true;
    }
    if (mNeedsAll) {
        mUploads.clear();
        mTransientFirst = mTransientEnd = -1;
    }
    mRingTop = ringTop;
    mWindowRows = windowRows;
    mClearColor = clearColor;
}

void TConsoleGpuView::queueRows(const QImage& source, int sourceRow, int ringRow, int rows)
{
    rows = std::min({rows, source.height() - sourceRow, mRingSize.height() - ringRow});
    if (rows <= 0 || sourceRow < 0 || ringRow < 0) {
        return;
    }
    const qsizetype stride = source.bytesPerLine();
    mUploads.push_back({ringRow, rows, source.width(), int(stride),
                        QByteArray(reinterpret_cast<const char*>(source.constScanLine(sourceRow)), rows * stride)});
}

void TConsoleGpuView::moveRows(int from, int to, int rows)
{
    if (mNeedsAll || rows <= 0) {
        return;
    }
    mUploads.push_back({to, rows, mRingSize.width(), 0, QByteArray(), from});
    // a transient frame's rows move with the rest
    if (mTransientFirst >= 0) {
        mTransientFirst = mTransientEnd = -1;
        mNeedsAll = true;
    }
}

void TConsoleGpuView::present(const QImage& ring, int ringTop, int windowRows, int firstRow, int endRow, const QColor& clearColor)
{
    adopt(ring, ringTop, windowRows, clearColor);
    if (mNeedsAll) {
        firstRow = 0;
        endRow = windowRows;
        mNeedsAll = false;
    } else if (mTransientFirst >= 0) {
        queueRows(ring, mTransientFirst, mTransientFirst, mTransientEnd - mTransientFirst);
        mTransientFirst = mTransientEnd = -1;
    }
    firstRow = std::max(firstRow, 0);
    endRow = std::min(endRow, windowRows);
    queueRows(ring, ringTop + firstRow, ringTop + firstRow, endRow - firstRow);
    update();
}

void TConsoleGpuView::presentTransient(const QImage& ring, const QImage& scratch, int ringTop, int windowRows, int firstRow, int endRow, const QColor& clearColor)
{
    if (mNeedsAll || ring.size() != mRingSize) {
        present(ring, ringTop, windowRows, 0, windowRows, clearColor);
    }
    adopt(ring, ringTop, windowRows, clearColor);
    firstRow = std::max(firstRow, 0);
    endRow = std::min(endRow, windowRows);
    if (endRow <= firstRow) {
        return;
    }
    queueRows(scratch, firstRow, ringTop + firstRow, endRow - firstRow);
    const int first = ringTop + firstRow;
    const int end = ringTop + endRow;
    mTransientFirst = mTransientFirst < 0 ? first : std::min(mTransientFirst, first);
    mTransientEnd = std::max(mTransientEnd, end);
    update();
}

void TConsoleGpuView::setOverlay(const QImage& image, int top)
{
    // Unchanged on most frames, so it is only sent when it differs
    if (top == mOverlayTop && image.size() == mOverlayImage.size()
        && (image.isNull() || std::memcmp(image.constBits(), mOverlayImage.constBits(), image.sizeInBytes()) == 0)) {
        return;
    }
    mOverlayImage = image;
    mOverlayTop = top;
    mOverlayDirty = true;
    update();
}

void TConsoleGpuView::bindRing()
{
    mBindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, mUniforms.get()),
                            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, mRing.get(), mSampler.get()),
                            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, mOverlay.get(), mSampler.get()),
                            QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, mBackdrop ? mBackdrop.get() : mOverlay.get(), mSampler.get())});
    mBindings->create();
}

void TConsoleGpuView::initialize(QRhiCommandBuffer*)
{
    if (!mUniforms) {
        mUniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, csmUniformSize));
        mUniforms->create();
        mSampler.reset(rhi()->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        mSampler->create();
        mRing.reset(rhi()->newTexture(QRhiTexture::RGBA8, QSize(1, 1)));
        mRing->create();
        mOverlay.reset(rhi()->newTexture(QRhiTexture::RGBA8, QSize(1, 1)));
        mOverlay->create();
        mBindings.reset(rhi()->newShaderResourceBindings());
        bindRing();
        // a texture of the wrong size until the first frame arrives
        mNeedsAll = true;
    }
    const QShader vertex = loadShader(QStringLiteral(":/gpuconsole/shaders/console_present.vert.qsb"));
    const QShader present = loadShader(QStringLiteral(":/gpuconsole/shaders/console_present.frag.qsb"));
    auto makePipeline = [&](const QShader& fragment, QRhiShaderResourceBindings* bindings, QRhiRenderPassDescriptor* pass, int samples) {
        std::unique_ptr<QRhiGraphicsPipeline> pipeline(rhi()->newGraphicsPipeline());
        pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex}, {QRhiShaderStage::Fragment, fragment}});
        pipeline->setVertexInputLayout({});
        pipeline->setSampleCount(samples);
        pipeline->setShaderResourceBindings(bindings);
        pipeline->setRenderPassDescriptor(pass);
        pipeline->create();
        return pipeline;
    };
    // The widget's render pass can be a new one after a resize
    mPipeline = makePipeline(present, mBindings.get(), renderTarget()->renderPassDescriptor(), sampleCount());

    if (!mCursorShaderTried) {
        mCursorShaderTried = true;
        mCursorShader = bakeCursorShader();
        if (mCursorShader.isValid()) {
            mCursorUniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, csmCursorUniformSize));
            mCursorUniforms->create();
        }
    }
    if (mCursorShader.isValid()) {
        ensureOffscreen(renderTarget()->pixelSize());
        if (!mOffscreenPipeline) {
            mOffscreenPipeline = makePipeline(present, mBindings.get(), mTextRp.get(), 1);
        }
        mCursorPipeline = makePipeline(mCursorShader, mCursorBindings.get(), renderTarget()->renderPassDescriptor(), sampleCount());
    }
}

void TConsoleGpuView::render(QRhiCommandBuffer* cb)
{
    QRhiResourceUpdateBatch* batch = rhi()->nextResourceUpdateBatch();
    if (!mRingSize.isEmpty() && mRing->pixelSize() != mRingSize) {
        mRing.reset(rhi()->newTexture(QRhiTexture::RGBA8, mRingSize));
        mRing->create();
        bindRing();
    }
    if (!mUploads.empty() && mRing->pixelSize() == mRingSize) {
        // In order: rows sent between moves go up together, a move goes through the scratch texture
        QList<QRhiTextureUploadEntry> entries;
        auto sendEntries = [&] {
            if (!entries.isEmpty()) {
                QRhiTextureUploadDescription description;
                description.setEntries(entries.cbegin(), entries.cend());
                batch->uploadTexture(mRing.get(), description);
                entries.clear();
            }
        };
        for (const Upload& upload : mUploads) {
            if (upload.moveFrom < 0) {
                QRhiTextureSubresourceUploadDescription description(upload.bytes);
                description.setDestinationTopLeft(QPoint(0, upload.ringRow));
                description.setSourceSize(QSize(upload.width, upload.rows));
                description.setDataStride(quint32(upload.stride));
                entries.append(QRhiTextureUploadEntry(0, 0, description));
                continue;
            }
            sendEntries();
            if (!mScratch || mScratch->pixelSize() != mRingSize) {
                mScratch.reset(rhi()->newTexture(QRhiTexture::RGBA8, mRingSize));
                mScratch->create();
            }
            const QSize moved(mRingSize.width(), upload.rows);
            QRhiTextureCopyDescription out;
            out.setPixelSize(moved);
            out.setSourceTopLeft(QPoint(0, upload.moveFrom));
            batch->copyTexture(mScratch.get(), mRing.get(), out);
            QRhiTextureCopyDescription back;
            back.setPixelSize(moved);
            back.setDestinationTopLeft(QPoint(0, upload.ringRow));
            batch->copyTexture(mRing.get(), mScratch.get(), back);
        }
        sendEntries();
    }
    mUploads.clear();
    if (mOverlayDirty && !mOverlayImage.isNull()) {
        if (mOverlay->pixelSize() != mOverlayImage.size()) {
            mOverlay.reset(rhi()->newTexture(QRhiTexture::RGBA8, mOverlayImage.size()));
            mOverlay->create();
            bindRing();
        }
        QRhiTextureSubresourceUploadDescription description(mOverlayImage.constBits(), quint32(mOverlayImage.sizeInBytes()));
        description.setSourceSize(mOverlayImage.size());
        description.setDataStride(quint32(mOverlayImage.bytesPerLine()));
        batch->uploadTexture(mOverlay.get(), QRhiTextureUploadDescription(QRhiTextureUploadEntry(0, 0, description)));
    }
    mOverlayDirty = false;
    const float overlayRows = mOverlayImage.isNull() ? 0.0f : float(mOverlayImage.height());

    const QSize target = renderTarget()->pixelSize();
    prepareBackdrop(target, batch);
    // The cached screen is RGB32: its bytes are blue, green, red, which the shader swaps back
    const float uniforms[20] = {float(mRingTop), float(mWindowRows), float(mRingSize.width()), rhi()->isYUpInFramebuffer() ? 1.0f : 0.0f,
                                float(target.height()), 0.0f, 0.0f, 0.0f,
                                float(mClearColor.redF()), float(mClearColor.greenF()), float(mClearColor.blueF()), 1.0f,
                                float(mOverlayTop), overlayRows, float(mOverlayImage.width()), 0.0f,
                                mBackdrop ? 1.0f : 0.0f, mBackdropDim, 0.0f, 0.0f};
    batch->updateDynamicBuffer(mUniforms.get(), 0, sizeof(uniforms), uniforms);
    const QRhiViewport viewport(0, 0, float(target.width()), float(target.height()));
    if (!mCursorPipeline || !mOffscreenPipeline) {
        cb->beginPass(renderTarget(), mClearColor, {1.0f, 0}, batch);
        cb->setGraphicsPipeline(mPipeline.get());
        cb->setViewport(viewport);
        cb->setShaderResources();
        cb->draw(3);
        cb->endPass();
        return;
    }

    // The frame into the offscreen texture, then the cursor shader over it onto the widget
    cb->beginPass(mTextRt.get(), mClearColor, {1.0f, 0}, batch);
    cb->setGraphicsPipeline(mOffscreenPipeline.get());
    cb->setViewport(viewport);
    cb->setShaderResources();
    cb->draw(3);
    cb->endPass();

    const float t = now();
    float cursor[36] = {};
    cursor[0] = float(target.width());
    cursor[1] = float(target.height());
    cursor[2] = rhi()->isYUpInFramebuffer() ? 1.0f : 0.0f;
    std::copy(mCurrent, mCurrent + 4, cursor + 4);
    std::copy(mPrevious, mPrevious + 4, cursor + 8);
    if (rhi()->isYUpInFramebuffer()) {
        // Ghostty's y-up form: the top edge, measured from the bottom
        cursor[5] = cursor[1] - cursor[5] + cursor[7];
        cursor[9] = cursor[1] - cursor[9] + cursor[11];
    }
    putColor(cursor + 12, mCursorColor);
    putColor(cursor + 16, mCursorColor);
    putColor(cursor + 20, mCursorTextColor);
    putColor(cursor + 24, mForeground);
    putColor(cursor + 28, mBackground);
    cursor[32] = t;
    cursor[33] = mChangeTime;
    cursor[34] = mFocusTime;
    // visible, focused, block style, effects on
    const qint32 flags[4] = {mCurrent[2] > 0 ? 1 : 0, mFocused ? 1 : 0, 0, mCurrent[2] > 0 ? 1 : 0};
    QRhiResourceUpdateBatch* cursorBatch = rhi()->nextResourceUpdateBatch();
    cursorBatch->updateDynamicBuffer(mCursorUniforms.get(), 0, sizeof(cursor), cursor);
    cursorBatch->updateDynamicBuffer(mCursorUniforms.get(), sizeof(cursor), sizeof(flags), flags);
    cb->beginPass(renderTarget(), mClearColor, {1.0f, 0}, cursorBatch);
    cb->setGraphicsPipeline(mCursorPipeline.get());
    cb->setViewport(viewport);
    cb->setShaderResources();
    cb->draw(3);
    cb->endPass();
    if (t - mChangeTime < csmAnimating || t - mFocusTime < csmAnimating) {
        update();
    }
}

void TConsoleGpuView::releaseResources()
{
    mCursorPipeline.reset();
    mOffscreenPipeline.reset();
    mCursorBindings.reset();
    mTextRt.reset();
    mTextRp.reset();
    mTextTex.reset();
    mCursorUniforms.reset();
    // Baked again with the next QRhi, which may be another API
    mCursorShaderTried = false;
    mPipeline.reset();
    mBindings.reset();
    mRing.reset();
    mOverlay.reset();
    mOverlayDirty = !mOverlayImage.isNull();
    mBackdrop.reset();
    mBackdropFor = QSize();
    mScratch.reset();
    mSampler.reset();
    mUniforms.reset();
    mNeedsAll = true;
}
