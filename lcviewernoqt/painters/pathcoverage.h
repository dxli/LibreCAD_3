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
struct CoverageCorner { std::size_t edge = 0; Point nextOutward; bool convex = true; };
struct CoverageLoop {
    std::size_t firstEdge = 0, edgeCount = 0, firstCorner = 0, cornerCount = 0;
};
struct PreparedCoverageBoundary {
    // Edges and corners are contiguous and ordered within their loop ranges.
    std::vector<CoverageEdge> edges;
    // A corner's point and incoming normal are edges[edge].end/outward; edge is absolute.
    std::vector<CoverageCorner> corners;
    std::vector<CoverageLoop> loops;
};
// Input must be an edge-matched, non-overlapping triangle partition. Returned
// normals face out of the filled domain; corner convexity is relative to it.
// Loop order is deterministic; straight vertices have no corner record.
// This checks edge/vertex topology but does not test geometric intersections.
PreparedCoverageBoundary prepareCoverageBoundary(const std::vector<Triangle>& triangles,
                                                 CoverageLimits limits = {});
}}}
