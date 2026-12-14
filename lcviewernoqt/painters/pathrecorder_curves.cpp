#include "pathrecorder.h"
#include "pathrecorder_p.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace lc { namespace viewer { namespace render {
using recorder_detail::finitePoint;
using recorder_detail::require;

void PathRecorder::curve(PathElement element) {
    element.point = _state.transform.point(finitePoint(element.point, "invalid-point"));
    element.control1 = _state.transform.point(finitePoint(element.control1, "invalid-point"));
    if (element.verb == PathVerb::Cubic)
        element.control2 = _state.transform.point(finitePoint(element.control2, "invalid-point"));
    const bool restart = !_current || _closed;
    reserveElements(restart ? 2 : 1);
    if (restart) {
        const Point start = _current ? _start : element.control1;
        const PathElement elements[] = {{PathVerb::Move, start}, element};
        _path.insert(_path.end(), elements, elements + 2);
        _start = start;
    } else {
        _path.push_back(element);
    }
    _current = _hasLine = true;
    _closed = false;
}

void PathRecorder::quadraticTo(Point control, Point end) {
    curve({PathVerb::Quadratic, end, control});
}

void PathRecorder::cubicTo(Point control1, Point control2, Point end) {
    curve({PathVerb::Cubic, end, control1, control2});
}

void PathRecorder::bezierSpan(const std::vector<Point>& points, const std::vector<double>& weights) {
    require(weights.empty(), "unsupported-rational-provider");
    require(points.size() >= 2 && points.size() <= 4, "unsupported-span");
    PathRecorder part(_limits);
    part._state = _state;
    part.moveTo(points.front());
    if (points.size() == 2) part.lineTo(points[1]);
    else if (points.size() == 3) part.quadraticTo(points[1], points[2]);
    else part.cubicTo(points[1], points[2], points[3]);
    append(std::move(part));
}

void PathRecorder::arc(Point center, double radius, double start, double end, bool clockwise) {
    require(std::isfinite(start) && std::isfinite(end), "invalid-curve");
    if (start == end) {
        require(std::isfinite(radius) && radius >= 0, "invalid-curve");
        finitePoint(center, "invalid-point");
        return;
    }
    ellipse(center, radius, radius, start, end, 0, clockwise);
}

void PathRecorder::ellipse(Point center, double rx, double ry, double start, double end,
                           double rotation, bool clockwise) {
    constexpr double pi = 3.141592653589793238462643383279502884;
    for (double value : {rx, ry, start, end, rotation}) require(std::isfinite(value), "invalid-curve");
    require(rx >= 0 && ry >= 0, "invalid-curve");
    center = _state.transform.point(finitePoint(center, "invalid-point"));
    if (rx == 0 || ry == 0) return;

    double sweep = end - start;
    require(std::isfinite(sweep), "invalid-curve");
    if (sweep == 0) sweep = clockwise ? -2*pi : 2*pi;
    else if ((clockwise && sweep > 0) || (!clockwise && sweep < 0)) {
        sweep = std::fmod(sweep, 2*pi);
        if (clockwise && sweep > 0) sweep -= 2*pi;
        if (!clockwise && sweep < 0) sweep += 2*pi;
    }
    if (sweep == 0) return;

    const double count = std::ceil(std::abs(sweep) / (pi/2));
    require(count <= double(_limits.elements), "vertex-limit");
    const auto n = static_cast<std::size_t>(count);
    reserveElements(n + (_closed ? 2 : 1));
    const double cr = std::cos(rotation), sr = std::sin(rotation);
    Point u = _state.transform.distance({rx*cr, rx*sr});
    Point v = _state.transform.distance({-ry*sr, ry*cr});
    const double ca = std::cos(start), sa = std::sin(start);
    const Point a = finitePoint({u.x*ca + v.x*sa, u.y*ca + v.y*sa});
    v = finitePoint({-u.x*sa + v.x*ca, -u.y*sa + v.y*ca});
    u = a;
    const double magnitude = std::max({1.0, std::abs(center.x), std::abs(center.y),
        std::abs(u.x), std::abs(u.y), std::abs(v.x), std::abs(v.y)});
    require(64*std::numeric_limits<double>::epsilon()*magnitude < 1.0/64, "precision-limit");
    const auto at = [&](double angle, double weight) {
        return finitePoint({center.x + (u.x*std::cos(angle)+v.x*std::sin(angle))/weight,
                            center.y + (u.y*std::cos(angle)+v.y*std::sin(angle))/weight});
    };
    std::vector<PathElement> elements;
    elements.reserve(n + (_closed ? 2 : 1));
    const Point first = at(0, 1);
    if (_closed) elements.push_back({PathVerb::Move, _start});
    elements.push_back({_current ? PathVerb::Line : PathVerb::Move, first});
    for (std::size_t i = 0; i < n; ++i) {
        const double left = sweep*(double(i)/double(n)), right = sweep*(double(i+1)/double(n));
        const double weight = std::cos((right-left)/2);
        elements.push_back({PathVerb::Conic, at(right, 1), at((left+right)/2, weight), {}, weight});
    }
    // Keep the seam exact so a later close cannot add a spurious short edge.
    if (std::fmod(std::abs(sweep), 2*pi) == 0) elements.back().point = first;
    _path.insert(_path.end(), elements.begin(), elements.end());
    if (!_current) _start = first;
    _current = _hasLine = true;
    _closed = false;
}

