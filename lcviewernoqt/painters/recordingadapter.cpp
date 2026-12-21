#include "recordingadapter.h"
#include "geometrycache.h"
#include "regiongeometry.h"
#include "cadentitypath_p.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
RecordingAdapter::RecordingAdapter(ImageResolver resolver, Coordinates coordinates, RecordingLimits limits)
    : recorder_(limits), geometryCache_(new PathGeometryCache(64u * 1024u * 1024u, 4096)),
      imageResolver_(std::move(resolver)), coordinates_(coordinates) {}
RecordingAdapter::~RecordingAdapter() = default;
PathCacheStats RecordingAdapter::geometryCacheStats() const {
    const auto s=geometryCache_->stats();
    return {s.hits,s.misses,s.evictions};
}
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
    if (width_ != int(width) || height_ != int(height)) snapshot_.reset();
    width_ = int(width); height_ = int(height);
}

void RecordingAdapter::acceptSnapshot(Snapshot snapshot) {
    // A host can publish a physical-pixel snapshot for a logical-size painter.
    // Validate the owned payload before replacing the last completed result.
    require(snapshot.targetReady && snapshot.width > 0 && snapshot.height > 0 &&
            snapshot.width <= MaxFrameDimension && snapshot.height <= MaxFrameDimension &&
            std::uint64_t(snapshot.width) * snapshot.height <= MaxFramePixels &&
            snapshot.rgba.size() == std::size_t(snapshot.width) * snapshot.height * 4,
            "invalid-completed-snapshot");
    snapshot_ = std::make_unique<Snapshot>(std::move(snapshot));
}
void RecordingAdapter::clear(double r,double g,double b,double a) {
    for (double c : {r,g,b,a}) require(std::isfinite(c) && c >= 0 && c <= 1, "invalid-color");
    // A full target clear replaces all preceding draws, even for transparent alpha.
    clear_ = {{float(r*a),float(g*a),float(b*a),float(a)}};
    recorder_.clearCommands(); sources_.clear(); hatches_.clear(); imageCommands_.clear();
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
PaintState RecordingAdapter::regionState() const {
    auto state = recorder_.state();
    // Region coordinates are CAD coordinates. The ordinary painter entry points
    // apply this reflection before the recorded transform.
    if (cad()) {
        state.transform.xy = -state.transform.xy;
        state.transform.yy = -state.transform.yy;
        state.transform.origin.y = -state.transform.origin.y;
    }
    return state;
}
void RecordingAdapter::fillRegion(const lc::geo::Region& region) {
    auto state = regionState();
    RegionLimits limits;
    limits.recording = recorder_._limits;
    auto recorded = recordRegion(region, state, limits);
    recorded.boundary.inputPositionBound = recorded.positionBound;
    room(sources_);
    const auto count = recorder_.commands().size();
    recorder_.recordDeviceCommand(std::move(recorded.boundary));
    if (recorder_.commands().size() != count) sources_.push_back(source_);
}
bool RecordingAdapter::hatchRegion(const lc::geo::Region& region,const lc::objects::Pattern& pattern,
                                   double scale,double angle) {
    if (source_) return false;
    require(std::isfinite(scale) && scale > 0 && std::isfinite(angle), "invalid-hatch-scale");
    auto state=regionState();
    RegionLimits limits; limits.recording=recorder_._limits;
    auto regionCommand=recordRegion(region,state,limits);
    regionCommand.boundary.inputPositionBound=regionCommand.positionBound;
    auto tile=recordHatchTile(pattern,state,recorder_._limits);
    if (regionCommand.boundary.path.empty()) return true;
    room(sources_);
    const auto index=recorder_.commands().size();
    auto entry=hatches_.emplace(index,HatchCommand{std::move(tile),scale,angle,regionCommand.visited});
    try { recorder_.recordDeviceCommand(std::move(regionCommand.boundary)); }
    catch (...) { hatches_.erase(entry.first); throw; }
    sources_.push_back({});
    return true;
}
void RecordingAdapter::strokeCadPath(const lc::entity::CADEntity_CSPtr& entity) {
    if (source_) unavailable();
    // Capture in the same device coordinates as ordinary CAD painter calls.
    // Publish only after the complete provider path has been validated.
    PathRecorder part(recorder_._limits);
    part.setTransform(regionState().transform);
    detail::captureCadEntity(part,entity,recorder_._limits,detail::CadEntityPurpose::HatchPattern);
    auto commands=std::move(part).takeCommands();
    if (commands.empty()) return;
    // Geometry already includes the CAD reflection. Stroke widths and dash
    // metrics use the painter's transform, just as for ordinary path calls.
    commands.front().state=recorder_.state();
    room(sources_);
    recorder_.recordDeviceCommand(std::move(commands.front()));
    sources_.push_back({});
}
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
void RecordingAdapter::font_size(double,bool) { unavailable(); }
void RecordingAdapter::select_font_face(const char*,const char*) { unavailable(); }
void RecordingAdapter::text(const char*) { unavailable(); }
TextExtends RecordingAdapter::text_extends(const char*) { unavailable(); }
unsigned char* RecordingAdapter::data() {
    if (!snapshot_) throw std::logic_error("readback-not-ready");
    return snapshot_->rgba.data();
}
void RecordingAdapter::startcaching() { unavailable(); }
void RecordingAdapter::finishcaching(unsigned long) { unavailable(); }
void RecordingAdapter::renderEntityCached(unsigned long) { unavailable(); }
std::vector<std::string> RecordingAdapter::getFontList() const { return {}; }
void RecordingAdapter::addFontsFromPath(const std::vector<std::string>&) { unavailable(); }
}}}
