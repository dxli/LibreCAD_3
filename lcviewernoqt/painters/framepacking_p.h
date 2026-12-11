#pragma once
#include "coverageboundary.h"
#include "pathpoint.h"
#include "renderframe.h"
#include <array>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct PreparedCoverageBoundary;
class GradientSampler;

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
