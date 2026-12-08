#pragma once
#include "pathpoint.h"
#include "renderlimits.h"
#include <cstddef>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct CoverageLimits {
    std::size_t elements = MaxFrameElements;
    std::size_t work = 16 * MaxFrameElements;
};
struct CoverageEdge {
    Point start, end, outward;
};
struct CoverageCorner {
    Point point, previousOutward, nextOutward;
    bool convex = true;
};
struct PreparedCoverageBoundary {
    std::vector<CoverageEdge> edges;
    std::vector<CoverageCorner> corners;
};
// Extracts oriented loops from a disjoint triangle partition. Shared interior
// edges cancel; open, branched or non-manifold boundaries fail closed.
PreparedCoverageBoundary prepareCoverageBoundary(const std::vector<Triangle>& triangles,
                                                 CoverageLimits limits = {});
}}}
