#include "renderer.h"
#include "executor_p.h"
#include "device_p.h"
#include "painters/readback.h"
#ifdef LC_RHI_TEST_FAULTS
#include "tests/faults_p.h"
#endif
#include <QGuiApplication>
#include <QVersionNumber>
#include <rhi/qrhi_platform.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace lc { namespace rhi {
#ifdef LC_RHI_TEST_FAULTS
namespace test {
thread_local Fault activeFault = Fault::None;
thread_local unsigned callbacks = 0;
void setFault(Fault fault) { activeFault = fault; callbacks = 0; }
unsigned callbackCount() { return callbacks; }
}
#endif
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
using viewer::render::Frame;
using viewer::render::Snapshot;
class OwnedFrame {
public:
    explicit OwnedFrame(QRhi* rhi) : device(rhi) {
#ifdef LC_RHI_TEST_FAULTS
        require(test::activeFault != test::Fault::Begin, "RHI begin frame failed");
#endif
        require(device->beginOffscreenFrame(&cb) == QRhi::FrameOpSuccess, "RHI begin frame failed");
    }
    ~OwnedFrame() { if (active) device->endOffscreenFrame(); }
    QRhi::FrameOpResult finish() { active = false; return device->endOffscreenFrame(); }
    QRhiCommandBuffer* cb = nullptr;
private:
    QRhi* device;
    bool active = true;
};
class OffscreenTarget {
public:
    bool matches(QSize size, bool needsStencil) const {
        return texture && texture->pixelSize() == size && (!needsStencil || stencil);
    }
    void release() {
        target.reset(); pass.reset(); stencil.reset(); texture.reset();
    }
    void ensure(QRhi* device, QSize size, bool needsStencil) {
        if (matches(size, needsStencil)) return;
        release();
        texture.reset(device->newTexture(QRhiTexture::RGBA8, size, 1,
            QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        require(texture && texture->create(), "RHI target texture allocation failed");
        if (needsStencil) {
            stencil.reset(device->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
            require(stencil && stencil->create(), "RHI stencil allocation failed");
        }
        QRhiTextureRenderTargetDescription description{QRhiColorAttachment(texture.get())};
        if (stencil) description.setDepthStencilBuffer(stencil.get());
        target.reset(device->newTextureRenderTarget(description));
        require(bool(target), "RHI target allocation failed");
        pass.reset(target->newCompatibleRenderPassDescriptor());
        require(bool(pass), "RHI render pass allocation failed");
        target->setRenderPassDescriptor(pass.get());
        require(target->create(), "RHI render target creation failed");
    }
    QRhiTextureRenderTarget* renderTarget() const { return target.get(); }
    QRhiTexture* colorTexture() const { return texture.get(); }
private:
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiRenderBuffer> stencil;
    std::unique_ptr<QRhiRenderPassDescriptor> pass;
    std::unique_ptr<QRhiTextureRenderTarget> target;
};
}

struct OffscreenRenderer::Impl {
    // These CPU result/callback owners outlive device/backend destruction, even
    // after a failed submit. Never reuse them after a terminal host failure.
    QRhiReadbackResult readback;
    bool completed = false, failed = false;
#ifndef Q_OS_MACOS
    QVulkanInstance instance;
#endif
    std::unique_ptr<QRhi> device;
    detail::Executor executor;
    OffscreenTarget target;
    const std::thread::id owner = std::this_thread::get_id();
    DeviceInfo info;
    ~Impl() { releaseTarget(); }
    void releaseTarget() {
        executor.releasePassPipelines(); // Pipelines depend on the pass descriptor.
        target.release();
    }
    void ensureTarget(QSize size, bool needsStencil) {
        if (!target.matches(size, needsStencil)) executor.releasePassPipelines();
        target.ensure(device.get(), size, needsStencil);
    }
    explicit Impl(Api api, OffscreenOptions options)
        : executor(options.imageCacheEntries, options.imageCacheBytes, options.frameCacheBytes) {
        const int policyLimit=options.textureLimit;
        require(qobject_cast<QGuiApplication*>(QCoreApplication::instance()), "RHI requires a live QGuiApplication");
        require(QString::fromLatin1(qVersion()) == QString::fromLatin1(QT_VERSION_STR), "Private RHI Qt build/runtime mismatch");
#ifdef Q_OS_MACOS
        if (api != Api::Metal) throw std::invalid_argument("This RHI provider requires Metal (no fallback)");
        QRhiMetalInitParams params;
        device.reset(QRhi::create(QRhi::Metal, &params));
#else
        if (api != Api::Vulkan) throw std::invalid_argument("This RHI provider requires Vulkan (no fallback)");
        instance.setApiVersion(instance.supportedApiVersion() >= QVersionNumber(1, 1)
                               ? QVersionNumber(1, 1) : QVersionNumber(1, 0));
        instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        require(instance.create(), "RHI Vulkan instance creation failed");
        QRhiVulkanInitParams params; params.inst = &instance;
        device.reset(QRhi::create(QRhi::Vulkan, &params));
#endif
        require(bool(device), "Requested RHI device creation failed (no fallback)");
        auto limits = detail::deviceTextureLimits(device.get(), api);
        require(device->isTextureFormatSupported(QRhiTexture::RGBA8, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource) &&
                device->supportedSampleCounts().contains(1), "RHI device lacks required RGBA8/readback capabilities");
        if (policyLimit < limits.minimum) throw std::invalid_argument("Texture policy is below the device minimum");
        limits.configuredMaximum = std::min(policyLimit, limits.maximum);
        info=detail::describeDevice(device.get(),api,limits,
                                    executor.shaderIdentity().toStdString());
    }
    void checkOwner() const {
        if (std::this_thread::get_id() != owner) throw std::logic_error("RHI access requires its owner thread");
    }
    Snapshot render(const Frame& f, std::shared_ptr<const Frame> ownerFrame = {}) {
        checkOwner();
        require(!failed, "RHI host has a latched terminal failure");
        viewer::render::validateFrame(f); // Invalid input cannot mutate host/resources.
        if (f.width == 0 || f.height == 0) {
            releaseTarget();
            completed = false; readback = QRhiReadbackResult();
            Snapshot suspended;
            suspended.width = f.width; suspended.height = f.height;
            suspended.targetReady = false;
            return suspended; // No target allocation, pass, submit or accepted pixels.
        }
        if (f.width < info.textureSize.minimum || f.height < info.textureSize.minimum ||
            f.width > info.textureSize.configuredMaximum || f.height > info.textureSize.configuredMaximum)
            throw TextureSizeLimitError(info.textureSize.configuredMaximum, info.textureSize.minimum);
        try {
            const bool needsStencil = executor.needsCoverageStencil(f);
            ensureTarget({f.width, f.height}, needsStencil);
            completed = false; readback = QRhiReadbackResult();
            readback.completed = [this] {
                completed = true;
#ifdef LC_RHI_TEST_FAULTS
                ++test::callbacks;
#endif
            };
            OwnedFrame frame(device.get());
#ifdef LC_RHI_TEST_FAULTS
            require(test::activeFault != test::Fault::AfterBegin, "Injected failure after RHI begin");
#endif
            const auto counts = executor.render(target.renderTarget(), f, frame.cb, std::move(ownerFrame));
            auto* updates = device->nextResourceUpdateBatch();
            updates->readBackTexture(QRhiReadbackDescription(target.colorTexture()), &readback);
            frame.cb->resourceUpdate(updates);
#ifdef LC_RHI_TEST_FAULTS
            require(test::activeFault != test::Fault::QueuedReadback, "Injected failure after RHI readback queue");
#endif
            const auto status = frame.finish();
#ifdef LC_RHI_TEST_FAULTS
            require(test::activeFault != test::Fault::Submit, "RHI submit failed");
            if (test::activeFault == test::Fault::IncompleteReadback) completed = false;
#endif
            require(status == QRhi::FrameOpSuccess, "RHI submit failed");
            require(completed && readback.format == QRhiTexture::RGBA8 && readback.pixelSize == QSize(f.width, f.height) &&
                    readback.data.size() == qsizetype(f.width) * f.height * 4, "Incomplete or invalid RHI readback");
            Snapshot result;
            result.width = f.width; result.height = f.height;
            result.drawCount = counts.draws; result.indexedDrawCount = counts.indexed;
            result.targetReady = bool(target.renderTarget());
            const auto* data = reinterpret_cast<const std::uint8_t*>(readback.data.constData());
            const std::size_t stride = std::size_t(f.width) * 4;
            result.rgba = viewer::render::normalizeReadback(
                {data, std::size_t(readback.data.size()), stride, std::uint64_t(f.width), std::uint64_t(f.height),
                 device->isYUpInFramebuffer() ? viewer::render::RowOrigin::BottomLeft : viewer::render::RowOrigin::TopLeft, 0},
                0, viewer::render::MaxFramePixels * 4);
            return result;
        } catch (...) { failed = true; throw; }
    }
};

OffscreenRenderer::OffscreenRenderer(Api api, OffscreenOptions options)
    : impl(new Impl(api, options)) {}
OffscreenRenderer::~OffscreenRenderer() = default;
namespace {
Frame ownedFrame(const Frame& input, const CachedFrame* previous = nullptr) {
    viewer::render::validateFrame(input);
    Frame result = input;
    for (std::size_t i=0;i<result.images.size();++i) {
        auto& image=result.images[i];
        const auto* old=previous && i<previous->frame().images.size() ? &previous->frame().images[i] : nullptr;
        if (old && (*old)->width==image->width && (*old)->height==image->height && (*old)->rgba==image->rgba)
            image=*old;
        else image=std::make_shared<const viewer::render::ImagePixels>(*image);
    }
    return result;
}
}
CachedFrame::CachedFrame(const Frame& frame) : frame_(ownedFrame(frame)) {}
CachedFrame::CachedFrame(const Frame& frame, const std::shared_ptr<const CachedFrame>& previous)
    : frame_(ownedFrame(frame,previous.get())) {}
Snapshot OffscreenRenderer::render(const Frame& f) { return impl->render(f); }
Snapshot OffscreenRenderer::render(const std::shared_ptr<const CachedFrame>& f) {
    if (!f) throw std::invalid_argument("Missing cached frame");
    return impl->render(f->frame(), std::shared_ptr<const Frame>(f, &f->frame()));
}
void OffscreenRenderer::clearFrameCache() { impl->checkOwner(); impl->executor.clearFrameCache(); }
FrameCacheStats OffscreenRenderer::frameCacheStats() const { impl->checkOwner(); return impl->executor.frameCacheStats(); }
ImageCacheStats OffscreenRenderer::imageCacheStats() const { impl->checkOwner(); return impl->executor.imageCacheStats(); }
DeviceInfo OffscreenRenderer::deviceInfo() const { impl->checkOwner(); return impl->info; }
std::unique_ptr<OffscreenRenderer> createOffscreenRenderer(Api api, OffscreenOptions options) {
    if (options.textureLimit < 1 || options.textureLimit > viewer::render::MaxFrameDimension)
        throw std::invalid_argument("Texture policy must be within the CPU resource bound");
    if (options.imageCacheEntries == 0 || options.imageCacheEntries > MaxImageCacheEntries)
        throw std::invalid_argument("Invalid image cache policy");
    if (!options.imageCacheBytes || options.imageCacheBytes > MaxImageCacheBytes)
        throw std::invalid_argument("Invalid image cache byte policy");
    return std::unique_ptr<OffscreenRenderer>(new OffscreenRenderer(api, options));
}
}}
