#include "pathcoverage.h"
#include "pathnumeric_p.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void check(bool ok,const char* code) { if (!ok) throw std::invalid_argument(code); }
bool same(Point a,Point b) { return a.x==b.x && a.y==b.y; }
bool less(Point a,Point b) { return a.x<b.x || (a.x==b.x && a.y<b.y); }
void valid(Point p) {
    for (double v:{p.x,p.y})
        check(std::isfinite(v) && std::abs(v)<=1e8 && (v==0 || std::abs(v)>=1e-80),
              "invalid-coverage-geometry");
}
struct EdgeUse { Point a,b; int direction; };
struct BoundaryEdge { Point start,end,outward; };
struct Incident { Point point; std::size_t edge; bool outgoing; };
bool edgeLess(const EdgeUse& a,const EdgeUse& b) {
    return !same(a.a,b.a)?less(a.a,b.a):less(a.b,b.b);
}
bool incidentLess(const Incident& a,const Incident& b) {
    if (!same(a.point,b.point)) return less(a.point,b.point);
    return a.outgoing<b.outgoing;
}

std::vector<EdgeUse> collectEdges(const std::vector<Triangle>& triangles) {
    std::vector<EdgeUse> uses;
    uses.reserve(triangles.size()*3);
    for (auto triangle:triangles) {
        for (Point p:triangle) valid(p);
        const int winding=detail::orient(triangle[0],triangle[1],triangle[2]);
        check(winding,"degenerate-coverage-triangle");
        if (winding<0) std::swap(triangle[1],triangle[2]);
        for (unsigned i=0;i<3;++i) {
            Point a=triangle[i],b=triangle[(i+1)%3];
            check(!same(a,b),"degenerate-coverage-edge");
            const bool forward=less(a,b);
            if (!forward) std::swap(a,b);
            uses.push_back({a,b,forward?1:-1});
        }
    }
    return uses;
}

std::vector<EdgeUse> splitTJunctions(std::vector<EdgeUse> uses,
                                     const std::vector<Triangle>& triangles,
                                     std::size_t workLimit, std::size_t sortCost,
                                     std::size_t baseWork) {
    std::vector<Point> points;
    points.reserve(triangles.size()*3);
    for (const auto& triangle:triangles) points.insert(points.end(),triangle.begin(),triangle.end());
    std::sort(points.begin(),points.end(),less);
    points.erase(std::unique(points.begin(),points.end(),same),points.end());
    const auto firstX=[&](double x) {
        return std::lower_bound(points.begin(),points.end(),x,[](Point p,double value){return p.x<value;});
    };
    const auto endX=[&](double x) {
        return std::upper_bound(points.begin(),points.end(),x,[](double value,Point p){return value<p.x;});
    };
    std::size_t extraWork=0,splitCount=0;
    const auto charge=[&](std::size_t amount) {
        check(extraWork<=workLimit-baseWork && amount<=workLimit-baseWork-extraWork,"coverage-work-limit");
        extraWork+=amount;
    };
    std::vector<std::size_t> cuts(uses.size());
    for (std::size_t i=0;i<uses.size();++i) {
        const auto& edge=uses[i];
        const double lowY=std::min(edge.a.y,edge.b.y),highY=std::max(edge.a.y,edge.b.y);
        for (auto p=firstX(edge.a.x),end=endX(edge.b.x);p!=end;++p) {
            charge(1);
            if (!same(*p,edge.a) && !same(*p,edge.b) &&
                p->y>=lowY && p->y<=highY && !detail::orient(edge.a,edge.b,*p)) {
                ++cuts[i];++splitCount;charge(sortCost);
            }
        }
    }
    check(splitCount<=MaxFrameElements-uses.size(),"coverage-output-limit");
    const std::size_t original=uses.size(),expanded=original+splitCount;
    uses.resize(expanded);
    std::size_t write=expanded;
    for (std::size_t i=original;i-- > 0;) {
        const auto edge=uses[i];
        const double lowY=std::min(edge.a.y,edge.b.y),highY=std::max(edge.a.y,edge.b.y);
        const std::size_t segments=cuts[i]+1;
        write-=segments;
        std::size_t destination=write+segments;
        Point end=edge.b;
        for (auto p=endX(edge.b.x),first=firstX(edge.a.x);p!=first;) {
            --p;charge(1);
            if (!same(*p,edge.a) && !same(*p,edge.b) &&
                p->y>=lowY && p->y<=highY && !detail::orient(edge.a,edge.b,*p)) {
                uses[--destination]={*p,end,edge.direction};end=*p;
            }
        }
        uses[--destination]={edge.a,end,edge.direction};
        check(destination==write,"coverage-split-accounting");
    }
    check(write==0,"coverage-split-accounting");
    std::sort(uses.begin(),uses.end(),edgeLess);
    return uses;
}

