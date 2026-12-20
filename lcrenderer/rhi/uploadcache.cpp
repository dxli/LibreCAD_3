#include "uploadcache_p.h"
#include <QImage>
#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
ImageCache::Resource::~Resource() {
    if (stats) --stats->live;
    if (bindings) bindings->deleteLater();
    if (texture) texture->deleteLater();
}

ImageCache::ImageCache(std::size_t count, std::size_t limit) : count(count), limit(limit) {}
std::vector<QRhiShaderResourceBindings*> ImageCache::Batch::bindings() const {
    std::vector<QRhiShaderResourceBindings*> result;
    result.reserve(resources.size());
    for (const auto& resource : resources) result.push_back(resource->bindings);
    return result;
}
ImageCache::Batch ImageCache::prepare(const viewer::render::Frame& frame, const Retained* retained,
        QRhi* device, QRhiBuffer* uniforms, QRhiSampler* sampler, QRhiResourceUpdateBatch* updates) {
    Batch batch;
    batch.resources.reserve(frame.images.size());
    for (std::size_t i = 0; i < frame.images.size(); ++i) {
        const auto& image = frame.images[i];
        auto resource = retained && i < retained->resources.size() ? retained->resources[i] : find(image);
        if (!resource) {
            const auto pending = std::find_if(batch.pending.begin(), batch.pending.end(),
                [&](const auto& entry) { return entry->owner == image; });
            if (pending != batch.pending.end()) resource = *pending;
        }
        if (!resource) {
            resource = create(image);
            resource->texture = device->newTexture(QRhiTexture::RGBA8, QSize(image->width, image->height));
            if (!resource->texture || !resource->texture->create())
                throw std::runtime_error("RHI image texture creation failed");
            resource->bindings = device->newShaderResourceBindings();
            if (!resource->bindings) throw std::runtime_error("RHI image bindings allocation failed");
            resource->bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0,
                QRhiShaderResourceBinding::VertexStage, uniforms),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                          resource->texture, sampler)});
            if (!resource->bindings->create()) throw std::runtime_error("RHI image bindings creation failed");
            const QImage pixels(image->rgba.data(), image->width, image->height, image->width * 4,
                                QImage::Format_RGBA8888_Premultiplied);
            updates->uploadTexture(resource->texture, pixels.copy());
            batch.pending.push_back(resource);
        }
        batch.resources.push_back(std::move(resource));
    }
    return batch;
}
ImageCache::Retained ImageCache::complete(Batch&& batch) {
    for (const auto& resource : batch.pending) insert(resource);
    Retained retained;
    if (std::all_of(batch.resources.begin(), batch.resources.end(),
                    [&](const auto& resource) { return contains(resource); }))
        retained.resources = std::move(batch.resources);
    return retained;
}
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
    auto entry = std::make_shared<Resource>();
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
