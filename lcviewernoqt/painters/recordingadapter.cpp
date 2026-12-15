#include "recordingadapter.h"
#include "pathfill.h"
#include "pathstroke.h"
#include "pathoutline.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
[[noreturn]] void unavailable() { throw std::logic_error("unsupported-painter-operation"); }
template<class F> void convert(double* x, double* y, F f) {
    require(x && y, "invalid-point");
    const Point p = f(Point{*x,*y});
    *x = p.x; *y = p.y;
}
template<class T> void room(std::vector<T>& values) {
    if (values.size() == values.capacity())
        values.reserve(std::max<std::size_t>(1,values.size()*2));
}

}

void RecordingAdapter::new_device_size(unsigned int width,unsigned int height) {
    require(width <= unsigned(std::numeric_limits<int>::max()) &&
            height <= unsigned(std::numeric_limits<int>::max()), "invalid-size");
    width_ = int(width); height_ = int(height);
}
void RecordingAdapter::clear(double r,double g,double b,double a) {
    for (double c : {r,g,b,a}) require(std::isfinite(c) && c >= 0 && c <= 1, "invalid-color");
    // A full target clear replaces all preceding draws, even for transparent alpha.
    clear_ = {{float(r*a),float(g*a),float(b*a),float(a)}};
    recorder_.clearCommands(); sources_.clear(); imageCommands_.clear();
}
void RecordingAdapter::source_rgba(double r,double g,double b,double a) {
    recorder_.source(r,g,b,a); source_.reset();
}
void RecordingAdapter::user_to_device(double* x,double* y) {
    convert(x,y,[&](Point p){ return recorder_.state().transform.point(input(p)); });
}
void RecordingAdapter::device_to_user(double* x,double* y) {
    convert(x,y,[&](Point p){ return input(recorder_.state().transform.inversePoint(p)); });
}
void RecordingAdapter::user_to_device_distance(double* x,double* y) {
    convert(x,y,[&](Point p){ return recorder_.state().transform.distance(input(p)); });
}
void RecordingAdapter::device_to_user_distance(double* x,double* y) {
    convert(x,y,[&](Point p){ return input(recorder_.state().transform.inverseDistance(p)); });
}
void RecordingAdapter::getTranslate(double* x,double* y) {
    require(x && y, "invalid-point");
    const auto p = recorder_.state().transform.point({}); *x = p.x; *y = p.y;
}
void RecordingAdapter::save() {
    saved_.push_back(source_);
    try { recorder_.save(); } catch (...) { saved_.pop_back(); throw; }
}
void RecordingAdapter::restore() {
    require(!saved_.empty(), "state-underflow");
    recorder_.restore(); source_ = std::move(saved_.back()); saved_.pop_back();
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
void RecordingAdapter::paint(bool fill) {
    if (source_ && !fill) unavailable();
    // Reserve first so command and source stay aligned if allocation fails.
    room(sources_);
    const auto count = recorder_.commands().size();
    if (fill) recorder_.fill(); else recorder_.stroke();
    if (recorder_.commands().size() != count) sources_.push_back(source_);
}
void RecordingAdapter::stroke() { paint(false); }
void RecordingAdapter::fill() { paint(true); }
void RecordingAdapter::point(double x,double y,double size,bool device) {
    if (source_) unavailable();
    room(sources_);
    recorder_.point(input({x,y}),size,device ? PointUnits::Physical : PointUnits::Model);
    sources_.push_back({});
}
void RecordingAdapter::set_dash(const double* values,int count,double offset,bool scaled) {
    require(count >= 0 && count <= 1024 && (count == 0 || values), "invalid-dash");
    std::vector<double> dash;
    if (count) dash.assign(values,values+count);
    recorder_.dash(dash,offset,scaled);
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
                if (gradient) builder.append(prepareGradientFill(c,*gradient));
                else if (c.operation == PaintOperation::Fill) builder.append(prepareFill(c));
                else {
                    PathCommand ring;
                    if (prepareLinearStrokeOutline(c,ring))
                        builder.append(prepareFill(ring,FillRule::NonZero));
                    else builder.append(prepareStroke(c));
                }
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
void RecordingAdapter::font_size(double,bool) { unavailable(); }
void RecordingAdapter::select_font_face(const char*,const char*) { unavailable(); }
void RecordingAdapter::text(const char*) { unavailable(); }
TextExtends RecordingAdapter::text_extends(const char*) { unavailable(); }
unsigned char* RecordingAdapter::data() { unavailable(); }
long RecordingAdapter::image_create(const std::string& name) {
    if (!imageResolver_) unavailable();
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
void RecordingAdapter::startcaching() { unavailable(); }
void RecordingAdapter::finishcaching(unsigned long) { unavailable(); }
void RecordingAdapter::renderEntityCached(unsigned long) { unavailable(); }
std::vector<std::string> RecordingAdapter::getFontList() const { return {}; }
void RecordingAdapter::addFontsFromPath(const std::vector<std::string>&) { unavailable(); }
}}}
