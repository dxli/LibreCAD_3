#pragma once
#include "coverageboundary.h"
#include "pathpoint.h"
#include "renderframe.h"
#include <array>
#include <stdexcept>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct PreparedCoverageBoundary;
class GradientSampler;

// The three packed geometry streams share one element budget.
inline std::size_t remainingFrameElements(std::size_t vertices, std::size_t lines,
                                          std::size_t boundaries) {
    if (vertices > MaxFrameElements || lines > MaxFrameElements - vertices ||
        boundaries > MaxFrameElements - vertices - lines)
        throw std::invalid_argument("vertex-limit");
    return MaxFrameElements - vertices - lines - boundaries;
}
inline std::size_t remainingFrameElements(const Frame& frame) {
    return remainingFrameElements(frame.vertices.size(), frame.analyticLines.size(),
                                  frame.coverageBoundaries.size());
}

// Converts bounded CPU geometry into the packed, pixel-space frame contract.
// The point is in physical pixels; positionBound is the caller's geometry error.
Vertex packVertex(int width, int height, Point point, const std::array<double,4>& rgba,
                  double positionBound, ColorEncoding encoding);
// Boundary colors are straight SDR RGBA; sampler derivatives are per physical pixel.
std::vector<CoverageBoundary> packCoverageBoundary(int width, int height,
    const PreparedCoverageBoundary& boundary, const std::array<double,4>& rgba, double positionBound);
std::vector<CoverageBoundary> packCoverageBoundary(int width, int height,
    const PreparedCoverageBoundary& boundary, const GradientSampler& sampler, double positionBound);
}}}
