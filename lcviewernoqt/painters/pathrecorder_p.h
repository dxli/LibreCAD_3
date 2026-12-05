#pragma once
#include "pathpoint.h"
#include <cmath>
#include <stdexcept>

namespace lc { namespace viewer { namespace render { namespace recorder_detail {
inline void require(bool condition, const char* diagnostic) {
    if (!condition) throw std::invalid_argument(diagnostic);
}
inline Point finitePoint(Point point, const char* diagnostic = "invalid-transform") {
    require(std::isfinite(point.x) && std::isfinite(point.y), diagnostic);
    return point;
}
}}}}
