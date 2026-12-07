#include "pathantialias.h"
#include "pathstroke.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void check(bool ok, const char* code) { if (!ok) throw std::invalid_argument(code); }
bool identity(const Transform& t) {
    return t.xx == 1 && t.xy == 0 && t.yx == 0 && t.yy == 1 && t.tx == 0 && t.ty == 0 &&
           t.origin.x == 0 && t.origin.y == 0;
}
}

bool prepareAnalyticLine(const PathCommand& command, const StrokeStyle& style, PreparedAnalyticLine& output) {
    if (!command.state.antialias || command.operation != PaintOperation::Stroke) return false;

    command.state.transform.validate();
    check((style.cap == StrokeCap::Butt || style.cap == StrokeCap::Round || style.cap == StrokeCap::Square) &&
          (style.join == StrokeJoin::Miter || style.join == StrokeJoin::Round || style.join == StrokeJoin::Bevel) &&
          (style.widthUnits == WidthUnits::Physical || style.widthUnits == WidthUnits::Model) &&
          std::isfinite(style.miterLimit) && style.miterLimit > 0, "invalid-stroke");
    const auto dash = normalizeDash(command.state);
    const double width = command.state.lineWidth + command.state.lineWidthCompensation;
    check(std::isfinite(command.state.lineWidth) && command.state.lineWidth >= 0 &&
          std::isfinite(command.state.lineWidthCompensation) && std::isfinite(width) && width >= 0,
          "invalid-line-width");
    for (double channel : command.state.rgba)
        check(std::isfinite(channel) && channel >= 0 && channel <= 1, "invalid-color");

    if (!identity(command.state.transform) || style.cap != StrokeCap::Butt ||
        style.widthUnits != WidthUnits::Physical || !dash.values.empty() || command.path.size() != 2 ||
        command.path[0].verb != PathVerb::Move || command.path[1].verb != PathVerb::Line)
        return false;

    const Point start = command.path[0].point, end = command.path[1].point;
    check(std::isfinite(start.x) && std::isfinite(start.y) && std::isfinite(end.x) && std::isfinite(end.y),
          "invalid-stroke");
    const double length = std::hypot(end.x - start.x, end.y - start.y);
    check(std::isfinite(length), "invalid-stroke");
    if (length == 0) return false;

    output = {start, end, command.state.rgba, width == 0 ? .5 : width / 2};
    return true;
}
}}}
