#include "uploadcache_p.h"
#include <algorithm>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
CachedBuffers::~CachedBuffers() {
    for (auto* buffer : {vertices.release(), lines.release(), boundaries.release(), indices.release()})
        if (buffer) buffer->deleteLater();
}
UploadCache::UploadCache(std::size_t limit) : limit_(std::min(limit, MaxFrameCacheBytes)) {}
void UploadCache::clear() { entries.clear(); bytes = 0; }
CachedBuffers* UploadCache::find(const std::shared_ptr<const viewer::render::Frame>& owner) {
    auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e->owner == owner; });
    if (it == entries.end()) return nullptr;
    ++stats.hits;
    entries.splice(entries.begin(), entries, it);
    return entries.front().get();
}
CachedBuffers* UploadCache::insert(std::unique_ptr<CachedBuffers> entry) {
    if (entry->bytes > limit_) throw std::logic_error("RHI frame cache budget exceeded");
    const auto size = entry->bytes;
    entries.push_front(std::move(entry));
    while (entries.size() > MaxFrameCacheEntries || size > limit_ - bytes) {
        bytes -= entries.back()->bytes;
        entries.pop_back();
    }
    bytes += size;
    ++stats.uploads;
    return entries.front().get();
}
}}}
