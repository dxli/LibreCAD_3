#pragma once
#include "renderstats.h"
#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <list>
#include <memory>
#include <vector>

namespace lc { namespace rhi { namespace detail {
// Device-local image cache; retained frame handles pin textures until retirement.
class ImageCache {
    struct Resource;
    using Entry = std::shared_ptr<Resource>;
public:
    ImageCache(const ImageCache&) = delete;
    ImageCache& operator=(const ImageCache&) = delete;
    struct Batch {
        Batch() = default;
        Batch(const Batch&) = delete;
        Batch& operator=(const Batch&) = delete;
        Batch(Batch&&) noexcept = default;
        Batch& operator=(Batch&&) noexcept = default;
        // Borrowed bindings remain valid while this batch is alive.
        const std::vector<QRhiShaderResourceBindings*>& bindings() const { return resolved; }
    private:
        friend class ImageCache;
        std::vector<Entry> resources, pending;
        std::vector<QRhiShaderResourceBindings*> resolved;
    };

    class Retained {
    public:
        Retained() = default;
        Retained(const Retained&) = delete;
        Retained& operator=(const Retained&) = delete;
        Retained(Retained&&) noexcept = default;
        Retained& operator=(Retained&&) noexcept = default;
        bool empty() const { return resources.empty(); }
    private:
        friend class ImageCache;
        std::vector<Entry> resources;
    };

    ImageCache(std::size_t count, std::size_t limit);
    Batch prepare(const viewer::render::Frame& frame, const Retained* retained,
                  QRhi* device, QRhiBuffer* uniforms, QRhiSampler* sampler, QRhiResourceUpdateBatch* updates);
    Retained complete(Batch&& batch);
    ImageCacheStats snapshot() const;
    void clear();
private:
    Entry create(const std::shared_ptr<const viewer::render::ImagePixels>& image);
    Entry find(const std::shared_ptr<const viewer::render::ImagePixels>& image);
    void insert(const Entry& entry);
    bool makeRoom(std::size_t size);
    bool contains(const Entry& entry) const;
    std::list<Entry> entries;
    std::size_t bytes = 0;
    const std::size_t count, limit;
    std::shared_ptr<ImageCacheStats> stats = std::make_shared<ImageCacheStats>();
};
}}}
