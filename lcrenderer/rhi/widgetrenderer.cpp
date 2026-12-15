#include "widgetrenderer.h"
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
    detail::Executor executor;
    void checkThread() const {
        if (owner != std::this_thread::get_id()) throw std::logic_error("widget-renderer-owner-thread");
    }
};
WidgetRenderer::WidgetRenderer(Api api) : impl_(new Impl(api)) {}
WidgetRenderer::~WidgetRenderer() = default;
void WidgetRenderer::release() {
    impl_->checkThread();
    impl_.reset(new Impl(impl_->api));
}
DeviceInfo WidgetRenderer::deviceInfo() const {
    impl_->checkThread();
    if (!impl_->device) throw std::logic_error("widget-device-unavailable");
    const int min=impl_->device->resourceLimit(QRhi::TextureSizeMin);
    const int max=impl_->device->resourceLimit(QRhi::TextureSizeMax);
    return detail::describeDevice(impl_->device,impl_->api,{min,max,max},impl_->executor.shaderIdentity().toStdString());
}
void WidgetRenderer::render(QRhiRenderTarget* target, QRhiCommandBuffer* commands, const viewer::render::Frame& frame) {
    impl_->checkThread();
    viewer::render::validateFrame(frame);
    if (!frame.width || !frame.height) return;
    if (!target || !commands || !target->rhi() || target->rhi() != commands->rhi())
        throw std::invalid_argument("invalid-widget-target");
    if (target->rhi()->backend() != (impl_->api == Api::Metal ? QRhi::Metal : QRhi::Vulkan))
        throw std::runtime_error("widget-backend-mismatch");
    if (impl_->device && impl_->device != target->rhi())
        throw std::logic_error("widget-device-changed-without-release");
    impl_->device = target->rhi();
    impl_->executor.render(target,frame,commands);
}
}}
