#include "regionhatch.h"
#include "regiongeometry_p.h"
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
PreparedTiledHatch prepareRegionHatch(const RecordedRegion& input,const HatchTile& tile,double scale,double angle,
                                      FillRule rule,StrokeStyle style,TiledHatchLimits limits) {
    region_detail::chargeRegionWork(input,limits.geometry);
    auto out=prepareTiledHatch(input.boundary,tile,scale,angle,rule,style,limits,input.positionBound);
    out.mask.visited+=input.visited;out.visited+=input.visited;return out;
}
PreparedTiledHatch prepareRegionHatch(const lc::geo::Region& region,const HatchTile& tile,double scale,double angle,
                                      FillRule rule,StrokeStyle style,TiledHatchLimits limits) {
    return prepareRegionHatch(recordRegion(region,tile.state,region_detail::recordingLimits(limits.geometry)),
                              tile,scale,angle,rule,style,limits);
}
}}}
