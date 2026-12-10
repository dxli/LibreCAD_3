#pragma once
#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <memory>

namespace lc { namespace rhi { namespace detail {
class PipelineCache;

// Owns frame buffers and records commands; target, frame and commands are borrowed.
class Executor {
public:
    struct Counts { unsigned draws = 0, indexed = 0; };
    Executor();
    ~Executor();
    void releasePassPipelines(); // Call before destroying the pass descriptor.
    bool needsCoverageStencil(const viewer::render::Frame& frame) const;
    Counts render(QRhiRenderTarget* target, const viewer::render::Frame& frame,
                  QRhiCommandBuffer* commands);
    QByteArray shaderIdentity() const;
private:
    void prepareResources(QRhiRenderTarget* target, const viewer::render::Frame& frame);
    QRhi* device = nullptr;
    std::unique_ptr<PipelineCache> pipelines;
    std::unique_ptr<QRhiBuffer> vertices, analyticLines, coverageBoundaries, indices, uniforms;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
};
}}}
