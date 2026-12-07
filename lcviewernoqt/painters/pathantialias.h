#pragma once
#include "pathcommand.h"

namespace lc { namespace viewer { namespace render {
struct StrokeStyle;
struct PreparedAnalyticLine {
    PaintState state;
    Point start{}, end{};
    double radius = 0;
};

// Returns false for geometry outside the current single-line coverage path;
// output is unchanged on false. Other invalid input raises its normal error.
bool prepareAnalyticLine(const PathCommand& command, const StrokeStyle& style, PreparedAnalyticLine& output);
}}}
