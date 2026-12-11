#pragma once
#include <cstddef>
#include <cstdint>

namespace lc { namespace viewer { namespace render {
enum class CoverageBoundaryKind : std::uint32_t { Edge, Corner };
constexpr float MaxCoverageColorSlope = 1e6f;

// One packed GPU instance. Colors are straight RGBA; edge derivatives preserve
// a linear gradient at the fragment position. The layout is shared with RHI.
struct CoverageBoundary {
    CoverageBoundaryKind kind = CoverageBoundaryKind::Edge;
    float ax = 0, ay = 0, bx = 0, by = 0;
    float n0x = 0, n0y = 0, n1x = 0, n1y = 0;
    float t0x = 0, t0y = 0, t1x = 0, t1y = 0;
    float r = 0, g = 0, b = 0, a = 0;
    float drdx = 0, dgdx = 0, dbdx = 0, dadx = 0;
    float drdy = 0, dgdy = 0, dbdy = 0, dady = 0;
};
static_assert(sizeof(CoverageBoundary) == 25 * sizeof(float) && offsetof(CoverageBoundary, kind) == 0 &&
              offsetof(CoverageBoundary, ax) == 4 && offsetof(CoverageBoundary, n0x) == 20 &&
              offsetof(CoverageBoundary, n1x) == 28 && offsetof(CoverageBoundary, t0x) == 36 &&
              offsetof(CoverageBoundary, t1x) == 44 && offsetof(CoverageBoundary, r) == 52 &&
              offsetof(CoverageBoundary, drdx) == 68 && offsetof(CoverageBoundary, drdy) == 84,
              "Coverage boundary layout must match its RHI shader");

struct CoverageBoundaryRange {
    std::size_t first = 0, count = 0;
    bool empty() const noexcept { return count == 0; }
};

bool validCoverageBoundary(const CoverageBoundary& boundary) noexcept;
}}}
