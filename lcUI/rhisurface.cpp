#include "rhisurface.h"
#include <stdexcept>
#include <utility>

namespace lc { namespace ui {
namespace {
QRhiWidget::Api widgetApi(rhi::Api api) {
    switch (api) {
    case rhi::Api::Metal: return QRhiWidget::Api::Metal;
    case rhi::Api::Vulkan: return QRhiWidget::Api::Vulkan;
    case rhi::Api::Unknown: break;
    }
    throw std::invalid_argument("invalid widget API");
}
}

RhiSurface::RhiSurface(QWidget* parent, rhi::Api api, Callbacks callbacks)
    : QRhiWidget(parent), callbacks_(std::move(callbacks)), renderer_(api) {
    setApi(widgetApi(api));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QRhiWidget::frameSubmitted, this, [this] {
        if (rendered_ && !failed_) callbacks_.submitted();
    });
    connect(this, &QRhiWidget::renderFailed, this, [this] {
        fail(tr("Renderer initialization failed"));
    });
}

rhi::DeviceInfo RhiSurface::deviceInfo() const { return renderer_.deviceInfo(); }

void RhiSurface::initialize(QRhiCommandBuffer*) {
    // A new target may have a different pass descriptor.
    releaseResources();
    callbacks_.resized();
}

void RhiSurface::releaseResources() {
    renderer_.release();
    frame_.reset();
    failed_ = rendered_ = false;
    callbacks_.detached();
}

void RhiSurface::render(QRhiCommandBuffer* commands) {
    rendered_ = false;
    if (failed_ || !renderTarget()) return;
    try {
        auto frame = callbacks_.frame(devicePixelRatioF());
        if (!frame.width || !frame.height) return;
        if (!frame_ || !viewer::render::sameFrame(frame_->frame(),frame))
            frame_ = std::make_shared<const rhi::CachedFrame>(frame,frame_);
        renderer_.render(renderTarget(), commands, frame_);
        rendered_ = true;
        callbacks_.rendered();
    } catch (const std::exception& e) {
        fail(QString::fromUtf8(e.what()));
    }
}

void RhiSurface::fail(const QString& message) {
    if (failed_) return;
    failed_ = true;
    rendered_ = false;
    callbacks_.detached();
    callbacks_.failed(message);
}
}}