void PathRecorder::circle(Point center, double radius) {
    constexpr double tau = 6.283185307179586476925286766559005768;
    PathRecorder part(_limits);
    part._state = _state;
    part.arc(center, radius, 0, tau);
    if (!part._path.empty()) {
        part._path.back().point = part._start;
        part.closePath();
    }
    append(std::move(part));
}

void PathRecorder::polyline(const std::vector<Point>& points, const std::vector<double>& bulges, bool closed) {
    const std::size_t edges = points.empty() ? 0 : points.size() - (closed ? 0 : 1);
    require(bulges.size() == edges, "invalid-bulges");
    require(points.size() <= _limits.elements, "vertex-limit");
    PathRecorder part(_limits);
    part._state = _state;
    if (!points.empty()) part.moveTo(points.front());
    for (std::size_t i = 0; i < edges; ++i) {
        const Point a = finitePoint(points[i], "invalid-point");
        const Point b = finitePoint(points[(i+1)%points.size()], "invalid-point");
        const double bulge = bulges[i];
        require(std::isfinite(bulge), "invalid-bulges");
        const double dx = b.x-a.x, dy = b.y-a.y, length = std::hypot(dx, dy);
        require(std::isfinite(length), "invalid-bulges");
        if (bulge == 0 || length == 0) {
            part.lineTo(b);
            continue;
        }
        part.bulgeTo(_state.transform.point(b), _state.transform.distance({dy, -dx}), bulge);
    }
    if (closed && !points.empty()) part.closePath();
    append(std::move(part));
}

void PathRecorder::bulgeTo(Point end, Point right, double bulge) {
    const Point a = _path.back().point;
    const Point mid = finitePoint({a.x/2+end.x/2, a.y/2+end.y/2}, "invalid-bulges");
    if (std::abs(bulge) <= 0.4142135623730951) {
        const double b2 = bulge*bulge, factor = bulge/(1-b2);
        const Point control = finitePoint({mid.x+right.x*factor, mid.y+right.y*factor}, "invalid-bulges");
        reserveElements(1);
        _path.push_back({PathVerb::Conic, end, control, {}, (1-b2)/(1+b2)});
        _hasLine = true;
        return;
    }
    // Split large bulges to keep control coordinates bounded near a full turn.
    const Point middle = finitePoint({mid.x+right.x*(bulge/2), mid.y+right.y*(bulge/2)}, "invalid-bulges");
    const Point delta = finitePoint({end.x-a.x, end.y-a.y}, "invalid-bulges");
    const Point leftRight = finitePoint({right.x/2-delta.x*(bulge/2), right.y/2-delta.y*(bulge/2)}, "invalid-bulges");
    const Point rightRight = finitePoint({right.x/2+delta.x*(bulge/2), right.y/2+delta.y*(bulge/2)}, "invalid-bulges");
    const double half = bulge/(std::hypot(1., bulge)+1);
    bulgeTo(middle, leftRight, half);
    bulgeTo(end, rightRight, half);
}
}}}
