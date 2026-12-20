#include "uploadcache_p.h"
#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
ImageResources::~ImageResources() {
    if (stats) --stats->live;
    if (bindings) bindings->deleteLater();
    if (texture) texture->deleteLater();
}

ImageCache::ImageCache(std::size_t count, std::size_t limit) : count(count), limit(limit) {}
bool ImageCache::makeRoom(std::size_t size) {
    if (size > limit) return false;
    while (entries.size() >= count || size > limit - bytes) {
        auto it = std::find_if(entries.rbegin(), entries.rend(), [](const auto& entry) { return entry.use_count() == 1; });
        if (it == entries.rend()) return false;
        bytes -= (*it)->owner->rgba.size();
        entries.erase(std::next(it).base());
        ++stats->evictions;
        stats->cachedBytes = bytes;
    }
    return true;
}
ImageCache::Entry ImageCache::create(const std::shared_ptr<const viewer::render::ImagePixels>& image) {
    makeRoom(image->rgba.size());
    auto entry = std::make_shared<ImageResources>();
    entry->owner = image;
    entry->stats = stats;
    ++stats->uploads;
    stats->peak = std::max(stats->peak, ++stats->live);
    return entry;
}
ImageCache::Entry ImageCache::find(const std::shared_ptr<const viewer::render::ImagePixels>& image) {
    auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e->owner == image; });
    if (it == entries.end()) return {};
    ++stats->hits;
    entries.splice(entries.begin(), entries, it);
    return entries.front();
}
void ImageCache::insert(const Entry& entry) {
    const auto size = entry->owner->rgba.size();
    if (!makeRoom(size)) return;
    entries.push_front(entry);
    bytes += size;
    stats->cachedBytes = bytes;
}
bool ImageCache::contains(const Entry& entry) const {
    return std::find(entries.begin(), entries.end(), entry) != entries.end();
}
ImageCacheStats ImageCache::snapshot() const { return *stats; }
void ImageCache::clear() { entries.clear(); bytes = stats->cachedBytes = 0; }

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
