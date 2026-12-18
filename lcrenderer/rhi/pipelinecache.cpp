#include "pipelinecache_p.h"
#include "shader_p.h"
#include <QCryptographicHash>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
namespace {
using viewer::render::AnalyticLine;
using viewer::render::ColorEncoding;
using viewer::render::CoverageBoundary;
using viewer::render::DrawSource;
using viewer::render::Frame;
using viewer::render::ImageVertex;
using viewer::render::Vertex;
using viewer::render::resolvesCoverage;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

}

std::size_t coverageResolveCount(const Frame& frame) {
    return std::count_if(frame.draws.begin(), frame.draws.end(),
        [](const auto& draw) { return resolvesCoverage(draw.coverage); });
}

bool needsStencilClear(const Frame& frame) {
    return coverageResolveCount(frame) > 255 || std::any_of(frame.draws.begin(), frame.draws.end(),
        [](const auto& draw) { return draw.hasStencilMask(); });
}

static_assert(sizeof(Vertex) == 6 * sizeof(float), "RHI vertex layout must be packed floats");
static_assert(sizeof(CoverageBoundary) == 25 * sizeof(float), "RHI coverage-boundary layout must be packed");

PipelineCache::PipelineCache()
    : vertex_(resourceShader(":/librecad/rhi/triangles.vert.qsb", QShader::VertexStage)),
      fragment_(resourceShader(":/librecad/rhi/triangles.frag.qsb", QShader::FragmentStage)),
      straightFragment_(resourceShader(":/librecad/rhi/triangles_straight.frag.qsb", QShader::FragmentStage)),
      analyticLineVertex_(resourceShader(":/librecad/rhi/analytic_line.vert.qsb", QShader::VertexStage,
                                         ShaderLayout::AnalyticLine)),
      analyticLineFragment_(resourceShader(":/librecad/rhi/analytic_line.frag.qsb", QShader::FragmentStage,
                                           ShaderLayout::AnalyticLine)),
      coverageBoundaryVertex_(resourceShader(":/librecad/rhi/coverage_boundary.vert.qsb", QShader::VertexStage,
                                             ShaderLayout::CoverageBoundary)),
      coverageBoundaryFragment_(resourceShader(":/librecad/rhi/coverage_boundary.frag.qsb", QShader::FragmentStage,
                                               ShaderLayout::CoverageBoundary)),
      imageVertex_(resourceShader(":/librecad/rhi/image.vert.qsb", QShader::VertexStage, ShaderLayout::Image)),
      imageFragment_(resourceShader(":/librecad/rhi/image.frag.qsb", QShader::FragmentStage, ShaderLayout::Image)) {}

void PipelineCache::release() {
    clearStencil_.reset(); analyticLinePipeline_.reset(); coverageBoundaryPipeline_.reset(); imagePipeline_.reset();
    mask_.reset(); unionStraightPipeline_.reset(); straightPipeline_.reset();
    maskedUnion_.reset(); unionPipeline_.reset(); pipeline_.reset(); pass_ = nullptr;
}

