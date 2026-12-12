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

#include "MudletApp.h"

#include "utils.h"

#include <QDebug>
#include <QFile>
#include <QOffscreenSurface>
#include <QRegularExpression>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <rhi/qshaderbaker.h>

#include <algorithm>
#include <cstring>
#include <utility>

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

// The built-in bloom's steps down, each half the size of the one before
constexpr int csmBloomLevels = 5;
// Brightness below which a colour barely glows
constexpr float csmBloomKnee = 0.30f;
// The glow added at strength 1
constexpr float csmBloomGain = 0.85f;
constexpr quint32 csmBloomUniformSize = 48;

// A built-in shader's name, or else a path to a Ghostty shader
QString shaderPath(const QString& name)
{
    static const QStringList builtIn{qsl("bloom-mip"), qsl("phosphor"), qsl("lantern-cursor")};
    return builtIn.contains(name) ? qsl(":/gpuconsole/shaders/ghostty/%1.glsl").arg(name) : name;
}

std::unique_ptr<QRhiGraphicsPipeline> makePipeline(QRhi* rhi, const QShader& vertex, const QShader& fragment, QRhiShaderResourceBindings* bindings, QRhiRenderPassDescriptor* pass, int samples)
{
    std::unique_ptr<QRhiGraphicsPipeline> pipeline(rhi->newGraphicsPipeline());
    pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex}, {QRhiShaderStage::Fragment, fragment}});
    pipeline->setVertexInputLayout({});
    pipeline->setSampleCount(samples);
    pipeline->setShaderResourceBindings(bindings);
    pipeline->setRenderPassDescriptor(pass);
    if (!pipeline->create()) {
        pipeline.reset();
    }
    return pipeline;
}

