#pragma once
#include <cstdint>
#include <vector>

namespace lc { namespace viewer { namespace render {
struct Snapshot {
    int width = 0, height = 0;
    // Owned, tight RGBA8 rows, top-left origin, premultiplied alpha.
    std::vector<std::uint8_t> rgba;
    // Accepted command counts, published only after completed readback. A
    // suspended target has no pixels, no commands and targetReady == false.
    unsigned drawCount = 0, indexedDrawCount = 0;
    bool targetReady = false;
};
}}}