std::unique_ptr<QRhiGraphicsPipeline> PipelineCache::create(
    QRhiRenderTarget* target, QRhiShaderResourceBindings* bindings, PipelineKind kind,
    ColorEncoding encoding, ShaderLayout input) {
    QRhi* rhi = target->rhi();
    std::unique_ptr<QRhiGraphicsPipeline> result(rhi->newGraphicsPipeline());
    require(bool(result), "RHI pipeline allocation failed");
    const QShader* vertex = &vertex_;
    const QShader* fragment = encoding == ColorEncoding::Straight ? &straightFragment_ : &fragment_;
    quint32 stride = sizeof(Vertex);
    bool perInstance = false;
    switch (input) {
    case ShaderLayout::Triangles: break;
    case ShaderLayout::AnalyticLine:
        vertex = &analyticLineVertex_; fragment = &analyticLineFragment_;
        stride = sizeof(AnalyticLine); perInstance = true; break;
    case ShaderLayout::CoverageBoundary:
        vertex = &coverageBoundaryVertex_; fragment = &coverageBoundaryFragment_;
        stride = sizeof(CoverageBoundary); perInstance = true; break;
    case ShaderLayout::Image:
        vertex = &imageVertex_; fragment = &imageFragment_;
        stride = sizeof(ImageVertex); break;
    }
    result->setShaderStages({{QRhiShaderStage::Vertex, *vertex}, {QRhiShaderStage::Fragment, *fragment}});
    QRhiVertexInputLayout layout;
    layout.setBindings({{stride, perInstance ? QRhiVertexInputBinding::PerInstance : QRhiVertexInputBinding::PerVertex}});
    if (input == ShaderLayout::Image)
        layout.setAttributes({{0,0,QRhiVertexInputAttribute::Float2,offsetof(ImageVertex,x)},
                              {0,1,QRhiVertexInputAttribute::Float2,offsetof(ImageVertex,u)}});
    else if (input == ShaderLayout::AnalyticLine)
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, offsetof(AnalyticLine, ax)},
            {0, 1, QRhiVertexInputAttribute::Float2, offsetof(AnalyticLine, bx)},
            {0, 2, QRhiVertexInputAttribute::Float, offsetof(AnalyticLine, radius)},
            {0, 3, QRhiVertexInputAttribute::UInt, offsetof(AnalyticLine, cap)},
            {0, 4, QRhiVertexInputAttribute::Float4, offsetof(AnalyticLine, r)}});
    else if (input == ShaderLayout::CoverageBoundary)
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::UInt, offsetof(CoverageBoundary, kind)},
            {0, 1, QRhiVertexInputAttribute::Float2, offsetof(CoverageBoundary, ax)},
            {0, 2, QRhiVertexInputAttribute::Float2, offsetof(CoverageBoundary, bx)},
            {0, 3, QRhiVertexInputAttribute::Float2, offsetof(CoverageBoundary, n0x)},
            {0, 4, QRhiVertexInputAttribute::Float2, offsetof(CoverageBoundary, n1x)},
            {0, 5, QRhiVertexInputAttribute::Float2, offsetof(CoverageBoundary, t0x)},
            {0, 6, QRhiVertexInputAttribute::Float2, offsetof(CoverageBoundary, t1x)},
            {0, 7, QRhiVertexInputAttribute::Float4, offsetof(CoverageBoundary, r)},
            {0, 8, QRhiVertexInputAttribute::Float4, offsetof(CoverageBoundary, drdx)},
            {0, 9, QRhiVertexInputAttribute::Float4, offsetof(CoverageBoundary, drdy)}});
    else
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0},
                              {0, 1, QRhiVertexInputAttribute::Float4, 2 * sizeof(float)}});
    result->setVertexInputLayout(layout);
    result->setCullMode(QRhiGraphicsPipeline::None);
    result->setDepthTest(false); result->setDepthWrite(false);
    QRhiGraphicsPipeline::TargetBlend blend;
    blend.enable = true;
    blend.srcColor = blend.srcAlpha = QRhiGraphicsPipeline::One;
    blend.dstColor = blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    if (kind == PipelineKind::Mask || kind == PipelineKind::ClearStencil)
        blend.colorWrite = QRhiGraphicsPipeline::ColorMask{};
    result->setTargetBlends({blend});
    if (kind != PipelineKind::Triangles) {
        result->setFlags(QRhiGraphicsPipeline::UsesStencilRef);
        result->setStencilTest(true);
        QRhiGraphicsPipeline::StencilOpState operation;
        operation.compareOp = kind == PipelineKind::Union ? QRhiGraphicsPipeline::NotEqual :
            (kind == PipelineKind::MaskedUnion ? QRhiGraphicsPipeline::Equal : QRhiGraphicsPipeline::Always);
        operation.passOp = kind == PipelineKind::MaskedUnion
            ? QRhiGraphicsPipeline::IncrementAndClamp : QRhiGraphicsPipeline::Replace;
        result->setStencilFront(operation); result->setStencilBack(operation);
        result->setStencilReadMask(0xff); result->setStencilWriteMask(0xff);
    }
    result->setShaderResourceBindings(bindings);
    result->setRenderPassDescriptor(target->renderPassDescriptor());
    result->setSampleCount(1);
    require(result->create(), "RHI pipeline creation failed");
    return result;
}

