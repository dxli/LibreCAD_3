#include "regiongradient.h"
#include "regiongeometry_p.h"
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
PreparedGradientFill prepareRegionGradientFill(const RecordedRegion& region, const LinearGradient& gradient,
                                                 FillRule rule, FillLimits limits) {
    region_detail::chargeRegionWork(region, limits);
    auto fill = prepareGradientFill(region.boundary, gradient, rule, limits, region.positionBound);
    fill.fill.visited += region.visited;
    return fill;
}

PreparedGradientFill prepareRegionGradientFill(const lc::geo::Region& region, const LinearGradient& gradient,
                                                 const PaintState& state, FillRule rule, FillLimits limits) {
    return prepareRegionGradientFill(recordRegion(region, state, region_detail::recordingLimits(limits)),
                                    gradient, rule, limits);
}
}}}
