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
using viewer::render::DrawSource;
using viewer::render::Frame;
using viewer::render::ImageVertex;
using viewer::render::Vertex;
using viewer::render::resolvesCoverage;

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
        if (entry->bytes > MaxFrameCacheBytes) throw std::invalid_argument("cache-budget-limit");
        const auto size = entry->bytes;
        entries.push_front(std::move(entry));
        while (entries.size() > MaxFrameCacheEntries || size > MaxFrameCacheBytes - bytes) {
            bytes -= entries.back()->bytes; entries.pop_back();
        }
        bytes += size;
        ++stats.uploads;
    }
};

Executor::Executor(std::size_t imageCacheEntries, std::size_t imageCacheBytes)
    : pipelines(new PipelineCache), uploads(new UploadCache),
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

namespace {
// Borrowed resources valid for the duration of one command recording.
struct DrawBuffers {
    QRhiBuffer *vertexBuffer, *lineBuffer, *boundaryBuffer, *indexBuffer, *imageVertices;
};

Executor::Counts recordDraws(QRhiRenderTarget* target, const Frame& frame, QRhiCommandBuffer* cb,
                            PipelineCache* pipelines, QRhiShaderResourceBindings* bindings,
                            const DrawBuffers& buffers, const std::vector<ImageCache::Entry>& imageResources) {
    Executor::Counts counts;
    cb->setGraphicsPipeline(pipelines->base()); cb->setShaderResources(bindings);
    const auto targetSize = target->pixelSize();
    cb->setViewport({0, 0, float(targetSize.width()), float(targetSize.height())});
    if (!frame.vertices.empty() || !frame.analyticLines.empty() || !frame.coverageBoundaries.empty() || !frame.imageVertices.empty()) {
        const QRhiCommandBuffer::VertexInput baseInput(buffers.vertexBuffer, 0);
        cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : buffers.indexBuffer, 0,
                           QRhiCommandBuffer::IndexUInt32);
        if (frame.draws.empty()) {
            if (frame.indices.empty()) cb->draw(quint32(frame.vertices.size()));
            else { cb->drawIndexed(quint32(frame.indices.size())); ++counts.indexed; }
            ++counts.draws;
        } else {
            unsigned reference = 0;
            for (const auto& draw : frame.draws) {
                if (draw.source == DrawSource::Image) {
                    const QRhiCommandBuffer::VertexInput input(buffers.imageVertices, 0);
                    cb->setGraphicsPipeline(pipelines->image());
                    cb->setShaderResources(imageResources[draw.image]->bindings);
                    cb->setVertexInput(0, 1, &input);
                    cb->draw(quint32(draw.count), 1, quint32(draw.first)); ++counts.draws;
                    continue;
                }
                cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : buffers.indexBuffer, 0,
                                   QRhiCommandBuffer::IndexUInt32);
                const bool unionDraw = resolvesCoverage(draw.coverage);
                if (draw.hasStencilMask()) {
                    // The mask uses stencil value 1; its clipped union uses 2.
                    cb->setGraphicsPipeline(pipelines->clearStencil()); cb->setShaderResources(bindings);
                    cb->setStencilRef(0); cb->draw(3, 1, quint32(frame.vertices.size()));
                    cb->setGraphicsPipeline(pipelines->mask()); cb->setShaderResources(bindings);
                    cb->setStencilRef(1);
                    cb->draw(quint32(draw.stencilMask.count), 1, quint32(draw.stencilMask.first));
                    cb->setGraphicsPipeline(pipelines->maskedUnion()); cb->setShaderResources(bindings);
                    cb->setStencilRef(1); reference = 2;
                } else if (unionDraw && reference == 255) {
                    cb->setGraphicsPipeline(pipelines->clearStencil()); cb->setShaderResources(bindings);
                    cb->setStencilRef(0); cb->draw(3, 1, quint32(frame.vertices.size())); reference = 0;
                }
                if (!draw.hasStencilMask()) {
                    cb->setGraphicsPipeline(pipelines->forDraw(draw)); cb->setShaderResources(bindings);
                    if (unionDraw) cb->setStencilRef(++reference);
                }
                if (draw.hasBoundaryCoverage()) {
                    const QRhiCommandBuffer::VertexInput input(buffers.boundaryBuffer, 0);
                    cb->setGraphicsPipeline(pipelines->coverageBoundary());
                    cb->setShaderResources(bindings); cb->setStencilRef(reference);
                    cb->setVertexInput(0, 1, &input);
                    cb->draw(6, quint32(draw.boundary.count), 0, quint32(draw.boundary.first));
                    cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : buffers.indexBuffer, 0,
                                       QRhiCommandBuffer::IndexUInt32);
                    cb->setGraphicsPipeline(pipelines->forDraw(draw)); cb->setShaderResources(bindings);
                }
                if (draw.source == DrawSource::AnalyticLines) {
                    const QRhiCommandBuffer::VertexInput input(buffers.lineBuffer, 0);
                    cb->setVertexInput(0, 1, &input);
                    cb->draw(6, quint32(draw.count), 0, quint32(draw.first));
                }
                else if (draw.source == DrawSource::Indices) {
                    cb->drawIndexed(quint32(draw.count), 1, quint32(draw.first)); ++counts.indexed;
                }
                else cb->draw(quint32(draw.count), 1, quint32(draw.first));
                ++counts.draws;
            }
        }
    }
    cb->endPass();
    return counts;
}
}

Executor::Counts Executor::render(QRhiRenderTarget* target, const Frame& frame, QRhiCommandBuffer* cb,
                                  std::shared_ptr<const Frame> owner) {
    require(target && target->rhi() && cb && target->rhi() == cb->rhi(),
            "RHI target and command buffer must share a device");
    prepareResources(target, frame, !owner);
    auto* cached = owner ? uploads->find(owner) : nullptr;
    const bool upload = owner && !cached;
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
    cb->beginPass(target, QColor::fromRgbF(frame.clear[0], frame.clear[1], frame.clear[2], frame.clear[3]), {1, 0}, updates);
    pending.batch = nullptr;
    const auto counts = recordDraws(target, frame, cb, pipelines.get(), bindings.get(),
        {vertexBuffer, lineBuffer, boundaryBuffer, indexBuffer, imageVertices.get()}, imageResources);
    for (const auto& resource : newImages) imageUploads->insert(resource);
    if (cached && cached->images.empty() &&
        std::all_of(imageResources.begin(),imageResources.end(),[&](const auto& e){ return imageUploads->contains(e); }))
        cached->images = imageResources;
    return counts;
}

QByteArray Executor::shaderIdentity() const { return pipelines->shaderIdentity(); }
}}}