// A Ghostty custom shader wrapped in Ghostty's uniforms and baked for whichever graphics API is in
// use. Invalid when it cannot be read or does not compile.
QShader bakeGhosttyShader(const QString& path, float amount = 1.0f)
{
    QString body = readText(path);
    if (body.isEmpty()) {
        qWarning() << "TConsoleGpuView: no shader at" << path;
        return {};
    }
    // Settings a shader can carry for a platform: Y_UP comes from the API in use, Windows does
    // no Display P3 conversion, a game's prompt ends further right than a shell's, and a tighter halo
    body.remove(QRegularExpression(qsl(R"(const\s+bool\s+Y_UP\s*=\s*\w+\s*;)")));
    body.replace(QRegularExpression(qsl(R"(const\s+bool\s+DISPLAY_P3\s*=\s*true)")), qsl("const bool DISPLAY_P3 = false"));
    body.replace(QRegularExpression(qsl(R"(const\s+float\s+NEWLINE_COLUMNS\s*=\s*[0-9.]+)")), qsl("const float NEWLINE_COLUMNS = 40.0"));
    body.replace(QRegularExpression(qsl(R"(const\s+float\s+GLOW_RADIUS\s*=\s*[0-9.]+)")), qsl("const float GLOW_RADIUS = 0.5"));
    // How strong an effect is, from "bloom:0.6"; the built-in effects scale with it
    const QString strength = qsl("const float MUDLET_AMOUNT = %1;\n").arg(double(amount), 0, 'f', 3);
    const QString source = readText(qsl(":/gpuconsole/shaders/ghostty/ghostty_head.glsl")) + strength + body + readText(qsl(":/gpuconsole/shaders/ghostty/ghostty_tail.glsl"));
    QShaderBaker baker;
    baker.setSourceString(source.toUtf8(), QShader::FragmentStage);
    baker.setGeneratedShaders({{QShader::SpirvShader, QShaderVersion(100)},
                               {QShader::GlslShader, QShaderVersion(330)},
                               {QShader::GlslShader, QShaderVersion(300, QShaderVersion::GlslEs)},
                               {QShader::HlslShader, QShaderVersion(50)},
                               {QShader::MslShader, QShaderVersion(12)}});
    baker.setGeneratedShaderVariants({QShader::StandardShader});
    QShader shader = baker.bake();
    // A shader that fails for one graphics API is left out, so it cannot work on some machines only
    if (!shader.isValid() || !baker.errorMessage().isEmpty()) {
        qWarning().noquote() << "TConsoleGpuView:" << path << "did not compile:" << baker.errorMessage();
        return {};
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

struct TConsoleGpuView::Bloom
{
    struct Level
    {
        QSize size;
        std::unique_ptr<QRhiTexture> down;
        std::unique_ptr<QRhiTextureRenderTarget> downRt;
        std::unique_ptr<QRhiRenderPassDescriptor> downRp;
        std::unique_ptr<QRhiBuffer> downUniforms;
        // [the chain texture holding the frame] on the first level; the others read the level before
        std::unique_ptr<QRhiShaderResourceBindings> downBindings[2];
        // The way back up; the smallest level has none, its step down is its own
        std::unique_ptr<QRhiTexture> up;
        std::unique_ptr<QRhiTextureRenderTarget> upRt;
        std::unique_ptr<QRhiRenderPassDescriptor> upRp;
        std::unique_ptr<QRhiBuffer> upUniforms;
        std::unique_ptr<QRhiShaderResourceBindings> upBindings;
    };
    std::vector<Level> levels;
    std::unique_ptr<QRhiGraphicsPipeline> downPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> upPipeline;
    std::unique_ptr<QRhiBuffer> composeUniforms;
    std::unique_ptr<QRhiShaderResourceBindings> composeBindings[2];
    // No mip filtering: OpenGL reads a texture without mip levels as black through a sampler that asks for them
    std::unique_ptr<QRhiSampler> sampler;

    // The glow as the level above it reads it: grown back up, or at the smallest level its step down
    QRhiTexture* glowAt(size_t i) const { return levels[i].up ? levels[i].up.get() : levels[i].down.get(); }
};

TConsoleGpuView::Stage::Stage() = default;
TConsoleGpuView::Stage::Stage(Stage&&) noexcept = default;
TConsoleGpuView::Stage& TConsoleGpuView::Stage::operator=(Stage&&) noexcept = default;
TConsoleGpuView::Stage::~Stage() = default;

// The bloom's textures, passes and bindings for the chain's current size; none when the window is too small
void TConsoleGpuView::buildBloom(Stage& stage)
{
    stage.bloom.reset();
    auto bloom = std::make_unique<Bloom>();
    QSize size = mChainTex[0]->pixelSize();
    for (int i = 0; i < csmBloomLevels; ++i) {
        size = QSize(size.width() / 2, size.height() / 2);
        if (size.width() < 2 || size.height() < 2) {
            break;
        }
        bloom->levels.emplace_back();
        bloom->levels.back().size = size;
    }
    if (bloom->levels.empty()) {
        return;
    }
    auto makeTarget = [this](const QSize& size,
                             std::unique_ptr<QRhiTexture>& texture,
                             std::unique_ptr<QRhiTextureRenderTarget>& target,
                             std::unique_ptr<QRhiRenderPassDescriptor>& pass,
                             std::unique_ptr<QRhiBuffer>& uniforms) {
        texture.reset(rhi()->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget));
        texture->create();
        target.reset(rhi()->newTextureRenderTarget({texture.get()}));
        pass.reset(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(pass.get());
        target->create();
        uniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, csmBloomUniformSize));
        uniforms->create();
    };
    const size_t count = bloom->levels.size();
    for (size_t i = 0; i < count; ++i) {
        Bloom::Level& level = bloom->levels[i];
        makeTarget(level.size, level.down, level.downRt, level.downRp, level.downUniforms);
        if (i + 1 < count) {
            makeTarget(level.size, level.up, level.upRt, level.upRp, level.upUniforms);
        }
    }
    using Binding = QRhiShaderResourceBinding;
    const auto stageFlag = Binding::FragmentStage;
    auto makeBindings = [this](std::initializer_list<QRhiShaderResourceBinding> list) {
        std::unique_ptr<QRhiShaderResourceBindings> bindings(rhi()->newShaderResourceBindings());
        bindings->setBindings(list);
        bindings->create();
        return bindings;
    };
    bloom->sampler.reset(rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    bloom->sampler->create();
    QRhiSampler* sampler = bloom->sampler.get();
    for (size_t i = 0; i < count; ++i) {
        Bloom::Level& level = bloom->levels[i];
        for (int read = 0; read < (i == 0 ? 2 : 1); ++read) {
            QRhiTexture* source = i == 0 ? mChainTex[read].get() : bloom->levels[i - 1].down.get();
            level.downBindings[read] = makeBindings({Binding::uniformBuffer(0, stageFlag, level.downUniforms.get()), Binding::sampledTexture(1, stageFlag, source, sampler)});
        }
        if (level.up) {
            level.upBindings = makeBindings({Binding::uniformBuffer(0, stageFlag, level.upUniforms.get()),
                                             Binding::sampledTexture(1, stageFlag, bloom->glowAt(i + 1), sampler),
                                             Binding::sampledTexture(2, stageFlag, level.down.get(), sampler)});
        }
    }
    bloom->composeUniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, csmBloomUniformSize));
    bloom->composeUniforms->create();
    for (int read = 0; read < 2; ++read) {
        bloom->composeBindings[read] = makeBindings({Binding::uniformBuffer(0, stageFlag, bloom->composeUniforms.get()),
                                                     Binding::sampledTexture(1, stageFlag, mChainTex[read].get(), sampler),
                                                     Binding::sampledTexture(2, stageFlag, bloom->glowAt(0), sampler)});
    }
    // One pipeline each for every level's step down and up: the levels' passes and bindings are alike
    const QShader vertex = loadShader(qsl(":/gpuconsole/shaders/console_present.vert.qsb"));
    const Bloom::Level& first = bloom->levels.front();
    bloom->downPipeline = makePipeline(rhi(), vertex, loadShader(qsl(":/gpuconsole/shaders/bloom_down.frag.qsb")), first.downBindings[0].get(), first.downRp.get(), 1);
    if (first.up) {
        bloom->upPipeline = makePipeline(rhi(), vertex, loadShader(qsl(":/gpuconsole/shaders/bloom_up.frag.qsb")), first.upBindings.get(), first.upRp.get(), 1);
    }
    if (!bloom->downPipeline || (first.up && !bloom->upPipeline)) {
        return;
    }
    stage.bloom = std::move(bloom);
}

