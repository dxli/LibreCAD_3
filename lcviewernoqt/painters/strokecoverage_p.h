#pragma once

#include "pathfill.h"
#include "pathstroke.h"

namespace lc { namespace viewer { namespace render {
// Union overlapping stroke faces before antialiasing their exterior boundary.
PreparedFill prepareStrokeCoverage(const PreparedStroke& stroke);
}}}
