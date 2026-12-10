#pragma once
#include "pathpoint.h"
#include "renderlimits.h"
#include <cstddef>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct CoverageLimits {
    // Work charges bounded sorting, edge splitting and loop construction.
    std::size_t maxInputTriangles = MaxFrameElements / 3;
    std::size_t maxOutputElements = MaxFrameElements; // emitted edges plus non-straight corners
    std::size_t maxWorkUnits = 16 * MaxFrameElements;
};
struct CoverageCorner { Point nextOutward; bool convex = true; };
struct CoverageEdge {
    Point start, end, outward;
    CoverageCorner endCorner;
    bool hasCorner = false;
};
struct CoverageLoop { std::size_t firstEdge = 0, edgeCount = 0; };
struct PreparedCoverageBoundary {
    // Edges are contiguous and ordered within each loop. Non-straight corners
    // are attached to their incoming edge; their point and incoming normal are
    // edge.end and edge.outward.
    std::vector<CoverageEdge> edges;
    std::vector<CoverageLoop> loops;
};
// Input must be a non-overlapping triangle partition. Existing vertices split
// T-junctions before interior edges cancel; crossings are not tested. Returned
// normals face out of the filled domain; corner convexity is relative to it.
// Loop order is deterministic; straight vertices have no corner record.
// This checks edge/vertex topology but does not test geometric intersections.
PreparedCoverageBoundary prepareCoverageBoundary(const std::vector<Triangle>& triangles,
                                                 CoverageLimits limits = {});
}}}