// The bloom's steps down and back up, leaving the glow for the stage's own pass to add to the frame
void TConsoleGpuView::runBloom(QRhiCommandBuffer* cb, Stage& stage, int read, QRhiResourceUpdateBatch*& batch)
{
    Bloom& bloom = *stage.bloom;
    if (!batch) {
        batch = rhi()->nextResourceUpdateBatch();
    }
    auto put = [batch](QRhiBuffer* buffer, const QSize& target, float reachX, float reachY, float first, float strength, float share) {
        const float values[12] = {float(target.width()), float(target.height()), 0.0f, 0.0f, reachX, reachY, 0.0f, 0.0f, first, csmBloomKnee, strength, share};
        batch->updateDynamicBuffer(buffer, 0, sizeof(values), values);
    };
    const QSize full = mChainTex[0]->pixelSize();
    const size_t count = bloom.levels.size();
    for (size_t i = 0; i < count; ++i) {
        const Bloom::Level& level = bloom.levels[i];
        const QSize source = i == 0 ? full : bloom.levels[i - 1].size;
        put(level.downUniforms.get(), level.size, 1.0f / source.width(), 1.0f / source.height(), i == 0 ? 1.0f : 0.0f, 0.0f, 0.0f);
        if (level.up) {
            const QSize smaller = bloom.levels[i + 1].size;
            put(level.upUniforms.get(), level.size, 0.5f / smaller.width(), 0.5f / smaller.height(), 0.0f, 0.0f, 0.0f);
        }
    }
    const QSize glow = bloom.levels.front().size;
    put(bloom.composeUniforms.get(), full, 0.5f / glow.width(), 0.5f / glow.height(), 0.0f, csmBloomGain * stage.bloomAmount, 1.0f / float(count));

    auto pass = [&](QRhiTextureRenderTarget* target, QRhiGraphicsPipeline* pipeline, QRhiShaderResourceBindings* bindings, const QSize& size) {
        cb->beginPass(target, Qt::black, {1.0f, 0}, batch);
        batch = nullptr;
        cb->setGraphicsPipeline(pipeline);
        cb->setViewport(QRhiViewport(0, 0, float(size.width()), float(size.height())));
        cb->setShaderResources(bindings);
        cb->draw(3);
        cb->endPass();
    };
    for (size_t i = 0; i < count; ++i) {
        Bloom::Level& level = bloom.levels[i];
        pass(level.downRt.get(), bloom.downPipeline.get(), level.downBindings[i == 0 ? read : 0].get(), level.size);
    }
    for (size_t i = count - 1; i-- > 0;) {
        Bloom::Level& level = bloom.levels[i];
        pass(level.upRt.get(), bloom.upPipeline.get(), level.upBindings.get(), level.size);
    }
}

