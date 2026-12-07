#pragma once
#include "pathcommand.h"
#include <array>

namespace lc { namespace viewer { namespace render {
struct StrokeStyle;
struct PreparedAnalyticLine {
    Point start{}, end{};
    std::array<double,4> rgba{{0, 0, 0, 1}}; // straight alpha; frame packing premultiplies
    double radius = 0;
};

// Allocation-free C++14 try-prepare API. False means unsupported geometry and
// leaves output unchanged; invalid input raises its normal error.
bool prepareAnalyticLine(const PathCommand& command, const StrokeStyle& style, PreparedAnalyticLine& output);
}}}
