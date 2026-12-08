#pragma once
#include "pathpoint.h"
#include "renderlimits.h"
#include <cstddef>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct CoverageLimits {
    // The work budget charges the two sorts and their linear preparation passes.
    std::size_t maxInputTriangles = MaxFrameElements / 3;
    std::size_t maxOutputElements = MaxFrameElements;
    std::size_t maxWorkUnits = 16 * MaxFrameElements;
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
// Input must be an edge-matched, non-overlapping triangle partition. Returned
// normals face out of the filled domain; corner convexity is relative to it.
// This checks edge/vertex topology but does not test geometric intersections.
PreparedCoverageBoundary prepareCoverageBoundary(const std::vector<Triangle>& triangles,
                                                 CoverageLimits limits = {});
}}}
