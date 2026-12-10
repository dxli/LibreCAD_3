#pragma once
#include <cstddef>
#include <cstdint>

namespace lc { namespace viewer { namespace render {
enum class CoverageBoundaryKind : std::uint32_t { Edge, Corner };

// One packed GPU instance. Edges use endpoints and n0; corners use ax/ay,
// n0/n1 and t0/t1. The fixed scalar layout is shared with the RHI shaders.
struct CoverageBoundary {
    CoverageBoundaryKind kind = CoverageBoundaryKind::Edge;
    float ax = 0, ay = 0, bx = 0, by = 0;
    float n0x = 0, n0y = 0, n1x = 0, n1y = 0;
    float t0x = 0, t0y = 0, t1x = 0, t1y = 0;
    float r = 0, g = 0, b = 0, a = 0;
};
static_assert(sizeof(CoverageBoundary) == 17 * sizeof(float) && offsetof(CoverageBoundary, kind) == 0 &&
              offsetof(CoverageBoundary, ax) == 4 && offsetof(CoverageBoundary, n0x) == 20 &&
              offsetof(CoverageBoundary, n1x) == 28 && offsetof(CoverageBoundary, t0x) == 36 &&
              offsetof(CoverageBoundary, t1x) == 44 && offsetof(CoverageBoundary, r) == 52,
              "Coverage boundary layout must match its RHI shader");

struct CoverageBoundaryRange {
    std::size_t first = 0, count = 0;
    bool empty() const noexcept { return count == 0; }
};

bool validCoverageBoundary(const CoverageBoundary& boundary) noexcept;
}}}
