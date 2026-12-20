#include "recordingadapter.h"
#include "geometrycache.h"
#include "pathfill.h"
#include "pathstroke.h"
#include "pathoutline.h"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
}

Frame RecordingAdapter::prepareFrame(double pixelRatio) const {
    require(std::isfinite(pixelRatio) && pixelRatio > 0 &&
            width_*pixelRatio <= std::numeric_limits<int>::max() &&
            height_*pixelRatio <= std::numeric_limits<int>::max(), "invalid-pixel-ratio");
    PreparedFrameBuilder builder(int(std::lround(width_*pixelRatio)),
                                 int(std::lround(height_*pixelRatio)),clear_);
    const auto scaled = [pixelRatio](Point p) -> Point { return {p.x*pixelRatio,p.y*pixelRatio}; };
    const auto& commands = recorder_.commands();
    require(commands.size() == sources_.size(), "invalid-command-state");
    std::size_t imageIndex = 0;
    for (std::size_t i = 0; i <= commands.size(); ++i) {
        while (imageIndex < imageCommands_.size() && imageCommands_[imageIndex].before == i) {
            const auto& image = imageCommands_[imageIndex++];
            builder.appendImage(image.image,scaled(image.origin),scaled(image.u),scaled(image.v));
        }
        if (i == commands.size()) break;
        // The recording stays in logical coordinates so input and CAD transforms
        // remain independent of the screen. Prepare geometry at physical scale.
        const auto append = [&](const PathCommand& c, const LinearGradient* gradient) {
            try {
                if (gradient) {
                    builder.append(prepareGradientFill(c,*gradient,FillRule::EvenOdd,{},c.inputPositionBound));
                    return;
                }
                auto geometry = geometryCache_->find(c);
                if (!geometry) {
                    if (c.operation == PaintOperation::Fill)
                        geometry = geometryCache_->insert(c, prepareFill(c,FillRule::EvenOdd,{},c.inputPositionBound));
                    else {
                        PathCommand ring;
                        if (prepareLinearStrokeOutline(c,ring))
                            geometry = geometryCache_->insert(c, prepareFill(ring,FillRule::NonZero));
                        else geometry = geometryCache_->insert(c, prepareStroke(c));
                    }
                }
                std::visit([&](const auto& mesh) { builder.append(mesh, c.state.rgba); }, *geometry);
            } catch (const std::exception& e) {
                throw std::runtime_error("draw " + std::to_string(i) + " (" +
                    std::to_string(c.path.size()) + " path elements, operation " +
                    std::to_string(int(c.operation)) +
                    "): " + e.what());
            }
        };
        if (pixelRatio == 1) {
            append(commands[i],sources_[i].get());
        } else {
            PathCommand c = commands[i];
            for (auto& e : c.path) {
                e.point=scaled(e.point); e.control1=scaled(e.control1); e.control2=scaled(e.control2);
            }
            auto& t=c.state.transform;
            t.xx*=pixelRatio; t.xy*=pixelRatio; t.yx*=pixelRatio; t.yy*=pixelRatio;
            t.tx*=pixelRatio; t.ty*=pixelRatio;
            c.state.lineWidth*=pixelRatio; c.state.lineWidthCompensation*=pixelRatio;
            c.inputPositionBound*=pixelRatio;
            if (c.state.dashScaled) {
                for (auto& d : c.state.dash) d*=pixelRatio;
                c.state.dashOffset*=pixelRatio;
            }
            if (c.pointUnits == PointUnits::Physical) c.pointDiameter*=pixelRatio;
            if (sources_[i]) {
                LinearGradient gradient=*sources_[i];
                gradient.start=scaled(gradient.start); gradient.end=scaled(gradient.end);
                append(c,&gradient);
            } else append(c,nullptr);
        }
    }
    return std::move(builder).finish();
}
}}}
