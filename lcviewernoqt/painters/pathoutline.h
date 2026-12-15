#pragma once
#include "pathcommand.h"

namespace lc { namespace viewer { namespace render {
// Convert supported solid strokes to consistently wound fill contours.
// Returns false without changing output when the general stroke path is needed.
bool prepareLinearStrokeOutline(const PathCommand& stroke, PathCommand& fill);
}}}
