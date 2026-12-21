#include "pathrecorder.h"
#include "pathrecorder_p.h"
#include <cmath>
#include <utility>

namespace lc { namespace viewer { namespace render {
using recorder_detail::finitePoint;
using recorder_detail::require;

PathRecorder::PathRecorder(RecordingLimits limits) : _limits(limits) {
    require(limits.elements <= MaxFrameElements && limits.commands <= MaxFrameElements &&
            limits.stackDepth <= 1024 && limits.dashElements <= 1024, "invalid-limits");
}
PathSnapshot PathRecorder::takeSnapshot() && {
    PathSnapshot result{std::move(_state), std::move(_path), std::move(_commands)};
    resetAfterTransfer();
    return result;
}
std::vector<PathCommand> PathRecorder::takeCommands() && {
    auto result = std::move(_commands);
    resetAfterTransfer();
    return result;
}
void PathRecorder::resetAfterTransfer() {
    _state = PaintState{};
    _stack.clear(); _path.clear(); _commands.clear();
    _recordedElements = _recordedDashElements = 0;
    _start = {}; _current = _closed = _hasLine = false;
}
void PathRecorder::reserveElements(std::size_t n) const {
    require(n <= _limits.elements - _recordedElements - _path.size(), "vertex-limit");
}
void PathRecorder::newPath() { _path.clear(); _current = _closed = _hasLine = false; }
void PathRecorder::newSubPath() { _current = _closed = false; }
void PathRecorder::moveTo(Point p) {
    p = _state.transform.point(finitePoint(p, "invalid-point")); reserveElements(1);
    _path.push_back({PathVerb::Move, p}); _start = p; _current = true; _closed = false;
}
void PathRecorder::lineTo(Point p) {
    if (!_current) { moveTo(p); return; }
    p = _state.transform.point(finitePoint(p, "invalid-point")); reserveElements(_closed ? 2 : 1);
    if (_closed) {
        // One range insertion is atomic for these nonthrowing value elements;
        // let vector retain geometric growth instead of reserve(size + n).
        const PathElement elements[] = {{PathVerb::Move, _start}, {PathVerb::Line, p}};
        _path.insert(_path.end(), elements, elements + 2);
    } else _path.push_back({PathVerb::Line, p});
    _closed = false; _hasLine = true;
}
void PathRecorder::closePath() {
    if (!_current || _closed) return;
    reserveElements(1); _path.push_back({PathVerb::Close, _start}); _closed = true;
}
void PathRecorder::rectangle(Point p, double width, double height) {
    finitePoint(p, "invalid-point"); require(std::isfinite(width) && std::isfinite(height), "invalid-point");
    const Point corners[] = {p, {p.x + width, p.y}, {p.x + width, p.y + height}, {p.x, p.y + height}};
    PathElement elements[5];
    for (unsigned i = 0; i < 4; ++i)
        elements[i] = {i == 0 ? PathVerb::Move : PathVerb::Line, _state.transform.point(finitePoint(corners[i], "invalid-point"))};
    elements[4] = {PathVerb::Close, elements[0].point}; reserveElements(5);
    _path.insert(_path.end(), elements, elements + 5); _start = elements[0].point;
    _current = _closed = _hasLine = true;
}
void PathRecorder::append(PathRecorder&& other) {
    if (other._path.empty()) return;
    reserveElements(other._path.size());
    if (_path.empty()) _path = std::move(other._path);
    else _path.insert(_path.end(), other._path.begin(), other._path.end());
    _start = other._start; _current = other._current; _closed = other._closed; _hasLine |= other._hasLine;
}
void PathRecorder::recordCommand(PathCommand command) {
    require(_commands.size() < _limits.commands, "command-limit");
    require(_state.dash.size() <= _limits.elements - _recordedDashElements, "state-limit");
    const auto elements = command.path.size();
    const auto dashElements = _state.dash.size();
    _commands.push_back(std::move(command));
    _recordedElements += elements;
    _recordedDashElements += dashElements;
}
void PathRecorder::paint(PaintOperation operation) {
    if (!_hasLine) { newPath(); return; }
    recordCommand({operation, _state, _path});
    newPath();
}
void PathRecorder::point(Point center,double diameter,PointUnits units) {
    require(std::isfinite(diameter) && diameter>=0,"invalid-point");
    require(units==PointUnits::Physical || units==PointUnits::Model,"invalid-point");
    center=_state.transform.point(finitePoint(center,"invalid-point"));reserveElements(1);
    PathCommand command{PaintOperation::Point,_state,{{PathVerb::Move,center}}};
    command.pointDiameter=diameter;command.pointUnits=units;
    recordCommand(std::move(command));
}
void PathRecorder::stroke() { paint(PaintOperation::Stroke); }
void PathRecorder::fill() { paint(PaintOperation::Fill); }
void PathRecorder::recordDeviceCommand(PathCommand command) {
    require(command.operation == PaintOperation::Fill || command.operation == PaintOperation::Stroke,
            "invalid-paint");
    reserveElements(command.path.size());
    if (!command.path.empty()) recordCommand(std::move(command));
}
void PathRecorder::clearCommands() { _commands.clear(); _recordedElements = _recordedDashElements = 0; }
void PathRecorder::save() {
    require(_stack.size() < _limits.stackDepth, "state-limit"); _stack.push_back(_state);
}
void PathRecorder::restore() {
    require(!_stack.empty(), "state-underflow"); _state = std::move(_stack.back()); _stack.pop_back();
}
void PathRecorder::setTransform(const Transform& t) { t.validate(); _state.transform = t; }
void PathRecorder::resetTransform() { _state.transform = Transform{}; }
void PathRecorder::translate(double x, double y) {
    auto t = _state.transform; const auto d = t.distance({x, y});
    t.tx += d.x; t.ty += d.y; setTransform(t);
}
void PathRecorder::scale(double s) {
    auto t = _state.transform; t.xx *= s; t.xy *= s; t.yx *= s; t.yy *= s; setTransform(t);
}
void PathRecorder::rotate(double r) {
    require(std::isfinite(r), "invalid-transform"); auto t = _state.transform;
    const double c = std::cos(r), s = std::sin(r);
    t.xx = _state.transform.xx * c + _state.transform.xy * s;
    t.xy = -_state.transform.xx * s + _state.transform.xy * c;
    t.yx = _state.transform.yx * c + _state.transform.yy * s;
    t.yy = -_state.transform.yx * s + _state.transform.yy * c; setTransform(t);
}
void PathRecorder::source(double r, double g, double b, double a) {
    for (double v : {r, g, b, a}) require(std::isfinite(v) && v >= 0 && v <= 1, "invalid-color");
    _state.rgba = {{r, g, b, a}};
}
void PathRecorder::lineWidth(double v) {
    require(std::isfinite(v) && v >= 0 && std::isfinite(v + _state.lineWidthCompensation) &&
            v + _state.lineWidthCompensation >= 0, "invalid-line-width"); _state.lineWidth = v;
}
void PathRecorder::lineWidthCompensation(double v) {
    require(std::isfinite(v) && std::isfinite(v + _state.lineWidth) &&
            v + _state.lineWidth >= 0, "invalid-line-width"); _state.lineWidthCompensation = v;
}
void PathRecorder::dash(const std::vector<double>& values, double offset, bool scaled) {
    require(values.size() <= _limits.dashElements, "dash-limit");
    require(std::isfinite(offset), "invalid-dash"); double total = 0;
    for (double v : values) { require(std::isfinite(v) && v >= 0, "invalid-dash"); total += v; }
    require(std::isfinite(total) && (values.empty() || total > 0), "invalid-dash");
    // Keep the caller's odd pattern and signed offset; phase normalization and
    // tessellation belong to R2.2, not a second partial stroke implementation.
    auto copy = values; _state.dash.swap(copy); _state.dashOffset = offset; _state.dashScaled = scaled;
}
}}}