// The platform's own graphics API unless another is chosen in the preferences; MUDLET_GPU_API overrides both
QRhiWidget::Api TConsoleGpuView::chosenApi()
{
    QByteArray api = qgetenv("MUDLET_GPU_API");
    if (api.isEmpty()) {
        api = MudletApp::getQSettings()->value(qsl("gpuConsoleApi")).toString().toLatin1();
    }
    if (api == "d3d11") {
        return QRhiWidget::Api::Direct3D11;
    }
    if (api == "metal") {
        return QRhiWidget::Api::Metal;
    }
    if (api == "opengl") {
        return QRhiWidget::Api::OpenGL;
    }
    if (api == "vulkan") {
        return QRhiWidget::Api::Vulkan;
    }
    if (api == "d3d12") {
        return QRhiWidget::Api::Direct3D12;
    }
#if defined(Q_OS_WIN)
    return QRhiWidget::Api::Direct3D11;
#elif defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    return QRhiWidget::Api::Metal;
#else
    return QRhiWidget::Api::OpenGL;
#endif
}

// Asked before a view is made: the first one moves its whole window to compositing through this
// API, and if that fails nothing in the window is drawn, not only the console
bool TConsoleGpuView::available()
{
    static const bool result = [] {
        switch (chosenApi()) {
#if defined(Q_OS_WIN)
        case QRhiWidget::Api::Direct3D11: {
            QRhiD3D11InitParams params;
            return QRhi::probe(QRhi::D3D11, &params);
        }
        case QRhiWidget::Api::Direct3D12: {
            QRhiD3D12InitParams params;
            return QRhi::probe(QRhi::D3D12, &params);
        }
#endif
#if QT_CONFIG(metal)
        case QRhiWidget::Api::Metal: {
            QRhiMetalInitParams params;
            return QRhi::probe(QRhi::Metal, &params);
        }
#endif
#if QT_CONFIG(opengl)
        case QRhiWidget::Api::OpenGL: {
            QRhiGles2InitParams params;
            const std::unique_ptr<QOffscreenSurface> surface(QRhiGles2InitParams::newFallbackSurface());
            params.fallbackSurface = surface.get();
            return QRhi::probe(QRhi::OpenGLES2, &params);
        }
#endif
        case QRhiWidget::Api::Vulkan:
            // Probing needs a Vulkan instance of its own; QRhiWidget reports a failure after all
            return true;
        default:
            return false;
        }
    }();
    if (!result) {
        static bool warned = false;
        if (!std::exchange(warned, true)) {
            qWarning() << "TConsoleGpuView: the graphics API cannot be used here, so the console draws without the GPU";
        }
    }
    return result;
}

TConsoleGpuView::TConsoleGpuView(QWidget* parent)
: QRhiWidget(parent)
{
    // The console underneath keeps every mouse and key event
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QRhiWidget::renderFailed, this, &TConsoleGpuView::unusable);
    setApi(chosenApi());
    mClock.start();
}

void TConsoleGpuView::setBackdrop(const QImage& image)
{
    if (image.cacheKey() == mBackdropImage.cacheKey()) {
        return;
    }
    mBackdropImage = image;
    mBackdropDirty = true;
    update();
}

void TConsoleGpuView::setEffects(const QStringList& names)
{
    mEffectNames = names;
    // "brightness:0.8" scales the text as it is drawn; it is not a stage of its own
    mBrightness = 1.0f;
    for (const QString& entry : names) {
        const QString name = entry.trimmed();
        if (name.startsWith(QLatin1String("brightness:"))) {
            bool ok = false;
            const float value = name.mid(11).toFloat(&ok);
            if (ok) {
                mBrightness = std::clamp(value, 0.1f, 2.0f);
            }
        }
    }
    mStagesBaked = false;
    mStagePipelinesBuilt = false;
    update();
}

