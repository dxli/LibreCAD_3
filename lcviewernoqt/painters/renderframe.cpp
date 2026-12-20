#include "renderframe.h"
#include <cstring>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
template<class T> bool samePacked(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size()==b.size() && (a.empty() || std::memcmp(a.data(),b.data(),a.size()*sizeof(T))==0);
}
}

bool sameFrame(const Frame& a, const Frame& b) {
    static_assert(sizeof(Vertex)==6*sizeof(float) && sizeof(ImageVertex)==4*sizeof(float) &&
                  sizeof(AnalyticLine)==10*sizeof(float), "packed frame comparison");
    if (a.width!=b.width || a.height!=b.height || a.clear!=b.clear ||
        !samePacked(a.vertices,b.vertices) || !samePacked(a.analyticLines,b.analyticLines) ||
        !samePacked(a.coverageBoundaries,b.coverageBoundaries) || a.indices!=b.indices ||
        !samePacked(a.imageVertices,b.imageVertices) || a.draws.size()!=b.draws.size() ||
        a.images.size()!=b.images.size()) return false;
    for (std::size_t i=0;i<a.draws.size();++i) {
        const auto& x=a.draws[i]; const auto& y=b.draws[i];
        if (x.first!=y.first || x.count!=y.count || x.source!=y.source || x.coverage!=y.coverage ||
            x.colorEncoding!=y.colorEncoding || x.stencilMask.first!=y.stencilMask.first ||
            x.stencilMask.count!=y.stencilMask.count || x.boundary.first!=y.boundary.first ||
            x.boundary.count!=y.boundary.count || x.image!=y.image) return false;
    }
    for (std::size_t i=0;i<a.images.size();++i) {
        const auto& x=a.images[i]; const auto& y=b.images[i];
        if (x==y) continue;
        if (!x || !y || x->width!=y->width || x->height!=y->height || x->rgba!=y->rgba) return false;
    }
    return true;
}
void validateFrame(const Frame& f) {
    if (f.width < 0 || f.height < 0 || f.width > MaxFrameDimension || f.height > MaxFrameDimension ||
        std::uint64_t(f.width) * std::uint64_t(f.height) > MaxFramePixels ||
        f.vertices.size() > MaxFrameElements || f.analyticLines.size() > MaxFrameElements - f.vertices.size() ||
        f.coverageBoundaries.size() > MaxFrameElements - f.vertices.size() - f.analyticLines.size() ||
        f.indices.size() > MaxFrameElements || f.imageVertices.size() > MaxFrameElements ||
        f.images.size() > MaxFrameImages ||
        f.draws.size() > MaxFrameElements ||
        (f.draws.empty() && (!f.analyticLines.empty() || !f.coverageBoundaries.empty() ||
         (f.indices.empty() ? f.vertices.size() % 3 != 0 : f.indices.size() % 3 != 0))) ||
        ((f.width == 0 || f.height == 0) && (!f.vertices.empty() || !f.analyticLines.empty() ||
         !f.coverageBoundaries.empty() || !f.indices.empty() || !f.draws.empty() ||
         !f.imageVertices.empty() || !f.images.empty())))
        throw std::invalid_argument("Invalid frame dimensions or resource limit");
    const auto color = [](float r, float g, float b, float a, bool premultiplied) {
        return std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a) &&
               r >= 0 && r <= 1 && g >= 0 && g <= 1 && b >= 0 && b <= 1 && a >= 0 && a <= 1 &&
               (!premultiplied || (r <= a && g <= a && b <= a));
    };
    if (!color(f.clear[0], f.clear[1], f.clear[2], f.clear[3], true))
        throw std::invalid_argument("Frame clear requires premultiplied finite RGBA");
    for (auto index : f.indices)
        if (index >= f.vertices.size()) throw std::invalid_argument("Frame triangle index is out of range");
    for (const auto& v : f.vertices)
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || std::abs(v.x) > 1e8f || std::abs(v.y) > 1e8f ||
            !color(v.r, v.g, v.b, v.a, false))
            throw std::invalid_argument("Frame vertex requires finite coordinates and RGBA in [0,1]");
    for (const auto& v : f.coverageBoundaries)
        if (!validCoverageBoundary(v))
            throw std::invalid_argument("Frame coverage boundary is invalid");
    std::size_t imageBytes = 0;
    for (const auto& image : f.images) {
        if (!image || !validImagePixels(*image) || image->rgba.size() > MaxFrameImageBytes-imageBytes)
            throw std::invalid_argument("Invalid frame image");
        imageBytes += image->rgba.size();
        for (std::size_t i=0;i<image->rgba.size();i+=4)
            if (image->rgba[i] > image->rgba[i+3] || image->rgba[i+1] > image->rgba[i+3] ||
                image->rgba[i+2] > image->rgba[i+3]) throw std::invalid_argument("Invalid image alpha");
    }
    for (const auto& v : f.imageVertices)
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || std::abs(v.x)>1e8f || std::abs(v.y)>1e8f ||
            !std::isfinite(v.u) || !std::isfinite(v.v) || v.u<0 || v.u>1 || v.v<0 || v.v>1)
            throw std::invalid_argument("Invalid image vertex");
    if (f.draws.empty()) for (const auto& v : f.vertices)
        if (!color(v.r, v.g, v.b, v.a, true))
            throw std::invalid_argument("Implicit frame draw requires premultiplied RGBA");

    std::size_t referenced = 0, boundaryReferenced = 0;
    for (const auto& draw : f.draws) {
        const bool lines = draw.source == DrawSource::AnalyticLines;
        const bool image = draw.source == DrawSource::Image;
        const bool indexed = draw.source == DrawSource::Indices;
        const std::size_t size = image ? f.imageVertices.size() : lines ? f.analyticLines.size() : indexed ? f.indices.size() : f.vertices.size();
        const std::size_t boundaryCount = draw.boundary.count;
        if ((draw.source != DrawSource::Vertices && !indexed && !lines && !image) ||
            (image ? (draw.image >= f.images.size() || draw.coverage != Coverage::Triangles ||
                       draw.colorEncoding != ColorEncoding::Premultiplied || draw.hasStencilMask()) : draw.image != 0) ||
            (draw.coverage != Coverage::Triangles && draw.coverage != Coverage::Union &&
             draw.coverage != Coverage::PartitionedUnion) ||
            (draw.colorEncoding != ColorEncoding::Premultiplied && draw.colorEncoding != ColorEncoding::Straight) ||
            draw.count == 0 || (!lines && draw.count % 3 != 0) || draw.first > size || draw.count > size - draw.first ||
            draw.count > MaxFrameElements - referenced ||
            boundaryCount > f.coverageBoundaries.size() ||
            (!draw.hasBoundaryCoverage() && draw.boundary.first != 0) ||
            (draw.hasBoundaryCoverage() &&
             (draw.source != DrawSource::Vertices || !resolvesCoverage(draw.coverage) || draw.hasStencilMask() ||
              boundaryCount < 3 ||
              draw.boundary.first > f.coverageBoundaries.size() ||
              boundaryCount > f.coverageBoundaries.size() - draw.boundary.first ||
              draw.boundary.first != boundaryReferenced ||
              boundaryCount > MaxFrameElements - referenced - draw.count)) ||
            (draw.hasStencilMask() && (indexed || lines || draw.coverage != Coverage::Union ||
             draw.stencilMask.count % 3 != 0 ||
             draw.colorEncoding != ColorEncoding::Premultiplied ||
             draw.stencilMask.first > f.vertices.size() ||
             draw.stencilMask.count > f.vertices.size() - draw.stencilMask.first ||
             draw.stencilMask.count > MaxFrameElements - referenced - draw.count ||
             (draw.stencilMask.first < draw.first + draw.count &&
              draw.first < draw.stencilMask.first + draw.stencilMask.count))) ||
            (!draw.hasStencilMask() && draw.stencilMask.first))
            throw std::invalid_argument("Invalid frame draw range or resource limit");
        referenced += draw.count;
        referenced += draw.stencilMask.count;
        referenced += boundaryCount;
        if (draw.hasBoundaryCoverage()) {
            boundaryReferenced += boundaryCount;
        }
        if (image) continue;
        if (lines) {
            if (draw.coverage != Coverage::Triangles || draw.colorEncoding != ColorEncoding::Premultiplied ||
                draw.hasStencilMask())
                throw std::invalid_argument("Analytic line ranges require direct premultiplied coverage");
            for (std::size_t i = 0; i < draw.count; ++i) {
                const auto& v = f.analyticLines[draw.first + i];
                if (!std::isfinite(v.ax) || !std::isfinite(v.ay) || !std::isfinite(v.bx) || !std::isfinite(v.by) ||
                    std::abs(v.ax) > 1e8f || std::abs(v.ay) > 1e8f || std::abs(v.bx) > 1e8f || std::abs(v.by) > 1e8f ||
                    (v.ax == v.bx && v.ay == v.by) || !std::isfinite(v.radius) ||
                    v.radius <= 0 || v.radius > 1e8f || !validStrokeCap(v.cap) ||
                    !color(v.r, v.g, v.b, v.a, true))
                    throw std::invalid_argument("Analytic line is invalid");
            }
        } else {
            const Vertex& first = f.vertices[indexed ? f.indices[draw.first] : draw.first];
            for (std::size_t i = 0; i < draw.count; ++i) {
                const auto& v = f.vertices[indexed ? f.indices[draw.first + i] : draw.first + i];
                if (!color(v.r, v.g, v.b, v.a, draw.colorEncoding == ColorEncoding::Premultiplied))
                    throw std::invalid_argument("Frame draw color encoding mismatch");
                if (draw.coverage == Coverage::Union &&
                    (v.r != first.r || v.g != first.g || v.b != first.b || v.a != first.a))
                    throw std::invalid_argument("Union coverage requires one constant color");
            }
            for (std::size_t i = 0; draw.hasBoundaryCoverage() && i < boundaryCount; ++i) {
                const auto& v = f.coverageBoundaries[draw.boundary.first + i];
                if (draw.coverage == Coverage::Union) {
                    const auto close = [](float a, float b) {
                        return std::abs(a - b) <= 4 * std::numeric_limits<float>::epsilon() *
                               std::max({1.f, std::abs(a), std::abs(b)});
                    };
                    const bool colorMatches = first.a == 0 ||
                        (close(v.r, draw.colorEncoding == ColorEncoding::Straight ? first.r : first.r / first.a) &&
                         close(v.g, draw.colorEncoding == ColorEncoding::Straight ? first.g : first.g / first.a) &&
                         close(v.b, draw.colorEncoding == ColorEncoding::Straight ? first.b : first.b / first.a));
                    if (!colorMatches || !close(v.a, first.a) || v.drdx || v.dgdx || v.dbdx || v.dadx ||
                        v.drdy || v.dgdy || v.dbdy || v.dady)
                        throw std::invalid_argument("Fill boundary color differs from its interior");
                }
            }
        }
    }
    if (boundaryReferenced != f.coverageBoundaries.size())
        throw std::invalid_argument("Frame contains unreferenced coverage boundaries");
}
}}}
