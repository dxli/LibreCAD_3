#pragma once
#include "api.h"
#include "deviceinfo.h"
#include <memory>

class QRhiRenderTarget;
class QRhiCommandBuffer;
namespace lc { namespace viewer { namespace render { struct Frame; }}}
namespace lc { namespace rhi {
class CachedFrame;
// Borrowed Qt widget frame. Destroy/reset on the render owner thread before
// Qt destroys or changes the device. The caller owns frame submission.
class WidgetRenderer {
public:
    explicit WidgetRenderer(Api api);
    ~WidgetRenderer();
    WidgetRenderer(const WidgetRenderer&) = delete;
    WidgetRenderer& operator=(const WidgetRenderer&) = delete;
    void render(QRhiRenderTarget* target, QRhiCommandBuffer* commands, const viewer::render::Frame& frame);
    void render(QRhiRenderTarget* target, QRhiCommandBuffer* commands, const std::shared_ptr<const CachedFrame>& frame);
    void release();
    DeviceInfo deviceInfo() const;
private:
    void renderFrame(QRhiRenderTarget*, QRhiCommandBuffer*, const viewer::render::Frame&,
                     std::shared_ptr<const viewer::render::Frame> owner);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}}