void TConsoleGpuView::setCursorShader(const QString& name)
{
    if (name != mCursorShader) {
        mCursorShader = name;
        mStagesBaked = false;
        mStagePipelinesBuilt = false;
        update();
    }
}

// The effects in order, then the cursor
void TConsoleGpuView::bakeStages()
{
    mStagesBaked = true;
    mStagePipelinesBuilt = false;
    mStages.clear();
    for (const QString& entry : std::as_const(mEffectNames)) {
        // "bloom:0.6": a name or path, then how strong; a drive letter's colon is part of the path
        QString name = entry.trimmed();
        if (name.startsWith(QLatin1String("brightness:"))) {
            continue;
        }
        float amount = 1.0f;
        if (const int colon = name.lastIndexOf(QLatin1Char(':')); colon > 1) {
            bool ok = false;
            const float value = name.mid(colon + 1).toFloat(&ok);
            if (ok) {
                amount = std::max(0.0f, value);
                name.truncate(colon);
            }
        }
        if (amount == 0.0f) {
            continue;
        }
        Stage stage;
        if (name == QLatin1String("bloom")) {
            stage.shader = loadShader(qsl(":/gpuconsole/shaders/bloom_compose.frag.qsb"));
            stage.bloomAmount = amount;
        } else {
            stage.shader = bakeGhosttyShader(shaderPath(name), amount);
        }
        if (stage.shader.isValid()) {
            mStages.push_back(std::move(stage));
        }
    }
    if (!mCursorShader.isEmpty()) {
        Stage stage;
        stage.shader = bakeGhosttyShader(shaderPath(mCursorShader));
        stage.cursor = true;
        if (stage.shader.isValid()) {
            mStages.push_back(std::move(stage));
        }
    }
}

// Every stage but the last draws into an offscreen texture, the last onto the widget
void TConsoleGpuView::buildStagePipelines()
{
    mStagePipelinesBuilt = true;
    const QShader vertex = loadShader(qsl(":/gpuconsole/shaders/console_present.vert.qsb"));
    // A stage whose pipeline cannot be made is left out, and the rest made again: which one is last may change
    for (bool failed = true; failed;) {
        failed = false;
        for (size_t i = 0; i < mStages.size(); ++i) {
            Stage& stage = mStages[i];
            const bool last = i + 1 == mStages.size();
            QRhiShaderResourceBindings* bindings = mStageBindings[stage.cursor ? 0 : 1][0].get();
            if (stage.bloomAmount > 0.0f) {
                buildBloom(stage);
                bindings = stage.bloom ? stage.bloom->composeBindings[0].get() : nullptr;
            }
            stage.pipeline = bindings ? makePipeline(rhi(), vertex, stage.shader, bindings, last ? renderTarget()->renderPassDescriptor() : mChainRp[0].get(), last ? sampleCount() : 1) : nullptr;
            failed = failed || !stage.pipeline;
        }
        if (failed) {
            qWarning() << "TConsoleGpuView: an effect could not be set up and is left out";
            mStages.erase(std::remove_if(mStages.begin(),
                                         mStages.end(),
                                         [](const Stage& stage) {
                                             return !stage.pipeline;
                                         }),
                          mStages.end());
        }
    }
}

void TConsoleGpuView::uploadBackdrop(QRhiResourceUpdateBatch* batch)
{
    if (!mBackdropDirty) {
        return;
    }
    mBackdropDirty = false;
    if (mBackdropImage.isNull()) {
        mBackdrop.reset();
        bindRing();
        return;
    }
    if (!mBackdrop || mBackdrop->pixelSize() != mBackdropImage.size()) {
        mBackdrop.reset(rhi()->newTexture(QRhiTexture::RGBA8, mBackdropImage.size()));
        mBackdrop->create();
        bindRing();
    }
    batch->uploadTexture(mBackdrop.get(), mBackdropImage.convertToFormat(QImage::Format_RGBA8888_Premultiplied));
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
    if (!mStages.empty()) {
        update();
    }
}

