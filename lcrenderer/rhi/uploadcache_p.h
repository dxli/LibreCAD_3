#pragma once
#include "renderstats.h"
#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <list>
#include <memory>
#include <vector>

namespace lc { namespace rhi { namespace detail {
// Device-local caches. Frame references pin images until QRhi can retire them.
class ImageCache {
    struct Resource;
    using Entry = std::shared_ptr<Resource>;
public:
    struct Batch {
        Batch() = default;
        Batch(const Batch&) = delete;
        Batch& operator=(const Batch&) = delete;
        Batch(Batch&&) noexcept = default;
        Batch& operator=(Batch&&) noexcept = default;
        std::vector<QRhiShaderResourceBindings*> bindings() const;
    private:
        friend class ImageCache;
        std::vector<Entry> resources, pending;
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
    struct Resource {
        std::shared_ptr<ImageCacheStats> stats;
        std::shared_ptr<const viewer::render::ImagePixels> owner;
        QRhiTexture* texture = nullptr;
        QRhiShaderResourceBindings* bindings = nullptr;
        ~Resource();
    };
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
