#include "pathoutline.h"
#include <algorithm>
#include <cmath>

namespace lc { namespace viewer { namespace render {
namespace {
// Circular arcs can be offset exactly. Reject ellipses and ill conditioned
// conics so the general stroke path retains responsibility for them.
bool arcStroke(const PathCommand& stroke, PathCommand& fill) {
    const auto& p=stroke.path;
    if (p.size()<2 || p.size()>5 || p.front().verb!=PathVerb::Move) return false;
    for (std::size_t i=1;i<p.size();++i)
        if (p[i].verb!=PathVerb::Conic || !std::isfinite(p[i].weight) ||
            p[i].weight<.7 || p[i].weight>1-1e-8 || !std::isfinite(p[i].point.x) ||
            !std::isfinite(p[i].point.y) || !std::isfinite(p[i].control1.x) ||
            !std::isfinite(p[i].control1.y)) return false;
    const auto& first=p[1];
    const double w=first.weight, d=2*(1-w*w);
    const Point center{(p[0].point.x+first.point.x-2*w*w*first.control1.x)/d,
                       (p[0].point.y+first.point.y-2*w*w*first.control1.y)/d};
    const double radius=std::hypot(p[0].point.x-center.x,p[0].point.y-center.y);
    const double width=stroke.state.lineWidth+stroke.state.lineWidthCompensation;
    const double half=width==0 ? .5 : width/2;
    if (!std::isfinite(radius) || !std::isfinite(half) || half<0 || radius<=half) return false;
    if (std::hypot(p.back().point.x-p.front().point.x,p.back().point.y-p.front().point.y)<radius*1e-8)
        return false; // A full open turn needs the general seam handling.
    double direction=0, sweep=0;
    for (std::size_t i=1;i<p.size();++i) {
        const auto a=p[i-1].point,b=p[i].point,c=p[i].control1;
        const double ax=a.x-center.x,ay=a.y-center.y,bx=b.x-center.x,by=b.y-center.y;
        const double cross=(ax/radius)*(by/radius)-(ay/radius)*(bx/radius);
        const double dot=(ax/radius)*(bx/radius)+(ay/radius)*(by/radius);
        sweep+=std::abs(std::atan2(cross,dot));
        const double weight=p[i].weight;
        if (std::abs(std::hypot(bx,by)/radius-1)>1e-8 || std::abs(cross)<1e-8 ||
            (direction && (direction>0)!=(cross>0)) ||
            std::hypot((c.x-center.x)-(ax+bx)/(2*weight*weight),
                       (c.y-center.y)-(ay+by)/(2*weight*weight))>radius*1e-8) return false;
        direction=cross;
    }
    if (sweep>=6.283185307179586-1e-8) return false;
    fill={PaintOperation::Fill,stroke.state,{}};
    auto scale=[&](Point a,double factor) {
        return Point{center.x+(a.x-center.x)*factor,center.y+(a.y-center.y)*factor};
    };
    auto side=[&](double factor,bool reverse,PathVerb start) {
        const auto n=p.size()-1;
        fill.path.push_back({start,scale(p[reverse?n:0].point,factor)});
        for (std::size_t j=0;j<n;++j) {
            const auto i=reverse?n-j:j+1;
            auto e=p[i]; e.point=scale(p[reverse?i-1:i].point,factor);
            e.control1=scale(e.control1,factor); fill.path.push_back(e);
        }
    };
    const bool reverse=direction<0;
    side(1+half/radius,reverse,PathVerb::Move);
    side(1-half/radius,!reverse,PathVerb::Line);
    fill.path.push_back({PathVerb::Close,fill.path.front().point});
    return true;
}
// A circular outline has exact concentric boundaries in target space.
bool circleStroke(const PathCommand& stroke, PathCommand& fill) {
    const auto& p=stroke.path;
    if (stroke.operation!=PaintOperation::Stroke || !stroke.state.dash.empty() ||
        p.size()!=6 || p[0].verb!=PathVerb::Move || p[5].verb!=PathVerb::Close) return false;
    const Point center{(p[0].point.x+p[2].point.x)/2,(p[0].point.y+p[2].point.y)/2};
    const double radius=std::hypot(p[0].point.x-center.x,p[0].point.y-center.y);
    const double width=stroke.state.lineWidth+stroke.state.lineWidthCompensation;
    if (!std::isfinite(radius) || radius<=0 || !std::isfinite(width) || width<0) return false;
    for (int i=1;i<=4;++i) {
        if (p[i].verb!=PathVerb::Conic || std::abs(p[i].weight-std::sqrt(.5))>1e-12) return false;
        const auto a=p[i-1].point,b=p[i].point;
        const double ax=a.x-center.x,ay=a.y-center.y,bx=b.x-center.x,by=b.y-center.y;
        if (std::abs(std::hypot(bx,by)/radius-1)>1e-10 ||
            std::abs((ax/radius)*(bx/radius)+(ay/radius)*(by/radius))>1e-10 ||
            std::hypot((p[i].control1.x-center.x)-(ax+bx),
                       (p[i].control1.y-center.y)-(ay+by))>radius*1e-10) return false;
    }
    const double half=width==0 ? .5 : width/2;
    fill={PaintOperation::Fill,stroke.state,{}};
    auto ring=[&](double factor,bool reverse) {
        auto scale=[&](Point a) { return Point{center.x+(a.x-center.x)*factor,center.y+(a.y-center.y)*factor}; };
        fill.path.push_back({PathVerb::Move,scale(p[0].point)});
        for (int i=1;i<=4;++i) {
            const int segment=reverse?5-i:i;
            auto e=p[segment];
            e.point=scale(reverse?p[segment-1].point:e.point);
            e.control1=scale(e.control1);
            fill.path.push_back(e);
        }
        fill.path.push_back({PathVerb::Close,scale(p[0].point)});
    };
    const bool clockwise=(p[0].point.x-center.x)*(p[1].point.y-center.y)-(p[0].point.y-center.y)*(p[1].point.x-center.x)<0;
    ring(1+half/radius,clockwise);
    if (radius>half) ring(1-half/radius,!clockwise);
    return true;
}
// Offset a simple polyline into a disjoint fill. Short segments and sharp
// joins use the general stroke path, which owns their overlap semantics.
bool polylineStroke(const PathCommand& stroke, PathCommand& fill) {
    const auto& path=stroke.path;
    if (stroke.operation!=PaintOperation::Stroke || !stroke.state.antialias ||
        !stroke.state.dash.empty() || path.size()<2) return false;
    const double width=stroke.state.lineWidth+stroke.state.lineWidthCompensation;
    if (!std::isfinite(width) || width<0) return false;
    const double radius=width==0 ? .5 : width/2;
    const bool closed=(path.back().verb==PathVerb::Close || path.back().verb==PathVerb::Line) &&
        path.back().point.x==path.front().point.x && path.back().point.y==path.front().point.y;
    const std::size_t count=path.size()-(closed?1:0);
    if (count<2 || count>64) return false;
    std::vector<Point> normals, offsets;
    std::vector<double> lengths;
    if (path.front().verb!=PathVerb::Move) return false;
    for (std::size_t i=1;i<path.size();++i) {
        if (path[i].verb!=PathVerb::Line && !(closed && i==path.size()-1 && path[i].verb==PathVerb::Close)) return false;
        const double x=path[i].point.x-path[i-1].point.x, y=path[i].point.y-path[i-1].point.y;
        const double length=std::hypot(x,y);
        if (!std::isfinite(length) || length==0) return false;
        lengths.push_back(length); normals.push_back({-y/length,x/length});
    }
    if (!closed) offsets.push_back({normals.front().x*radius,normals.front().y*radius});
    double winding=0;
    for (std::size_t i=closed?0:1;i<normals.size();++i) {
        const auto previous=(i+normals.size()-1)%normals.size();
        const auto a=normals[previous],b=normals[i];
        const double denominator=1+a.x*b.x+a.y*b.y;
        if (denominator<=0) return false;
        const Point offset={(a.x+b.x)*radius/denominator,(a.y+b.y)*radius/denominator};
        const double size=std::hypot(offset.x,offset.y);
        const double turn=a.x*b.y-a.y*b.x;
        if (closed && turn!=0) {
            if (winding && (turn>0)!=(winding>0)) return false;
            winding=turn;
        }
        if (!std::isfinite(size) || size>10*radius ||
            (!closed && 2*size>=std::min(lengths[previous],lengths[i]))) return false;
        offsets.push_back(offset);
    }
    if (!closed) offsets.push_back({normals.back().x*radius,normals.back().y*radius});
    fill={PaintOperation::Fill,stroke.state,{}};
    if (closed) {
        if (!winding) return false;
        // Clip the inset against every edge. Some edges can disappear before
        // the whole inset does, so intersecting adjacent offset lines is not enough.
        const double inner=winding>0 ? 1 : -1;
        auto contour=[&](double sign,bool reverse) {
            for (std::size_t i=0;i<count;++i) {
                const auto n=reverse?(count-i)%count:i;
                fill.path.push_back({i ? PathVerb::Line : PathVerb::Move,
                    {path[n].point.x+sign*offsets[n].x,path[n].point.y+sign*offsets[n].y}});
            }
            fill.path.push_back({PathVerb::Close,fill.path[fill.path.size()-count].point});
        };
        contour(-inner,winding<0);
        std::vector<Point> inset;
        for (std::size_t i=0;i<count;++i) inset.push_back(path[i].point);
        for (std::size_t j=0;j<count && !inset.empty();++j) {
            const auto base=path[j].point,n=normals[j];
            auto distance=[&](Point p) { return ((p.x-base.x)*n.x+(p.y-base.y)*n.y)*inner-radius; };
            std::vector<Point> clipped;
            Point a=inset.back(); double da=distance(a);
            for (Point b:inset) {
                const double db=distance(b);
                if ((da<0)!=(db<0)) {
                    const double t=da/(da-db);
                    clipped.push_back({a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t});
                }
                if (db>=0) clipped.push_back(b);
                a=b; da=db;
            }
            inset=std::move(clipped);
        }
        if (inset.size()>=3) {
            if (winding>0) std::reverse(inset.begin(),inset.end());
            fill.path.push_back({PathVerb::Move,inset.front()});
            for (std::size_t i=1;i<inset.size();++i) fill.path.push_back({PathVerb::Line,inset[i]});
            fill.path.push_back({PathVerb::Close,inset.front()});
        }
        return true;
    }
    for (std::size_t i=0;i<count;++i)
        fill.path.push_back({i ? PathVerb::Line : PathVerb::Move,
            {path[i].point.x-offsets[i].x,path[i].point.y-offsets[i].y}});
    for (std::size_t i=count;i-- > 0;)
        fill.path.push_back({PathVerb::Line,
            {path[i].point.x+offsets[i].x,path[i].point.y+offsets[i].y}});
    fill.path.push_back({PathVerb::Close,fill.path.front().point});
    return true;
}
}

// A dimension can record several disconnected subpaths in one stroke.
// Fill their outlines together so coverage is still resolved once per draw.
bool prepareLinearStrokeOutline(const PathCommand& stroke, PathCommand& fill) {
    if (stroke.operation!=PaintOperation::Stroke || !stroke.state.antialias ||
        !stroke.state.dash.empty() || stroke.path.empty()) return false;
    std::size_t start=0;
    PathCommand result{PaintOperation::Fill,stroke.state,{}};
    while (start<stroke.path.size()) {
        std::size_t end=start+1;
        while (end<stroke.path.size() && stroke.path[end].verb!=PathVerb::Move) ++end;
        PathCommand part{PaintOperation::Stroke,stroke.state,{}}, outline;
        part.path.assign(stroke.path.begin()+start,stroke.path.begin()+end);
        if (!(circleStroke(part,outline) || arcStroke(part,outline) || polylineStroke(part,outline))) return false;
        result.path.insert(result.path.end(),outline.path.begin(),outline.path.end());
        start=end;
    }
    fill=std::move(result);
    return true;
}
}}}
