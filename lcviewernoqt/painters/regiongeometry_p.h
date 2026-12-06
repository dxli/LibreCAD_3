#pragma once
#include "regiongeometry.h"
#include <stdexcept>

namespace lc { namespace viewer { namespace render { namespace region_detail {
template<class Limits>
void chargeRegionWork(const RecordedRegion& region, Limits& limits) {
    if (limits.vertices > MaxFrameElements || limits.work > 4*MaxFrameElements)
        throw std::invalid_argument("invalid-limits");
    if (region.visited > limits.work) throw std::invalid_argument("region-work-limit");
    limits.work -= region.visited;
}

template<class Limits>
RegionLimits recordingLimits(const Limits& limits) {
    RegionLimits result;
    result.recording.elements = limits.vertices;
    result.work = limits.work;
    return result;
}
}}}}
