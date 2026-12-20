#pragma once
#include "imagecache_p.h"
#include <list>
#include <memory>

namespace lc { namespace rhi { namespace detail {
struct CachedBuffers {
    std::shared_ptr<const viewer::render::Frame> owner;
    ImageCache::Retained images;
    std::unique_ptr<QRhiBuffer> vertices, lines, boundaries, indices;
    std::size_t bytes = 0;
    ~CachedBuffers();
};

class UploadCache {
public:
    explicit UploadCache(std::size_t limit);
    std::size_t limit() const { return limit_; }
    void clear();
    CachedBuffers* find(const std::shared_ptr<const viewer::render::Frame>& owner);
    CachedBuffers* insert(std::unique_ptr<CachedBuffers> entry);
    FrameCacheStats snapshot() const { return stats; }
private:
    std::list<std::unique_ptr<CachedBuffers>> entries;
    std::size_t bytes = 0;
    const std::size_t limit_;
    FrameCacheStats stats;
};
}}}
