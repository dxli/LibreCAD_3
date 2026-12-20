#pragma once
#include <cstddef>

namespace lc { namespace rhi {
// Per-device cache ceilings. Retained frame resources include referenced images.
constexpr std::size_t MaxImageCacheEntries = 4096;
constexpr std::size_t MaxImageCacheBytes = 64u * 1024u * 1024u;
constexpr std::size_t MaxFrameCacheEntries = 64;
constexpr std::size_t MaxFrameCacheBytes = 64u * 1024u * 1024u;
struct FrameCacheStats { std::size_t uploads = 0, hits = 0; };
// Device-local allocations owned by the executor and retained frames.
struct ImageCacheStats {
    std::size_t uploads = 0, hits = 0, evictions = 0, live = 0, peak = 0, cachedBytes = 0;
};
}}
