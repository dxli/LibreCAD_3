#pragma once

#include "api.h"
#include "painters/renderframe.h"
#include "widgetrenderer.h"
#include "renderer.h"
#include <QRhiWidget>
#include <functional>

namespace lc { namespace ui {
// The surface owns only Qt/RHI resources. The viewer supplies document frames
// and receives lifecycle notifications on the GUI thread.
class RhiSurface final : public QRhiWidget {
public:
    struct Callbacks {
        std::function<void()> resized, detached, rendered, submitted;
        std::function<viewer::render::Frame(double)> frame;
        std::function<void(const QString&)> failed;
    };

    RhiSurface(QWidget* parent, rhi::Api api, Callbacks callbacks);
    rhi::DeviceInfo deviceInfo() const;

protected:
    void initialize(QRhiCommandBuffer* commands) override;
    void releaseResources() override;
    void render(QRhiCommandBuffer* commands) override;

private:
    void fail(const QString& message);
    Callbacks callbacks_;
    rhi::WidgetRenderer renderer_;
    std::shared_ptr<const rhi::CachedFrame> frame_;
    bool failed_ = false;
    bool rendered_ = false;
};
}}
