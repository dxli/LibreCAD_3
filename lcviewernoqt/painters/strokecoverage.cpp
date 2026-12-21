#include "strokecoverage_p.h"
#include <boost/polygon/polygon.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
PreparedFill prepareStrokeCoverage(const PreparedStroke& stroke) {
    namespace bp = boost::polygon;
    using Integer = std::int64_t;
    using IPoint = bp::point_data<Integer>;
    using Polygon = bp::polygon_data<Integer>;
    using PolygonWithHoles = bp::polygon_with_holes_data<Integer>;
    const auto check=[](bool ok,const char* code) { if (!ok) throw std::invalid_argument(code); };
    check(stroke.coverage==StrokeCoverage::UnionBeforeOver && std::isfinite(stroke.positionBound) &&
          stroke.positionBound>=0 && stroke.positionBound<=.25,"invalid-stroke-coverage");
    // The polygon sweep can be quadratic in the number of intersections.
    check(stroke.triangles.size()<=4096,"coverage-work-limit");
    if (stroke.triangles.empty()) { PreparedFill empty;empty.state=stroke.state;return empty; }
    double lx=stroke.triangles.front()[0].x, hx=lx, ly=stroke.triangles.front()[0].y, hy=ly;
    for (const auto& triangle:stroke.triangles) for (Point p:triangle) {
        check(std::isfinite(p.x) && std::isfinite(p.y),"invalid-coverage-geometry");
        lx=std::min(lx,p.x);hx=std::max(hx,p.x);ly=std::min(ly,p.y);hy=std::max(hy,p.y);
    }
    const Point origin{lx/2+hx/2,ly/2+hy/2};
    constexpr double scale=4096;
    // Keep integer products within the polygon library's coordinate domain.
    check(hx-lx<=65536 && hy-ly<=65536 && std::abs(origin.x)<=1e8 &&
          std::abs(origin.y)<=1e8,"coverage-coordinate-limit");
    const auto quantize=[&](Point p) {
        return IPoint(std::llround((p.x-origin.x)*scale),std::llround((p.y-origin.y)*scale));
    };
    bp::polygon_set_data<Integer> polygons;
    for (const auto& triangle:stroke.triangles) {
        IPoint points[]={quantize(triangle[0]),quantize(triangle[1]),quantize(triangle[2])};
        const auto ax=bp::x(points[1])-bp::x(points[0]), ay=bp::y(points[1])-bp::y(points[0]);
        const auto bx=bp::x(points[2])-bp::x(points[0]), by=bp::y(points[2])-bp::y(points[0]);
        if (ax*by==ay*bx) {
            // Preserve thin faces even when all three rounded points become
            // collinear. A one-grid-unit square around each point bounds the
            // expansion without dropping an isolated narrow stroke.
            std::vector<IPoint> hull;
            for (const auto& p:points)
                for (int x:{-1,1}) for (int y:{-1,1})
                    hull.emplace_back(bp::x(p)+x,bp::y(p)+y);
            const auto less=[](const IPoint& a,const IPoint& b) {
                return bp::x(a)<bp::x(b) || (bp::x(a)==bp::x(b) && bp::y(a)<bp::y(b));
            };
            const auto turn=[](const IPoint& a,const IPoint& b,const IPoint& c) {
                return (bp::x(b)-bp::x(a))*(bp::y(c)-bp::y(a))-
                       (bp::y(b)-bp::y(a))*(bp::x(c)-bp::x(a));
            };
            std::sort(hull.begin(),hull.end(),less);
            std::vector<IPoint> ring;
            for (const auto& p:hull) {
                while (ring.size()>1 && turn(ring[ring.size()-2],ring.back(),p)<=0) ring.pop_back();
                ring.push_back(p);
            }
            const auto lower=ring.size();
            for (auto it=hull.rbegin()+1;it!=hull.rend();++it) {
                while (ring.size()>lower && turn(ring[ring.size()-2],ring.back(),*it)<=0) ring.pop_back();
                ring.push_back(*it);
            }
            Polygon polygon;bp::set_points(polygon,ring.begin(),ring.end());polygons.insert(polygon);
            continue;
        }
        Polygon polygon;bp::set_points(polygon,points,points+3);polygons.insert(polygon);
    }
    std::vector<PolygonWithHoles> result;polygons.get(result);
    check(!result.empty(),"precision-limit");
    PathCommand outline{PaintOperation::Fill,stroke.state,{}};
    const auto loop=[&](const auto& polygon) {
        bool first=true;Point start{};
        for (auto it=bp::begin_points(polygon);it!=bp::end_points(polygon);++it) {
            Point p{origin.x+double(bp::x(*it))/scale,origin.y+double(bp::y(*it))/scale};
            if (!first && p.x==start.x && p.y==start.y) break;
            check(outline.path.size()<MaxFrameElements,"vertex-limit");
            outline.path.push_back({first?PathVerb::Move:PathVerb::Line,p});
            if (first) {start=p;first=false;}
        }
        if (!first) outline.path.push_back({PathVerb::Close,start});
    };
    for (const auto& polygon:result) {
        loop(polygon);
        for (auto it=bp::begin_holes(polygon);it!=bp::end_holes(polygon);++it) loop(*it);
    }
    // Input rounding and integer intersection rounding share a conservative bound.
    // Topology is checked on the integer union itself. Carry the conversion
    // error into the final physical-pixel certificate after tessellation.
    auto fill=prepareFill(outline);
    fill.positionBound=std::nextafter(fill.positionBound+stroke.positionBound+4/scale,1.);
    check(fill.positionBound<=.25,"precision-limit");
    check(!fill.triangles.empty(),"precision-limit");
    return fill;
}
}}}