void PipelineCache::prepare(QRhiRenderTarget* target, QRhiShaderResourceBindings* bindings, const Frame& frame,
                            QRhiShaderResourceBindings* imageBindings) {
    require(target && target->rhi() && bindings, "RHI target and bindings are required");
    QRhi* rhi = target->rhi();
    require(!device_ || device_ == rhi, "Pipeline cache cannot cross device owners");
    device_ = rhi;
    if (pass_ != target->renderPassDescriptor()) release();

    const auto unions = coverageResolveCount(frame);
    const bool masked = std::any_of(frame.draws.begin(), frame.draws.end(),
        [](const auto& draw) { return draw.hasStencilMask(); });
    if (!pipeline_) pipeline_ = create(target, bindings, PipelineKind::Triangles);
    if (unions && !unionPipeline_) unionPipeline_ = create(target, bindings, PipelineKind::Union);
    if (masked && !maskedUnion_) maskedUnion_ = create(target, bindings, PipelineKind::MaskedUnion);
    if (masked && !mask_) mask_ = create(target, bindings, PipelineKind::Mask);
    const bool straight = std::any_of(frame.draws.begin(), frame.draws.end(),
        [](const auto& draw) { return draw.colorEncoding == ColorEncoding::Straight; });
    const bool straightUnion = std::any_of(frame.draws.begin(), frame.draws.end(),
        [](const auto& draw) {
            return draw.colorEncoding == ColorEncoding::Straight && resolvesCoverage(draw.coverage);
        });
    if (straight && !straightPipeline_)
        straightPipeline_ = create(target, bindings, PipelineKind::Triangles, ColorEncoding::Straight);
    if (straightUnion && !unionStraightPipeline_)
        unionStraightPipeline_ = create(target, bindings, PipelineKind::Union, ColorEncoding::Straight);
    if (needsStencilClear(frame) && !clearStencil_)
        clearStencil_ = create(target, bindings, PipelineKind::ClearStencil);
    if (!frame.analyticLines.empty() && !analyticLinePipeline_)
        analyticLinePipeline_ = create(target, bindings, PipelineKind::Triangles,
                                       ColorEncoding::Premultiplied, ShaderLayout::AnalyticLine);
    if (!frame.coverageBoundaries.empty() && !coverageBoundaryPipeline_)
        coverageBoundaryPipeline_ = create(target, bindings, PipelineKind::Union,
                                           ColorEncoding::Premultiplied, ShaderLayout::CoverageBoundary);
    if (!frame.images.empty() && !imagePipeline_) {
        require(imageBindings, "RHI image bindings required");
        imagePipeline_ = create(target, imageBindings, PipelineKind::Triangles, ColorEncoding::Premultiplied, ShaderLayout::Image);
    }
    pass_ = target->renderPassDescriptor();
}

QRhiGraphicsPipeline* PipelineCache::forDraw(const viewer::render::DrawRange& draw) const {
    if (draw.source == DrawSource::AnalyticLines) return analyticLinePipeline_.get();
    const bool coverage = resolvesCoverage(draw.coverage);
    if (draw.colorEncoding == ColorEncoding::Straight)
        return coverage ? unionStraightPipeline_.get() : straightPipeline_.get();
    return coverage ? unionPipeline_.get() : pipeline_.get();
}

QByteArray PipelineCache::shaderIdentity() const {
    return QCryptographicHash::hash(vertex_.serialized() + fragment_.serialized() + straightFragment_.serialized() +
                                    analyticLineVertex_.serialized() + analyticLineFragment_.serialized() +
                                    coverageBoundaryVertex_.serialized() + coverageBoundaryFragment_.serialized() +
                                    imageVertex_.serialized() + imageFragment_.serialized(),
                                    QCryptographicHash::Sha256).toHex();
}
}}}
