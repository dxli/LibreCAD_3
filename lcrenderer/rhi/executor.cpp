#include "executor_p.h"
#include "pipelinecache_p.h"
#include <iterator>
#include <algorithm>
#include <limits>
#include <list>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
namespace {
using viewer::render::AnalyticLine;
using viewer::render::CoverageBoundary;
using viewer::render::Frame;
using viewer::render::ImageVertex;
using viewer::render::Vertex;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void ensureBuffer(std::unique_ptr<QRhiBuffer>& buffer, QRhi* rhi,
                  QRhiBuffer::UsageFlags usage, int size, const char* error) {
    if (buffer && buffer->size() >= quint32(size)) return;
    buffer.reset(rhi->newBuffer(QRhiBuffer::Dynamic, usage, size));
    require(buffer && buffer->create(), error);
}

std::unique_ptr<QRhiBuffer> immutableBuffer(QRhi* rhi, QRhiBuffer::UsageFlags usage, std::size_t bytes) {
    if (!bytes) return {};
    require(bytes <= std::size_t(std::numeric_limits<int>::max()), "RHI buffer size exceeds supported range");
    std::unique_ptr<QRhiBuffer> buffer(rhi->newBuffer(QRhiBuffer::Immutable, usage, int(bytes)));
    require(buffer && buffer->create(), "RHI cached buffer allocation failed");
    return buffer;
}

// Per-frame texture bindings survive command recording through QRhi retirement.
struct ImageResources {
    std::shared_ptr<ImageCacheStats> stats;
    std::shared_ptr<const viewer::render::ImagePixels> owner;
    QRhiTexture* texture = nullptr;
    QRhiShaderResourceBindings* bindings = nullptr;
    ~ImageResources() {
        if (stats) --stats->live;
        if (bindings) bindings->deleteLater();
        if (texture) texture->deleteLater();
    }
};
}

// Device-local LRU. A frame retains its entries until recording is complete;
// eviction schedules native resources for retirement through QRhi.
class ImageCache {
public:
    using Entry = std::shared_ptr<ImageResources>;
    ImageCache(std::size_t count, std::size_t limit) : count(count), limit(limit) {}
    bool makeRoom(std::size_t size) {
        if (size > limit) return false;
        while (entries.size() >= count || size > limit-bytes) {
            auto it = std::find_if(entries.rbegin(),entries.rend(),[](const auto& entry){ return entry.use_count()==1; });
            if (it == entries.rend()) return false;
            bytes -= (*it)->owner->rgba.size();
            entries.erase(std::next(it).base());
            ++stats->evictions;
            stats->cachedBytes=bytes;
        }
        return true;
    }
    Entry create(const std::shared_ptr<const viewer::render::ImagePixels>& image) {
        makeRoom(image->rgba.size());
        auto entry = std::make_shared<ImageResources>();
        entry->owner = image;
        entry->stats = stats;
        ++stats->uploads;
        stats->peak = std::max(stats->peak, ++stats->live);
        return entry;
    }
    ImageCacheStats snapshot() const { return *stats; }
    Entry find(const std::shared_ptr<const viewer::render::ImagePixels>& image) {
        auto it = std::find_if(entries.begin(),entries.end(),[&](const auto& e){ return e->owner == image; });
        if (it == entries.end()) return {};
        ++stats->hits;
        entries.splice(entries.begin(),entries,it); return entries.front();
    }
    void insert(const Entry& e) {
        const auto size = e->owner->rgba.size();
        if (!makeRoom(size)) return; // Pinned entries leave this image transient.
        entries.push_front(e);
        bytes += size;
        stats->cachedBytes=bytes;
    }
    bool contains(const Entry& entry) const {
        return std::find(entries.begin(),entries.end(),entry)!=entries.end();
    }
    void clear() { entries.clear(); bytes = stats->cachedBytes = 0; }
private:
    std::list<Entry> entries;
    std::size_t bytes = 0;
    const std::size_t count, limit;
    std::shared_ptr<ImageCacheStats> stats = std::make_shared<ImageCacheStats>();
};

