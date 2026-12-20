#pragma once
#include "painters/renderframe.h"
#include "renderstats.h"
#include "drawcommands_p.h"
#include <rhi/qrhi.h>
#include <memory>
#include <list>

namespace lc { namespace rhi { namespace detail {
class PipelineCache;
class UploadCache;
class ImageCache;

// Owns frame buffers and records commands; target, frame and commands are borrowed.
class Executor {
public:
    using Counts = DrawCounts;
    explicit Executor(std::size_t imageCacheEntries = MaxImageCacheEntries,
                      std::size_t imageCacheBytes = MaxImageCacheBytes,
                      std::size_t frameCacheBytes = MaxFrameCacheBytes);
    ~Executor();
    void releasePassPipelines(); // Call before destroying the pass descriptor.
    bool needsCoverageStencil(const viewer::render::Frame& frame) const;
    Counts render(QRhiRenderTarget* target, const viewer::render::Frame& frame,
                  QRhiCommandBuffer* commands, std::shared_ptr<const viewer::render::Frame> owner = {});
    void clearFrameCache();
    FrameCacheStats frameCacheStats() const;
    ImageCacheStats imageCacheStats() const;
    QByteArray shaderIdentity() const;
private:
    void prepareResources(QRhiRenderTarget* target, const viewer::render::Frame& frame, bool transient);
    QRhi* device = nullptr;
    std::unique_ptr<PipelineCache> pipelines;
    std::unique_ptr<UploadCache> uploads;
    std::unique_ptr<ImageCache> imageUploads;
    std::unique_ptr<QRhiBuffer> vertices, analyticLines, coverageBoundaries, indices, uniforms, imageVertices;
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiTexture> imageLayoutTexture;
    std::unique_ptr<QRhiShaderResourceBindings> imageLayoutBindings;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
};
}}}