// The two textures the stages pass the frame between, with smaller copies for the effects' glow
void TConsoleGpuView::ensureOffscreen(const QSize& size)
{
    if (mChainTex[0] && mChainTex[0]->pixelSize() == size) {
        return;
    }
    if (!mCursorUniforms) {
        mCursorUniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, csmCursorUniformSize));
        mCursorUniforms->create();
        mEffectUniforms.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, csmCursorUniformSize));
        mEffectUniforms->create();
        mChainSampler.reset(rhi()->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        mChainSampler->create();
    }
    for (int i = 0; i < 2; ++i) {
        mChainRt[i].reset();
        mChainTex[i].reset(rhi()->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips));
        mChainTex[i]->create();
        mChainRt[i].reset(rhi()->newTextureRenderTarget({mChainTex[i].get()}));
        mChainRp[i].reset(mChainRt[i]->newCompatibleRenderPassDescriptor());
        mChainRt[i]->setRenderPassDescriptor(mChainRp[i].get());
        mChainRt[i]->create();
    }
    for (int effect = 0; effect < 2; ++effect) {
        for (int read = 0; read < 2; ++read) {
            auto& bindings = mStageBindings[effect][read];
            bindings.reset(rhi()->newShaderResourceBindings());
            bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, effect ? mEffectUniforms.get() : mCursorUniforms.get()),
                                   QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, mChainTex[read].get(), mChainSampler.get())});
            bindings->create();
        }
    }
    // They depend on the render passes and bindings just replaced
    mOffscreenPipeline.reset();
    mStagePipelinesBuilt = false;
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
    mUploads.push_back({ringRow, rows, source.width(), int(stride), QByteArray(reinterpret_cast<const char*>(source.constScanLine(sourceRow)), rows * stride)});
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
    if (top == mOverlayTop && image.size() == mOverlayImage.size() && (image.isNull() || std::memcmp(image.constBits(), mOverlayImage.constBits(), image.sizeInBytes()) == 0)) {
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
    const QShader vertex = loadShader(qsl(":/gpuconsole/shaders/console_present.vert.qsb"));
    const QShader present = loadShader(qsl(":/gpuconsole/shaders/console_present.frag.qsb"));
    // The widget's render pass can be a new one after a resize
    mPipeline = makePipeline(rhi(), vertex, present, mBindings.get(), renderTarget()->renderPassDescriptor(), sampleCount());
    mStagePipelinesBuilt = false;
    if (!mPipeline) {
        qWarning() << "TConsoleGpuView: the console's shaders could not be set up, so it draws without the GPU";
        emit unusable();
    }
}