// A cache belongs to exactly one executor/device. Qt keeps native resources
// alive for submitted frames; deleteLater also protects the frame being recorded.
struct CachedBuffers {
    std::shared_ptr<const Frame> owner;
    std::vector<ImageCache::Entry> images;
    std::unique_ptr<QRhiBuffer> vertices, lines, boundaries, indices;
    std::size_t bytes = 0;
    ~CachedBuffers() {
        for (auto* buffer : {vertices.release(), lines.release(), boundaries.release(), indices.release()})
            if (buffer) buffer->deleteLater();
    }
};
class UploadCache {
public:
    explicit UploadCache(std::size_t limit) : limit(std::min(limit, MaxFrameCacheBytes)) {}
    const std::size_t limit;
    std::list<std::unique_ptr<CachedBuffers>> entries;
    std::size_t bytes = 0;
    FrameCacheStats stats;
    void clear() { entries.clear(); bytes = 0; }
    CachedBuffers* find(const std::shared_ptr<const Frame>& owner) {
        auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e->owner == owner; });
        if (it == entries.end()) return nullptr;
        ++stats.hits;
        entries.splice(entries.begin(), entries, it);
        return entries.front().get();
    }
    void insert(std::unique_ptr<CachedBuffers> entry) {
        require(entry->bytes <= limit, "RHI frame cache budget exceeded");
        const auto size = entry->bytes;
        entries.push_front(std::move(entry));
        while (entries.size() > MaxFrameCacheEntries || size > limit - bytes) {
            bytes -= entries.back()->bytes; entries.pop_back();
        }
        bytes += size;
        ++stats.uploads;
    }
};

Executor::Executor(std::size_t imageCacheEntries, std::size_t imageCacheBytes, std::size_t frameCacheBytes)
    : pipelines(new PipelineCache), uploads(new UploadCache(frameCacheBytes)),
      imageUploads(new ImageCache(imageCacheEntries,imageCacheBytes)) {}
Executor::~Executor() { releasePassPipelines(); }
void Executor::clearFrameCache() { uploads->clear(); imageUploads->clear(); }
FrameCacheStats Executor::frameCacheStats() const { return uploads->stats; }
ImageCacheStats Executor::imageCacheStats() const { return imageUploads->snapshot(); }
void Executor::releasePassPipelines() { pipelines->release(); }
bool Executor::needsCoverageStencil(const Frame& frame) const { return coverageResolveCount(frame) != 0; }

void Executor::prepareResources(QRhiRenderTarget* target, const Frame& frame, bool transient) {
    require(target && target->rhi(), "RHI render target is required");
    QRhi* rhi = target->rhi();
    require(!device || device == rhi, "Executor cannot cross device owners");
    device = rhi;
    const std::size_t extra = needsStencilClear(frame) ? 3 : 0;
    require(frame.vertices.size() <= std::size_t(std::numeric_limits<int>::max()) / sizeof(Vertex) - extra &&
            frame.analyticLines.size() <= std::size_t(std::numeric_limits<int>::max()) / sizeof(AnalyticLine) &&
            frame.coverageBoundaries.size() <= std::size_t(std::numeric_limits<int>::max()) / sizeof(CoverageBoundary) &&
            frame.indices.size() <= std::size_t(std::numeric_limits<int>::max()) / sizeof(std::uint32_t),
            "RHI buffer size exceeds supported range");
    const int required = std::max(int(sizeof(Vertex)), int((frame.vertices.size() + extra) * sizeof(Vertex)));
    if (transient) ensureBuffer(vertices, rhi, QRhiBuffer::VertexBuffer, required, "RHI vertex allocation failed");
    const int lineBytes = int(frame.analyticLines.size() * sizeof(AnalyticLine));
    if (transient && lineBytes) ensureBuffer(analyticLines, rhi, QRhiBuffer::VertexBuffer,
                                lineBytes, "RHI analytic-line allocation failed");
    const int boundaryBytes = int(frame.coverageBoundaries.size() * sizeof(CoverageBoundary));
    if (transient && boundaryBytes) ensureBuffer(coverageBoundaries, rhi, QRhiBuffer::VertexBuffer,
                                   boundaryBytes, "RHI coverage-boundary allocation failed");
    const int indexBytes = int(frame.indices.size() * sizeof(std::uint32_t));
    if (transient && indexBytes) ensureBuffer(indices, rhi, QRhiBuffer::IndexBuffer,
                                 indexBytes, "RHI index allocation failed");
    if (!uniforms) {
        ensureBuffer(uniforms, rhi, QRhiBuffer::UniformBuffer, 64, "RHI uniform allocation failed");
        bindings.reset(rhi->newShaderResourceBindings());
        bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0,
            QRhiShaderResourceBinding::VertexStage, uniforms.get())});
        require(bindings->create(), "RHI bindings creation failed");
    }
    if (!frame.images.empty()) {
        require(frame.imageVertices.size() <= std::size_t(std::numeric_limits<int>::max()) / sizeof(ImageVertex),
                "RHI image vertex limit");
        ensureBuffer(imageVertices, rhi, QRhiBuffer::VertexBuffer,
                     std::max(int(sizeof(ImageVertex)), int(frame.imageVertices.size()*sizeof(ImageVertex))),
                     "RHI image vertex allocation failed");
        if (!sampler) {
            sampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                          QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            require(sampler && sampler->create(), "RHI sampler creation failed");
        }
        if (!imageLayoutBindings) {
            // Pipelines retain their layout owner across frames; actual textures
            // use compatible bindings with independently retired lifetimes.
            imageLayoutTexture.reset(rhi->newTexture(QRhiTexture::RGBA8,QSize(1,1)));
            require(imageLayoutTexture && imageLayoutTexture->create(), "RHI image layout texture failed");
            auto layout = std::unique_ptr<QRhiShaderResourceBindings>(rhi->newShaderResourceBindings());
            require(bool(layout), "RHI image layout allocation failed");
            layout->setBindings({QRhiShaderResourceBinding::uniformBuffer(0,QRhiShaderResourceBinding::VertexStage,uniforms.get()),
                QRhiShaderResourceBinding::sampledTexture(1,QRhiShaderResourceBinding::FragmentStage,imageLayoutTexture.get(),sampler.get())});
            require(layout->create(), "RHI image layout creation failed");
            imageLayoutBindings = std::move(layout);
        }
    }
    pipelines->prepare(target, bindings.get(), frame, imageLayoutBindings.get());
}