std::vector<BoundaryEdge> extractBoundary(const std::vector<EdgeUse>& uses) {
    std::vector<BoundaryEdge> boundary;
    boundary.reserve(uses.size());
    for (std::size_t i=0;i<uses.size();) {
        std::size_t end=i+1;
        int balance=uses[i].direction;
        while (end<uses.size() && same(uses[i].a,uses[end].a) && same(uses[i].b,uses[end].b))
            balance+=uses[end++].direction;
        check(end-i==1 || (end-i==2 && balance==0),"nonmanifold-coverage-edge");
        if (end-i==1) {
            Point a=balance>0?uses[i].a:uses[i].b;
            Point b=balance>0?uses[i].b:uses[i].a;
            const double dx=b.x-a.x,dy=b.y-a.y,length=std::hypot(dx,dy);
            check(std::isfinite(length) && length>0,"invalid-coverage-edge");
            boundary.push_back({a,b,{dy/length,-dx/length}});
        }
        i=end;
    }
    return boundary;
}

PreparedCoverageBoundary orderBoundary(const std::vector<BoundaryEdge>& boundary,
                                       CoverageLimits limits) {
    if (boundary.empty()) return {};
    check(boundary.size()<=limits.maxOutputElements,"coverage-output-limit");
    std::vector<Incident> incidents;
    incidents.reserve(2*boundary.size());
    for (std::size_t i=0;i<boundary.size();++i) {
        incidents.push_back({boundary[i].start,i,true});
        incidents.push_back({boundary[i].end,i,false});
    }
    std::sort(incidents.begin(),incidents.end(),incidentLess);
    std::vector<std::size_t> next(boundary.size());
    for (std::size_t i=0;i<incidents.size();) {
        std::size_t end=i+1;
        while (end<incidents.size() && same(incidents[i].point,incidents[end].point)) ++end;
        check((end-i)%2==0,"branched-coverage-boundary");
        if (end-i==2) {
            check(incidents[i].outgoing!=incidents[i+1].outgoing,"branched-coverage-boundary");
            next[incidents[incidents[i].outgoing?i+1:i].edge]=
                incidents[incidents[i].outgoing?i:i+1].edge;
        } else {
            // Point contacts have multiple loops. Pair each incoming ray with
            // the next outgoing ray clockwise, keeping the filled side left.
            auto ray=[&](const Incident& a) {return a.outgoing?boundary[a.edge].end:boundary[a.edge].start;};
            const Point p=incidents[i].point;
            auto upper=[&](Point a) {return a.y>p.y || (a.y==p.y && a.x>p.x);};
            std::sort(incidents.begin()+i,incidents.begin()+end,[&](const Incident& a,const Incident& b) {
                const auto u=ray(a),v=ray(b);
                if (upper(u)!=upper(v)) return upper(u);
                return detail::orient(p,u,v)>0;
            });
            for (std::size_t j=i;j<end;++j) {
                const auto& current=incidents[j];const auto& previous=incidents[j==i?end-1:j-1];
                check(current.outgoing!=previous.outgoing &&
                      (upper(ray(current))!=upper(ray(previous)) || detail::orient(p,ray(previous),ray(current))!=0),
                      "branched-coverage-boundary");
                if (!current.outgoing) next[current.edge]=previous.edge;
            }
        }
        i=end;
    }

    PreparedCoverageBoundary result;
    result.edges.reserve(boundary.size());
    std::vector<bool> visited(boundary.size());
    std::size_t outputElements=0;
    for (std::size_t first=0;first<boundary.size();++first) {
        if (visited[first]) continue;
        CoverageLoop loop{result.edges.size(),0};
        std::size_t current=first;
        do {
            check(!visited[current],"branched-coverage-boundary");
            visited[current]=true;
            const auto& edge=boundary[current];
            const auto& following=boundary[next[current]];
            const int turn=detail::orient(edge.start,edge.end,following.end);
            if (!turn) {
                const double ax=edge.end.x-edge.start.x,ay=edge.end.y-edge.start.y;
                const double bx=following.end.x-following.start.x,by=following.end.y-following.start.y;
                check(std::fma(ax,bx,ay*by)>0,"uncertifiable-coverage-corner");
            }
            check(outputElements<limits.maxOutputElements,"coverage-output-limit");
            ++outputElements;
            result.edges.push_back({edge.start,edge.end,edge.outward,{},false});
            ++loop.edgeCount;
            if (turn) {
                check(outputElements<limits.maxOutputElements,"coverage-output-limit");
                ++outputElements;
                result.edges.back().endCorner={following.outward,turn>0};
                result.edges.back().hasCorner=true;
            }
            current=next[current];
        } while (current!=first);
        result.loops.push_back(loop);
    }
    return result;
}
}

PreparedCoverageBoundary prepareCoverageBoundary(const std::vector<Triangle>& triangles,
                                                  CoverageLimits limits) {
    check(limits.maxInputTriangles<=MaxFrameElements/3 && limits.maxOutputElements<=MaxFrameElements &&
          limits.maxWorkUnits<=16*MaxFrameElements,
          "invalid-coverage-limits");
    check(triangles.size()<=limits.maxInputTriangles,"coverage-input-limit");
    const std::size_t count=triangles.size()*3;
    if (!count) return {};
    std::size_t levels=1;
    for (std::size_t n=count;n>1;n=(n+1)/2) ++levels;
    const std::size_t cost=6*levels+10;
    check(count<=limits.maxWorkUnits/cost,"coverage-work-limit");
    const std::size_t baseWork=count*cost;
    auto edges=splitTJunctions(collectEdges(triangles),triangles,limits.maxWorkUnits,cost,baseWork);
    return orderBoundary(extractBoundary(edges),limits);
}
}}}
