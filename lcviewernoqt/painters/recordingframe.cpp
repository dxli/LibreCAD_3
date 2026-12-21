#include "recordingadapter.h"
#include "geometrycache.h"
#include "pathfill.h"
#include "pathstroke.h"
#include "pathoutline.h"
#include "strokecoverage_p.h"
#include "regionhatch.h"
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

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
    const auto physicalCommand = [&](PathCommand c) {
        if (pixelRatio == 1) return c;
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
        return c;
    };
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
                        if (prepareLinearStrokeOutline(c,ring)) {
                            try {
                                geometry = geometryCache_->insert(c, prepareFill(ring,FillRule::NonZero));
                            } catch (const std::invalid_argument& e) {
                                // A self-crossing offset contour needs the general union.
                                if (std::string(e.what())!="unsupported-fill-topology") throw;
                            }
                        }
                        if (!geometry) {
                            auto stroke=prepareStroke(c);
                            // Stroke faces may intersect without sharing edges.
                            // Resolve their union before extracting an AA boundary.
                            if (c.state.antialias && c.operation==PaintOperation::Stroke)
                                geometry=geometryCache_->insert(c,prepareStrokeCoverage(stroke));
                            else geometry=geometryCache_->insert(c,std::move(stroke));
                        }
                    }
                }
                std::visit([&](const auto& mesh) { builder.append(mesh,c.state.rgba); }, *geometry);
            } catch (const std::exception& e) {
                throw std::runtime_error("draw " + std::to_string(i) + " (" +
                    std::to_string(c.path.size()) + " path elements, operation " +
                    std::to_string(int(c.operation)) +
                    "): " + e.what());
            }
        };
        const auto hatch=hatches_.find(i);
        if (hatch != hatches_.end()) {
            RecordedRegion region{commands[i],commands[i].inputPositionBound,hatch->second.visited};
            auto tile=hatch->second.tile;
            if (pixelRatio != 1) {
                region.boundary=physicalCommand(std::move(region.boundary));
                region.positionBound*=pixelRatio;
                tile.state=region.boundary.state;
                // Tile paths stay in model coordinates. Their style must match
                // the physical-space state used by the tiler.
                for (auto& command:tile.commands) {
                    command.state.lineWidth=tile.state.lineWidth;
                    command.state.lineWidthCompensation=tile.state.lineWidthCompensation;
                    command.state.dash=tile.state.dash;
                    command.state.dashOffset=tile.state.dashOffset;
                }
            }
            const auto scale=hatch->second.scale, angle=hatch->second.angle;
            if (tile.state.antialias) {
                auto geometry=geometryCache_->findHatch(region.boundary,tile,scale,angle,region.visited);
                if (!geometry) {
                    auto prepared=prepareRegionHatch(region,tile,scale,angle);
                    geometry=geometryCache_->insertHatch(region.boundary,tile,scale,angle,region.visited,
                                                        clipTiledHatch(prepared));
                }
                builder.append(std::get<PreparedFill>(*geometry),tile.state.rgba);
            } else builder.append(prepareRegionHatch(region,tile,scale,angle));
        } else if (pixelRatio == 1) {
            append(commands[i],sources_[i].get());
        } else {
            PathCommand c=physicalCommand(commands[i]);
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
