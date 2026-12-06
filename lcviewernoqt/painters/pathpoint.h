#pragma once
#include <array>

namespace lc { namespace viewer { namespace render {
struct Point { double x = 0, y = 0; };
using Triangle = std::array<Point, 3>;
}}}
