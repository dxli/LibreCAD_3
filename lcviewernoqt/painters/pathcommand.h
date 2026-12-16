#pragma once
#include "pathtransform.h"
#include <array>
#include <vector>

namespace lc { namespace viewer { namespace render {
// CPU-only candidate R2.1 value contract, not an LcPainter implementation.
struct PaintState {
    Transform transform;
    std::array<double, 4> rgba{{0, 0, 0, 1}}; // straight alpha; no GPU packing yet
    double lineWidth = 1, lineWidthCompensation = 0;
    std::vector<double> dash;
    double dashOffset = 0;
    bool dashScaled = false, antialias = true;
};
enum class PathVerb { Move, Line, Close, Quadratic, Cubic, Conic };
struct PathElement {
    PathVerb verb = PathVerb::Move;
    Point point; // endpoint; controls and conic weight are owned values
    Point control1{}, control2{};
    double weight = 1;
};
enum class PaintOperation { Stroke, Fill, Point };
enum class PointUnits { Physical, Model };
struct PathCommand {
    PaintOperation operation = PaintOperation::Stroke;
    PaintState state;
    // Coordinates are transformed when recorded; state.transform remains for
    // model-unit widths and dashes, and must not be applied to path again.
    std::vector<PathElement> path;
    double pointDiameter = 0;
    PointUnits pointUnits = PointUnits::Physical;
    double inputPositionBound = 0; // certified error of an already transformed path
};
}}}
