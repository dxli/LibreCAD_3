#include "coverageboundary.h"
#include <cmath>

namespace lc { namespace viewer { namespace render {
bool validCoverageBoundary(const CoverageBoundary& v) noexcept {
    const auto unit = [](float x, float y) {
        const float length2 = x * x + y * y;
        return std::isfinite(length2) && length2 >= .999f && length2 <= 1.001f;
    };
    const bool edge = v.kind == CoverageBoundaryKind::Edge;
    const bool corner = v.kind == CoverageBoundaryKind::Corner;
    const bool geometry = std::isfinite(v.ax) && std::isfinite(v.ay) && std::isfinite(v.bx) &&
        std::isfinite(v.by) && std::abs(v.ax) <= 1e8f && std::abs(v.ay) <= 1e8f &&
        std::abs(v.bx) <= 1e8f && std::abs(v.by) <= 1e8f &&
        std::isfinite(v.n0x) && std::isfinite(v.n0y) && std::isfinite(v.n1x) && std::isfinite(v.n1y) &&
        std::isfinite(v.t0x) && std::isfinite(v.t0y) && std::isfinite(v.t1x) && std::isfinite(v.t1y);
    const bool color = std::isfinite(v.r) && std::isfinite(v.g) && std::isfinite(v.b) && std::isfinite(v.a) &&
        v.r >= 0 && v.r <= 1 && v.g >= 0 && v.g <= 1 && v.b >= 0 && v.b <= 1 && v.a >= 0 && v.a <= 1;
    const bool slope = std::isfinite(v.drdx) && std::isfinite(v.dgdx) && std::isfinite(v.dbdx) &&
        std::isfinite(v.dadx) && std::isfinite(v.drdy) && std::isfinite(v.dgdy) &&
        std::isfinite(v.dbdy) && std::isfinite(v.dady) && std::abs(v.drdx) <= MaxCoverageColorSlope &&
        std::abs(v.dgdx) <= MaxCoverageColorSlope && std::abs(v.dbdx) <= MaxCoverageColorSlope &&
        std::abs(v.dadx) <= MaxCoverageColorSlope && std::abs(v.drdy) <= MaxCoverageColorSlope &&
        std::abs(v.dgdy) <= MaxCoverageColorSlope && std::abs(v.dbdy) <= MaxCoverageColorSlope &&
        std::abs(v.dady) <= MaxCoverageColorSlope;
    return geometry && color && slope && (edge || corner) &&
        (edge ? ((v.ax != v.bx || v.ay != v.by) && unit(v.n0x, v.n0y)) :
         (v.ax == v.bx && v.ay == v.by && unit(v.n0x, v.n0y) && unit(v.n1x, v.n1y) &&
          unit(v.t0x, v.t0y) && unit(v.t1x, v.t1y)));
}
}}}
