#pragma once
#include "coverageboundary.h"
#include "pathcap.h"
#include "renderlimits.h"
#include "imagepixels.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace lc { namespace viewer { namespace render {
// Private prepared-drawing boundary. Model/path preparation remains CPU-only.
// Vertices use target pixel coordinates and SDR RGBA, not CAD doubles.
struct Vertex { float x, y, r, g, b, a; };
struct VertexRange { std::size_t first = 0, count = 0; };
// Triangles blend each primitive; Union resolves arbitrary overlap with one
// constant color; PartitionedUnion resolves a non-overlapping colored mesh once.
enum class Coverage { Triangles, Union, PartitionedUnion };
constexpr bool resolvesCoverage(Coverage coverage) noexcept {
    return coverage == Coverage::Union || coverage == Coverage::PartitionedUnion;
}
enum class DrawSource { Vertices, Indices, AnalyticLines, Image };
struct ImageVertex { float x, y, u, v; };
// Straight channels are interpolated first, then premultiplied by the RHI shader.
enum class ColorEncoding { Premultiplied, Straight };
// One record carries one capped line; the vertex shader expands its quad.
struct AnalyticLine { float ax, ay, bx, by, radius; StrokeCap cap; float r, g, b, a; };
static_assert(sizeof(AnalyticLine) == 10 * sizeof(float) &&
              offsetof(AnalyticLine, cap) == 5 * sizeof(float) &&
              offsetof(AnalyticLine, r) == 6 * sizeof(float),
              "Analytic line layout must match its RHI vertex attributes");
struct DrawRange {
    std::size_t first = 0, count = 0; // offsets in source elements, not bytes
    DrawSource source = DrawSource::Vertices;
    Coverage coverage = Coverage::Triangles;
    ColorEncoding colorEncoding = ColorEncoding::Premultiplied;
    // Optional non-indexed stencil mask in the same vertex buffer.
    VertexRange stencilMask;
    // Optional fill boundary coverage, separate from its interior triangles.
    CoverageBoundaryRange boundary;
    std::size_t image = 0; // index into Frame::images for Image draws
    bool hasStencilMask() const noexcept { return stencilMask.count != 0; }
    bool hasBoundaryCoverage() const noexcept { return !boundary.empty(); }
};
struct Frame {
    int width = 0, height = 0;
    std::array<float, 4> clear{{0, 0, 0, 1}}; // always premultiplied
    std::vector<Vertex> vertices;
    std::vector<AnalyticLine> analyticLines;
    std::vector<CoverageBoundary> coverageBoundaries;
    // UInt32 triangle indices. In implicit single-batch mode, empty selects
    // non-indexed triangles; explicit draws can use either kind of range.
    std::vector<std::uint32_t> indices;
    // Empty preserves the single-batch behavior above. Otherwise ranges are
    // drawn in order and may mix indexed and non-indexed triangle lists.
    std::vector<DrawRange> draws;
    std::vector<ImageVertex> imageVertices;
    std::vector<std::shared_ptr<const ImagePixels>> images;
};
// Either zero dimension suspends the target; suspended frames contain no mesh.
void validateFrame(const Frame& frame);
// Exact comparison for reuse of an immutable upload. Images compare by value.
bool sameFrame(const Frame& a, const Frame& b);
}}}
