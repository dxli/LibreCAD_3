#pragma once
#include "pathcommand.h"
#include "renderlimits.h"
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace lc { namespace viewer { namespace render {
enum class FillRule { EvenOdd, NonZero };
// A valid path whose topology needs a different preparation algorithm.
// Other invalid_argument failures describe invalid input or exceeded limits.
class UnsupportedFillTopology : public std::invalid_argument {
public:
    UnsupportedFillTopology() : std::invalid_argument("unsupported-fill-topology") {}
};
struct FillLimits {
    std::size_t vertices = MaxFrameElements, work = 4*MaxFrameElements;
};
struct PreparedFill {
    PaintState state;
    FillRule rule = FillRule::EvenOdd;
    // Disjoint bands still require shared-boundary coverage to resolve once.
    std::vector<Triangle> triangles; // disjoint interiors; resolve coverage once per fill
    Point minimum{}, maximum{};
    double positionBound = 0;
    std::size_t visited = 0;
};
// Implicitly closes contours; unsupported crossing/touching topology fails closed.
PreparedFill prepareFill(const PathCommand& command, FillRule rule = FillRule::EvenOdd,
                         FillLimits limits = {}, double inputPositionBound = 0);
std::vector<PreparedFill> prepareFills(const std::vector<PathCommand>& commands,
                                       FillRule rule = FillRule::EvenOdd, FillLimits limits = {});
}}}