Executor::Counts Executor::render(QRhiRenderTarget* target, const Frame& frame, QRhiCommandBuffer* cb,
                                  std::shared_ptr<const Frame> owner) {
    require(target && target->rhi() && cb && target->rhi() == cb->rhi(),
            "RHI target and command buffer must share a device");
    // The cache budget limits retention, not the size of a valid render.
    const auto vertexCount = std::max<std::size_t>(1, frame.vertices.size() + (needsStencilClear(frame) ? 3 : 0));
    const auto bufferBytes = vertexCount * sizeof(Vertex) + frame.analyticLines.size() * sizeof(AnalyticLine) +
        frame.coverageBoundaries.size() * sizeof(CoverageBoundary) + frame.indices.size() * sizeof(std::uint32_t);
    const bool cacheable = owner && bufferBytes <= uploads->limit;
    prepareResources(target, frame, !cacheable);
    auto* cached = cacheable ? uploads->find(owner) : nullptr;
    const bool upload = cacheable && !cached;
    std::vector<Vertex> packed;
    if (upload) {
        auto entry = std::make_unique<CachedBuffers>();
        entry->owner = std::move(owner);
        const bool clear = needsStencilClear(frame);
        packed = frame.vertices;
        if (clear) packed.insert(packed.end(), {{0, 0, 0, 0, 0, 0}, {2.f * frame.width, 0, 0, 0, 0, 0},
                                               {0, 2.f * frame.height, 0, 0, 0, 0}});
        if (packed.empty()) packed.resize(1); // The command buffer always binds slot zero.
        const auto vb = packed.size() * sizeof(Vertex), lb = frame.analyticLines.size() * sizeof(AnalyticLine),
            bb = frame.coverageBoundaries.size() * sizeof(CoverageBoundary), ib = frame.indices.size() * sizeof(std::uint32_t);
        entry->bytes = vb + lb + bb + ib;
        require(entry->bytes <= MaxFrameCacheBytes, "cache-budget-limit");
        entry->vertices = immutableBuffer(device, QRhiBuffer::VertexBuffer, vb);
        entry->lines = immutableBuffer(device, QRhiBuffer::VertexBuffer, lb);
        entry->boundaries = immutableBuffer(device, QRhiBuffer::VertexBuffer, bb);
        entry->indices = immutableBuffer(device, QRhiBuffer::IndexBuffer, ib);
        uploads->insert(std::move(entry));
        cached = uploads->entries.front().get();
    }
    auto* vertexBuffer = cached ? cached->vertices.get() : vertices.get();
    auto* lineBuffer = cached ? cached->lines.get() : analyticLines.get();
    auto* boundaryBuffer = cached ? cached->boundaries.get() : coverageBoundaries.get();
    auto* indexBuffer = cached ? cached->indices.get() : indices.get();
    struct UpdateBatch {
        QRhiResourceUpdateBatch* batch;
        ~UpdateBatch() { if (batch) batch->release(); }
    } pending{device->nextResourceUpdateBatch()};
    auto* updates = pending.batch;
    std::vector<ImageCache::Entry> imageResources, newImages;
    if (!frame.images.empty()) {
        imageResources.reserve(frame.images.size());
        for (std::size_t i=0;i<frame.images.size();++i) {
            const auto& image = frame.images[i];
            auto resource = cached && i < cached->images.size() ? cached->images[i] : imageUploads->find(image);
            if (resource) { imageResources.push_back(std::move(resource)); continue; }
            const auto pendingImage = std::find_if(newImages.begin(),newImages.end(),
                [&](const auto& entry){ return entry->owner == image; });
            if (pendingImage != newImages.end()) { imageResources.push_back(*pendingImage); continue; }
            resource = imageUploads->create(image);
            resource->texture = device->newTexture(QRhiTexture::RGBA8, QSize(image->width,image->height));
            require(resource->texture && resource->texture->create(), "RHI image texture creation failed");
            resource->bindings = device->newShaderResourceBindings();
            require(resource->bindings, "RHI image bindings allocation failed");
            resource->bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0,
                QRhiShaderResourceBinding::VertexStage, uniforms.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                          resource->texture, sampler.get())});
            require(resource->bindings->create(), "RHI image bindings creation failed");
            const QImage pixels(image->rgba.data(), image->width, image->height, image->width*4,
                                QImage::Format_RGBA8888_Premultiplied);
            updates->uploadTexture(resource->texture, pixels.copy()); // batch owns its upload bytes
            newImages.push_back(resource); imageResources.push_back(std::move(resource));
        }
        if (!frame.imageVertices.empty()) updates->updateDynamicBuffer(imageVertices.get(), 0,
            int(frame.imageVertices.size()*sizeof(ImageVertex)), frame.imageVertices.data());
    }
    if (upload) {
        updates->uploadStaticBuffer(vertexBuffer, packed.data());
        if (lineBuffer) updates->uploadStaticBuffer(lineBuffer, frame.analyticLines.data());
        if (boundaryBuffer) updates->uploadStaticBuffer(boundaryBuffer, frame.coverageBoundaries.data());
        if (indexBuffer) updates->uploadStaticBuffer(indexBuffer, frame.indices.data());
    }
    QMatrix4x4 matrix = device->clipSpaceCorrMatrix();
    matrix.ortho(0, float(frame.width), float(frame.height), 0, -1, 1);
    const int lineBytes = int(frame.analyticLines.size() * sizeof(AnalyticLine));
    updates->updateDynamicBuffer(uniforms.get(), 0, 64, matrix.constData());
    if (!cached && !frame.vertices.empty())
        updates->updateDynamicBuffer(vertices.get(), 0, int(frame.vertices.size() * sizeof(Vertex)), frame.vertices.data());
    if (!cached && !frame.analyticLines.empty())
        updates->updateDynamicBuffer(analyticLines.get(), 0, lineBytes, frame.analyticLines.data());
    if (!cached && !frame.coverageBoundaries.empty())
        updates->updateDynamicBuffer(coverageBoundaries.get(), 0,
            int(frame.coverageBoundaries.size() * sizeof(CoverageBoundary)), frame.coverageBoundaries.data());
    if (!cached && needsStencilClear(frame)) {
        // This triangle covers every pixel centre without touching color.
        const Vertex clear[] = {{0, 0, 0, 0, 0, 0}, {2.f * frame.width, 0, 0, 0, 0, 0},
                                {0, 2.f * frame.height, 0, 0, 0, 0}};
        updates->updateDynamicBuffer(vertices.get(), int(frame.vertices.size() * sizeof(Vertex)), sizeof(clear), clear);
    }
    if (!cached && !frame.indices.empty())
        updates->updateDynamicBuffer(indices.get(), 0, int(frame.indices.size() * sizeof(std::uint32_t)), frame.indices.data());
    std::vector<QRhiShaderResourceBindings*> imageBindings;
    imageBindings.reserve(imageResources.size());
    for (const auto& image : imageResources) imageBindings.push_back(image->bindings);
    cb->beginPass(target, QColor::fromRgbF(frame.clear[0], frame.clear[1], frame.clear[2], frame.clear[3]), {1, 0}, updates);
    pending.batch = nullptr;
    const auto counts = recordDraws(target, frame, cb, *pipelines, bindings.get(),
        {vertexBuffer, lineBuffer, boundaryBuffer, indexBuffer, imageVertices.get()}, imageBindings);
    cb->endPass();
    for (const auto& resource : newImages) imageUploads->insert(resource);
    if (cached && cached->images.empty() &&
        std::all_of(imageResources.begin(),imageResources.end(),[&](const auto& e){ return imageUploads->contains(e); }))
        cached->images = imageResources;
    return counts;
}

QByteArray Executor::shaderIdentity() const { return pipelines->shaderIdentity(); }
}}}
