#pragma once
#include <cstddef>

namespace lc { namespace rhi {
struct FrameCacheStats { std::size_t uploads = 0, hits = 0; };
// Device-local allocations owned by the executor and retained frames.
struct ImageCacheStats {
    std::size_t uploads = 0, hits = 0, evictions = 0, live = 0, peak = 0, cachedBytes = 0;
};
}}
