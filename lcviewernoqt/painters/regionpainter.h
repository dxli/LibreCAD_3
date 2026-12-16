#pragma once

namespace lc { namespace geo { class Region; }
namespace viewer {
// Optional capability for painters that can fill CAD regions directly.
class RegionPainter {
public:
    virtual ~RegionPainter() = default;
    virtual void fillRegion(const geo::Region& region) = 0;
};
}}
