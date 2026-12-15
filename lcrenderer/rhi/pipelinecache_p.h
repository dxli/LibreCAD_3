#pragma once
#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <memory>

namespace lc { namespace rhi { namespace detail {
std::size_t coverageResolveCount(const viewer::render::Frame& frame);
bool needsStencilClear(const viewer::render::Frame& frame);

// Owns shaders and pipelines tied to one QRhi render pass.
class PipelineCache {
public:
    PipelineCache();
    void release(); // Call before destroying the render pass or shader bindings.
    void prepare(QRhiRenderTarget* target, QRhiShaderResourceBindings* bindings,
                 const viewer::render::Frame& frame, QRhiShaderResourceBindings* imageBindings = nullptr);
    QRhiGraphicsPipeline* base() const { return pipeline_.get(); }
    QRhiGraphicsPipeline* mask() const { return mask_.get(); }
    QRhiGraphicsPipeline* forDraw(const viewer::render::DrawRange& draw) const;
    QRhiGraphicsPipeline* clearStencil() const { return clearStencil_.get(); }
    QRhiGraphicsPipeline* maskedUnion() const { return maskedUnion_.get(); }
    QRhiGraphicsPipeline* coverageBoundary() const { return coverageBoundaryPipeline_.get(); }
    QRhiGraphicsPipeline* image() const { return imagePipeline_.get(); }
    QByteArray shaderIdentity() const;
private:
    enum class PipelineKind { Triangles, Union, MaskedUnion, Mask, ClearStencil };
    enum class InputLayout { Triangles, AnalyticLine, CoverageBoundary, Image };
    std::unique_ptr<QRhiGraphicsPipeline> create(QRhiRenderTarget* target,
        QRhiShaderResourceBindings* bindings, PipelineKind kind,
        viewer::render::ColorEncoding encoding = viewer::render::ColorEncoding::Premultiplied,
        InputLayout input = InputLayout::Triangles);
    QShader vertex_, fragment_, straightFragment_, analyticLineVertex_, analyticLineFragment_,
        coverageBoundaryVertex_, coverageBoundaryFragment_, imageVertex_, imageFragment_;
    QRhi* device_ = nullptr;
    QRhiRenderPassDescriptor* pass_ = nullptr;
    std::unique_ptr<QRhiGraphicsPipeline> pipeline_, unionPipeline_, maskedUnion_, mask_, clearStencil_,
        straightPipeline_, unionStraightPipeline_, analyticLinePipeline_, coverageBoundaryPipeline_, imagePipeline_;
};
}}}
