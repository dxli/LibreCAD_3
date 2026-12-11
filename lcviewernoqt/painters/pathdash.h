#pragma once
#include "pathcommand.h"
#include <vector>

namespace lc { namespace viewer { namespace render {
struct DashPattern {
    // Normalized intervals and cycle phase; the recorded PaintState is unchanged.
    std::vector<double> values;
    double period = 0, phase = 0;
};
DashPattern normalizeDash(const PaintState& state);
}}}
