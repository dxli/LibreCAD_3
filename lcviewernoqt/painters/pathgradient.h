#pragma once
#include "pathfill.h"
#include "renderlimits.h"
#include <array>
#include <cstddef>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct GradientStop { double offset = 0; std::array<double,4> rgba{{0,0,0,1}}; };
struct LinearGradient { Point start{}, end{}; std::vector<GradientStop> stops; }; // physical axis, straight SDR channels
LinearGradient prepareLinearGradient(const LinearGradient& gradient, std::size_t stopLimit = 1024);
// One-shot sampling; accepts unsorted stops and matches GradientSampler output.
std::array<double,4> sampleGradient(const LinearGradient& gradient, Point physicalPoint);

struct GradientFieldSample {
    std::array<double,4> rgba{};
    std::array<double,4> dx{}, dy{}; // straight-channel derivative per physical pixel
};
// Owns the validated, ordered stop snapshot used by both mesh and edge sampling.
class GradientSampler {
public:
    explicit GradientSampler(const LinearGradient& gradient, std::size_t stopLimit = 1024);
    const LinearGradient& gradient() const noexcept { return gradient_; }
    // At an exact stop, interiorDirection selects the adjacent segment inside the shape.
    GradientFieldSample sample(Point physicalPoint, Point interiorDirection = {}) const;
    // Select the one-sided field along a stop-split boundary edge.
    GradientFieldSample sampleBoundary(Point point, Point inward, Point tangent) const;
private:
    LinearGradient gradient_;
    Point axis_{};
    double denominator_ = 0;
};

struct PreparedGradientFill {
    PreparedFill fill;
    LinearGradient gradient;
};
// Owns a validated gradient snapshot and charges its preparation to the fill work budget.
PreparedGradientFill prepareGradientFill(const PathCommand& command, const LinearGradient& gradient,
    FillRule rule = FillRule::EvenOdd, FillLimits limits = {}, double inputPositionBound = 0);

struct GradientVertex {
    Point point;
    std::array<double,4> rgba; // straight channels, before RHI interpolation
};
using GradientTriangle = std::array<GradientVertex,3>;
struct GradientMeshLimits {
    std::size_t vertices = MaxFrameElements, work = MaxFrameElements;
};
struct GradientMesh {
    std::vector<GradientTriangle> triangles; // disjoint interiors
    double positionBound = 0; // clipping error, excluding the fill's bound
};

// Split at stop planes so linear vertex interpolation reproduces the gradient.
// Geometry and work are bounded; failure returns no partial mesh.
GradientMesh prepareGradientMesh(const PreparedGradientFill& fill, GradientMeshLimits limits = {});
}}}
