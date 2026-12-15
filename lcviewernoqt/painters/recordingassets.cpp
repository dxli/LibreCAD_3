#include "recordingadapter.h"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
}

long RecordingAdapter::pattern_create_linear(double x,double y,double u,double v) {
    const auto& t = recorder_.state().transform;
    auto gradient = std::make_shared<LinearGradient>();
    gradient->start = t.point(input({x,y}));
    const auto a=input({x,y}), b=input({u,v});
    x=a.x; y=a.y; u=b.x; v=b.y;
    // A gradient is a scalar field: transform its normal by the inverse
    // transpose, which also handles reflection and nonuniform scale.
    const double dx = u-x, dy = v-y, length = std::hypot(dx,dy);
    require(std::isfinite(length) && length > 0, "invalid-gradient");
    const auto ix = t.inverseDistance({1,0}), iy = t.inverseDistance({0,1});
    const double gx = (dx/length)*ix.x + (dy/length)*ix.y;
    const double gy = (dx/length)*iy.x + (dy/length)*iy.y;
    const double norm = std::hypot(gx,gy);
    require(std::isfinite(norm) && norm > 0, "invalid-gradient");
    gradient->end = {gradient->start.x + (gx/norm)*(length/norm),
                     gradient->start.y + (gy/norm)*(length/norm)};
    require(std::isfinite(gradient->end.x) && std::isfinite(gradient->end.y) &&
            (gradient->start.x != gradient->end.x || gradient->start.y != gradient->end.y), "invalid-gradient");
    require(nextPattern_ < std::numeric_limits<long>::max() && patterns_.size() < 1024, "pattern-limit");
    const long id = ++nextPattern_; patterns_.emplace(id,std::move(gradient)); return id;
}
void RecordingAdapter::pattern_add_color_stop_rgba(long id,double offset,double r,double g,double b,double a) {
    auto it = patterns_.find(id); require(it != patterns_.end(), "invalid-pattern");
    for (double c : {offset,r,g,b,a}) require(std::isfinite(c) && c >= 0 && c <= 1, "invalid-gradient");
    auto& stops = it->second->stops;
    require(stops.size() < 1024, "gradient-limit");
    // Copy on write preserves saved sources and already selected snapshots.
    if (it->second.use_count() != 1) it->second = std::make_shared<LinearGradient>(*it->second);
    it->second->stops.push_back({offset,{{r,g,b,a}}});
}
void RecordingAdapter::set_pattern_source(long id) {
    auto it = patterns_.find(id); require(it != patterns_.end(), "invalid-pattern");
    // Validate at selection; later edits to the pattern do not change this source.
    source_ = std::make_shared<LinearGradient>(prepareLinearGradient(*it->second));
}
void RecordingAdapter::pattern_destroy(long id) { require(patterns_.erase(id) != 0, "invalid-pattern"); }
long RecordingAdapter::image_create(const std::string& name) {
    if (!imageResolver_) throw std::logic_error("unsupported-painter-operation");
    auto existing = imageNames_.find(name);
    if (existing != imageNames_.end()) return existing->second;
    require(images_.size() < 4096 && nextImage_ < std::numeric_limits<long>::max(), "image-budget-limit");
    auto image = imageResolver_(name);
    if (!image) return -1;
    require(image->width > 0 && image->height > 0 && image->width <= 16384 && image->height <= 16384 &&
            std::size_t(image->width) <= 64u*1024u*1024u/4/std::size_t(image->height) &&
            image->rgba.size() == std::size_t(image->width)*image->height*4, "invalid-image-asset");
    require(image->rgba.size() <= 256u*1024u*1024u-imageBytes_, "image-budget-limit");
    const long id = ++nextImage_;
    images_.emplace(id,image);
    try { imageNames_.emplace(name,id); } catch (...) { images_.erase(id); throw; }
    imageBytes_ += image->rgba.size(); return id;
}
void RecordingAdapter::image_destroy(long id) {
    auto it = images_.find(id); require(it != images_.end(), "invalid-image-handle");
    imageBytes_ -= it->second->rgba.size(); images_.erase(it);
    for (auto name = imageNames_.begin(); name != imageNames_.end(); ++name)
        if (name->second == id) { imageNames_.erase(name); break; }
}
void RecordingAdapter::clearImageCache() {
    images_.clear(); imageNames_.clear(); imageBytes_=0;
}
void RecordingAdapter::image(long id,double ux,double uy,double vx,double vy,double x,double y) {
    auto it = images_.find(id); require(it != images_.end(), "invalid-image-handle");
    require(imageCommands_.size() < MaxFrameElements/6, "vertex-limit");
    const auto& t = recorder_.state().transform;
    const double w = it->second->width, h = it->second->height;
    // CAD base is the lower left; stored pixels start at the upper left.
    const auto origin = t.point(input({x+vx*h,y+vy*h}));
    const auto u = t.distance(input({ux*w,uy*w})), v = t.distance(input({-vx*h,-vy*h}));
    require(u.x*v.y != u.y*v.x, "invalid-image-placement");
    drawImage(it->second,origin,u,v);
}
void RecordingAdapter::drawImage(std::shared_ptr<const ImagePixels> pixels, Point origin, Point u, Point v) {
    require(pixels && imageCommands_.size() < MaxFrameElements/6, "image-budget-limit");
    imageCommands_.push_back({recorder_.commands().size(),std::move(pixels),origin,u,v});
}
}}}
