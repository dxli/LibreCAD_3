#pragma once

namespace lc { namespace geo { class Region; }
namespace objects { struct Pattern; }
namespace viewer {
// Optional capability for painters that can fill CAD regions directly.
class RegionPainter {
public:
    virtual ~RegionPainter() = default;
    virtual void fillRegion(const geo::Region& region) = 0;
    // Return false when the painter cannot represent this hatch with its current
    // quality settings. The drawable can then use its ordinary entity path.
    virtual bool hatchRegion(const geo::Region& region, const objects::Pattern& pattern,
                             double scale, double angle) = 0;
};
}}
