#pragma once
#include <cstdint>
#include <vector>

namespace lc { namespace viewer { namespace render {
// Owned top-down, tightly packed, premultiplied RGBA8 pixels.
struct ImagePixels {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};
}}}
