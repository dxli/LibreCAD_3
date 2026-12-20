#include "widgetrenderer.h"
#include "renderer.h"
#include "executor_p.h"
#include "device_p.h"
#include <stdexcept>
#include <thread>

namespace lc { namespace rhi {
struct WidgetRenderer::Impl {
    explicit Impl(Api api) : api(api) {
        if (api != Api::Metal && api != Api::Vulkan) throw std::invalid_argument("invalid-widget-api");
    }
    const Api api;
    const std::thread::id owner = std::this_thread::get_id();
    QRhi* device = nullptr;
    std::unique_ptr<detail::Executor> executor;
    void checkThread() const {
        if (owner != std::this_thread::get_id()) throw std::logic_error("widget-renderer-owner-thread");
    }
};
WidgetRenderer::WidgetRenderer(Api api) : impl_(new Impl(api)) {}
WidgetRenderer::~WidgetRenderer() = default;
void WidgetRenderer::release() {
    impl_->checkThread();
    impl_->executor.reset();
    impl_->device = nullptr;
}
DeviceInfo WidgetRenderer::deviceInfo() const {
    impl_->checkThread();
    if (!impl_->device) throw std::logic_error("widget-device-unavailable");
    return detail::describeDevice(impl_->device,impl_->api,detail::deviceTextureLimits(impl_->device,impl_->api),
                                  impl_->executor->shaderIdentity().toStdString());
}
void WidgetRenderer::render(QRhiRenderTarget* target, QRhiCommandBuffer* commands, const viewer::render::Frame& frame) {
    renderFrame(target, commands, frame, {});
}
void WidgetRenderer::render(QRhiRenderTarget* target, QRhiCommandBuffer* commands,
                            const std::shared_ptr<const CachedFrame>& frame) {
    if (!frame) throw std::invalid_argument("Missing cached frame");
    renderFrame(target, commands, frame->frame(), std::shared_ptr<const viewer::render::Frame>(frame, &frame->frame()));
}
void WidgetRenderer::renderFrame(QRhiRenderTarget* target, QRhiCommandBuffer* commands,
                                 const viewer::render::Frame& frame, std::shared_ptr<const viewer::render::Frame> owner) {
    impl_->checkThread();
    viewer::render::validateFrame(frame);
    if (!frame.width || !frame.height) return;
    if (!target || !commands || !target->rhi() || target->rhi() != commands->rhi())
        throw std::invalid_argument("invalid-widget-target");
    if (impl_->device && impl_->device != target->rhi())
        throw std::logic_error("widget-device-changed-without-release");
    if (!impl_->device) {
        detail::deviceTextureLimits(target->rhi(), impl_->api);
        impl_->executor.reset(new detail::Executor);
    }
    impl_->device = target->rhi();
    impl_->executor->render(target,frame,commands,std::move(owner));
}
}}
