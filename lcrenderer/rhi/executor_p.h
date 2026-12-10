#pragma once
#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <memory>

namespace lc { namespace rhi { namespace detail {
std::size_t coverageResolveCount(const viewer::render::Frame& frame);
template<class T>
bool sameOwner(const T* owner, const T* resource) noexcept {
    return owner && owner == resource;
}

// Owns buffers/pipelines and borrows the prepared target; never owns frame timing.
class Executor {
public:
    struct Counts { unsigned draws = 0, indexed = 0; };
    Executor();
    void releaseTarget(); // Call before destroying the borrowed target.
    Counts render(QRhiRenderTarget* target, const viewer::render::Frame& frame,
                  QRhiCommandBuffer* commands);
    QByteArray shaderIdentity() const;
private:
    void prepareResources(QRhiRenderTarget* target, const viewer::render::Frame& frame);
    QRhiGraphicsPipeline* pipelineFor(const viewer::render::DrawRange& draw) const;
    QShader vertex, fragment, straightFragment, analyticLineVertex, analyticLineFragment,
        coverageBoundaryVertex, coverageBoundaryFragment;
    QRhi* device = nullptr;
    QRhiRenderTarget* target = nullptr;
    QRhiRenderPassDescriptor* pass = nullptr;
    std::unique_ptr<QRhiBuffer> vertices, analyticLines, coverageBoundaries, indices, uniforms;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline, unionPipeline, maskedUnionPipeline,
        straightPipeline, unionStraightPipeline, maskPipeline, clearStencil, analyticLinePipeline,
        coverageBoundaryPipeline;
};
}}}