void TConsoleGpuView::render(QRhiCommandBuffer* cb)
{
    if (!mPipeline) {
        return;
    }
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
    uploadBackdrop(batch);
    // The cached screen is RGB32, or premultiplied ARGB32 when what is behind it shows through: its bytes are
    // blue, green, red, alpha, which the shader swaps back. The clear colour goes premultiplied too.
    const float clearAlpha = float(mClearColor.alphaF());
    const float uniforms[20] = {float(mRingTop),
                                float(mWindowRows),
                                float(mRingSize.width()),
                                rhi()->isYUpInFramebuffer() ? 1.0f : 0.0f,
                                float(target.height()),
                                0.0f,
                                0.0f,
                                0.0f,
                                float(mClearColor.redF()) * clearAlpha,
                                float(mClearColor.greenF()) * clearAlpha,
                                float(mClearColor.blueF()) * clearAlpha,
                                clearAlpha,
                                float(mOverlayTop),
                                overlayRows,
                                float(mOverlayImage.width()),
                                0.0f,
                                mBackdrop ? 1.0f : 0.0f,
                                mBrightness,
                                0.0f,
                                0.0f};
    batch->updateDynamicBuffer(mUniforms.get(), 0, sizeof(uniforms), uniforms);
    const QRhiViewport viewport(0, 0, float(target.width()), float(target.height()));
    if (!mStagesBaked) {
        bakeStages();
    }
    if (!mStages.empty()) {
        ensureOffscreen(target);
        if (!mOffscreenPipeline) {
            mOffscreenPipeline = makePipeline(
                    rhi(), loadShader(qsl(":/gpuconsole/shaders/console_present.vert.qsb")), loadShader(qsl(":/gpuconsole/shaders/console_present.frag.qsb")), mBindings.get(), mChainRp[0].get(), 1);
        }
        if (!mOffscreenPipeline) {
            qWarning() << "TConsoleGpuView: the effects could not be set up and are left out";
            mStages.clear();
        } else if (!mStagePipelinesBuilt) {
            buildStagePipelines();
        }
    }
    if (mStages.empty()) {
        cb->beginPass(renderTarget(), mClearColor, {1.0f, 0}, batch);
        cb->setGraphicsPipeline(mPipeline.get());
        cb->setViewport(viewport);
        cb->setShaderResources();
        cb->draw(3);
        cb->endPass();
        return;
    }

    // The frame into the first offscreen texture, then each stage over it in turn
    cb->beginPass(mChainRt[0].get(), mClearColor, {1.0f, 0}, batch);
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
    // visible, focused, block style, effects on; an effect is always on
    const qint32 flags[4] = {mCurrent[2] > 0 ? 1 : 0, mFocused ? 1 : 0, 0, mCurrent[2] > 0 ? 1 : 0};
    const qint32 effectFlags[4] = {flags[0], flags[1], flags[2], 1};
    QRhiResourceUpdateBatch* stageBatch = rhi()->nextResourceUpdateBatch();
    stageBatch->updateDynamicBuffer(mCursorUniforms.get(), 0, sizeof(cursor), cursor);
    stageBatch->updateDynamicBuffer(mCursorUniforms.get(), sizeof(cursor), sizeof(flags), flags);
    stageBatch->updateDynamicBuffer(mEffectUniforms.get(), 0, sizeof(cursor), cursor);
    stageBatch->updateDynamicBuffer(mEffectUniforms.get(), sizeof(cursor), sizeof(effectFlags), effectFlags);
    int read = 0;
    for (size_t i = 0; i < mStages.size(); ++i) {
        Stage& stage = mStages[i];
        const bool last = i + 1 == mStages.size();
        QRhiShaderResourceBindings* bindings = mStageBindings[stage.cursor ? 0 : 1][read].get();
        if (stage.bloom) {
            runBloom(cb, stage, read, stageBatch);
            bindings = stage.bloom->composeBindings[read].get();
        } else if (!stage.cursor) {
            // the smaller copies an effect reads its glow from
            if (!stageBatch) {
                stageBatch = rhi()->nextResourceUpdateBatch();
            }
            stageBatch->generateMips(mChainTex[read].get());
        }
        QRhiRenderTarget* into = last ? renderTarget() : static_cast<QRhiRenderTarget*>(mChainRt[1 - read].get());
        cb->beginPass(into, mClearColor, {1.0f, 0}, stageBatch);
        stageBatch = nullptr;
        cb->setGraphicsPipeline(stage.pipeline.get());
        cb->setViewport(viewport);
        cb->setShaderResources(bindings);
        cb->draw(3);
        cb->endPass();
        read = 1 - read;
    }
    if (t - mChangeTime < csmAnimating || t - mFocusTime < csmAnimating) {
        update();
    }
}

void TConsoleGpuView::releaseResources()
{
    mStages.clear();
    mOffscreenPipeline.reset();
    for (int i = 0; i < 2; ++i) {
        mStageBindings[0][i].reset();
        mStageBindings[1][i].reset();
        mChainRt[i].reset();
        mChainRp[i].reset();
        mChainTex[i].reset();
    }
    mCursorUniforms.reset();
    mEffectUniforms.reset();
    mChainSampler.reset();
    // Baked again with the next QRhi, which may be another API
    mStagesBaked = false;
    mStagePipelinesBuilt = false;
    mPipeline.reset();
    mBindings.reset();
    mRing.reset();
    mOverlay.reset();
    mOverlayDirty = !mOverlayImage.isNull();
    mBackdrop.reset();
    mBackdropDirty = !mBackdropImage.isNull();
    mScratch.reset();
    mSampler.reset();
    mUniforms.reset();
    mNeedsAll = true;
}
