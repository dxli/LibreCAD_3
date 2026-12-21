#include "pathhatchtile.h"
#include <boost/polygon/polygon.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <queue>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void check(bool ok,const char* code) { if (!ok) throw std::invalid_argument(code); }
}

PreparedFill clipTiledHatch(const PreparedTiledHatch& hatch,FillLimits limits) {
    using namespace boost::polygon;
    using namespace boost::polygon::operators;
    using Int=std::int64_t;
    using P=point_data<Int>;
    using Poly=polygon_data<Int>;
    using Set=polygon_set_data<Int>;
    const auto& mask=hatch.mask;
    const auto& ink=hatch.ink;
    check(limits.vertices<=MaxFrameElements && limits.work<=4*MaxFrameElements,"invalid-limits");
    check(ink.coverage==StrokeCoverage::UnionBeforeOver,"invalid-stroke-coverage");
    PreparedFill out;out.state=ink.state;out.rule=FillRule::NonZero;
    if (mask.triangles.empty() || ink.triangles.empty()) return out;
    // Local integer coordinates leave room for cross products on every supported compiler.
    const auto m=mask.triangles.size(),n=ink.triangles.size();
    check(hatch.visited<=limits.work && m<=limits.work-hatch.visited &&
          n<=limits.work-hatch.visited-m,"hatch-work-limit");
    const auto count=m+n;
    check(count<=MaxFrameElements/3,"vertex-limit");
    out.visited=hatch.visited+count;
    Point origin=mask.minimum;
    double extent=0;
    auto measure=[&](const auto& triangles) {
        for (const auto& t:triangles) for (Point p:t) {
            check(std::isfinite(p.x) && std::isfinite(p.y),"precision-limit");
            extent=std::max({extent,std::abs(p.x-origin.x),std::abs(p.y-origin.y)});
        }
    };
    measure(mask.triangles);measure(ink.triangles);
    double scale=4096;
    while (extent*scale>33554432 && scale>=512) scale/=2;
    check(std::isfinite(extent) && scale>=512,"precision-limit");
    const double error=std::nextafter(std::max({hatch.positionBound,mask.positionBound,ink.positionBound})+
        4/scale+16*std::numeric_limits<double>::epsilon()*(1+std::abs(origin.x)+std::abs(origin.y)+extent),
        std::numeric_limits<double>::infinity());
    check(error<=.25,"precision-limit");out.positionBound=error;
    struct Box { Int x0,y0,x1,y1; };
    std::vector<Box> boxes;boxes.reserve(count);
    auto polygons=[&](const auto& triangles) {
        Set set;
        for (const auto& t:triangles) {
            P points[3];
            for (int i=0;i<3;++i) points[i]=P(std::llround((t[i].x-origin.x)*scale),std::llround((t[i].y-origin.y)*scale));
            const auto cross=(points[1].x()-points[0].x())*(points[2].y()-points[0].y())-
                             (points[1].y()-points[0].y())*(points[2].x()-points[0].x());
            // Sub-grid triangles collapse to zero area within the stated
            // quantization bound, as can occur at smooth stroke joins.
            if (!cross) continue;
            boxes.push_back({std::min({points[0].x(),points[1].x(),points[2].x()}),
                             std::min({points[0].y(),points[1].y(),points[2].y()}),
                             std::max({points[0].x(),points[1].x(),points[2].x()}),
                             std::max({points[0].y(),points[1].y(),points[2].y()})});
            Poly polygon;set_points(polygon,points,points+3);set.insert(polygon);
        }
        return set;
    };
    auto clipped=polygons(mask.triangles);auto inkSet=polygons(ink.triangles);
    // Charge potential intersections using a sweep. Disjoint triangles do not
    // require pairwise polygon work. Select the axis with fewer projected pairs.
    auto sweep=[&](bool x,bool charge) {
        std::vector<std::size_t> order(boxes.size());std::iota(order.begin(),order.end(),0);
        auto lo=[&](std::size_t i){return x?boxes[i].x0:boxes[i].y0;};
        auto hi=[&](std::size_t i){return x?boxes[i].x1:boxes[i].y1;};
        std::sort(order.begin(),order.end(),[&](auto a,auto b){return lo(a)<lo(b);});
        std::priority_queue<Int,std::vector<Int>,std::greater<Int>> ends;
        std::size_t pairs=0;
        for (auto i:order) {
            while (!ends.empty() && ends.top()<lo(i)) ends.pop();
            if (ends.size()>limits.work-pairs) return limits.work;
            pairs+=ends.size();ends.push(hi(i));
        }
        if (!charge) return pairs;
        std::vector<std::size_t> active;
        for (auto i:order) {
            std::size_t kept=0;
            for (auto j:active) {
                check(out.visited<limits.work,"hatch-work-limit");++out.visited;
                if (hi(j)>=lo(i)) active[kept++]=j;
            }
            active.resize(kept);active.push_back(i);
        }
        return pairs;
    };
    const auto xPairs=sweep(true,false),yPairs=sweep(false,false);
    sweep(xPairs<=yPairs,true);
    clipped &= inkSet;
    std::vector<Poly> trapezoids;clipped.get_trapezoids(trapezoids);
    auto point=[&](const P& p) {return Point{origin.x+double(p.x())/scale,origin.y+double(p.y())/scale};};
    auto cross=[](Point a,Point b,Point c) {return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);};
    for (const auto& poly:trapezoids) {
        std::vector<Point> p;
        for (auto it=begin_points(poly);it!=end_points(poly);++it) {
            const auto q=point(*it);
            if (p.empty() || p.back().x!=q.x || p.back().y!=q.y) p.push_back(q);
        }
        if (p.size()>1 && p.front().x==p.back().x && p.front().y==p.back().y) p.pop_back();
        for (std::size_t i=2;i<p.size();++i) {
            const double area=cross(p[0],p[i-1],p[i]);if (!area) continue;
            check(out.triangles.size()<limits.vertices/3,"vertex-limit");
            Triangle t{{p[0],p[i-1],p[i]}};if (area<0) std::swap(t[1],t[2]);
            if (out.triangles.empty()) out.minimum=out.maximum=t[0];
            for (Point q:t) {out.minimum={std::min(out.minimum.x,q.x),std::min(out.minimum.y,q.y)};
                out.maximum={std::max(out.maximum.x,q.x),std::max(out.maximum.y,q.y)};}
            out.triangles.push_back(t);
        }
    }
    return out;
}
}}}
