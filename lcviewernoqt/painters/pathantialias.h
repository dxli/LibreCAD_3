#pragma once
#include "pathcap.h"
#include "pathcommand.h"
#include <array>

namespace lc { namespace viewer { namespace render {
struct PreparedAnalyticLine {
    Point start{}, end{};
    std::array<double,4> rgba{{0, 0, 0, 1}}; // straight alpha; frame packing premultiplies
    double radius = 0;
    StrokeCap cap = StrokeCap::Butt;
};

// Prepares one identity-space, solid, single-segment line with physical width.
// False means unsupported geometry and leaves output unchanged; invalid input throws.
bool prepareAnalyticLine(const PathCommand& command, StrokeCap cap, PreparedAnalyticLine& output);
}}}
