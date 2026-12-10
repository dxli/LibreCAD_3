#include "executor_p.h"
#include "pipelinecache_p.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
namespace {
using viewer::render::AnalyticLine;
using viewer::render::CoverageBoundary;
using viewer::render::DrawSource;
using viewer::render::Frame;
using viewer::render::Vertex;
using viewer::render::resolvesCoverage;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

Executor::Executor() : pipelines(new PipelineCache) {}
Executor::~Executor() { releasePassPipelines(); }
void Executor::releasePassPipelines() { pipelines->release(); }
bool Executor::needsCoverageStencil(const Frame& frame) const { return coverageResolveCount(frame) != 0; }

void Executor::prepareResources(QRhiRenderTarget* target, const Frame& frame) {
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
    if (!vertices || vertices->size() < quint32(required)) {
        vertices.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, required));
        require(vertices && vertices->create(), "RHI vertex allocation failed");
    }
    const int lineBytes = int(frame.analyticLines.size() * sizeof(AnalyticLine));
    if (lineBytes && (!analyticLines || analyticLines->size() < quint32(lineBytes))) {
        analyticLines.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, lineBytes));
        require(analyticLines && analyticLines->create(), "RHI analytic-line allocation failed");
    }
    const int boundaryBytes = int(frame.coverageBoundaries.size() * sizeof(CoverageBoundary));
    if (boundaryBytes && (!coverageBoundaries || coverageBoundaries->size() < quint32(boundaryBytes))) {
        coverageBoundaries.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, boundaryBytes));
        require(coverageBoundaries && coverageBoundaries->create(), "RHI coverage-boundary allocation failed");
    }
    const int indexBytes = int(frame.indices.size() * sizeof(std::uint32_t));
    if (indexBytes && (!indices || indices->size() < quint32(indexBytes))) {
        indices.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::IndexBuffer, indexBytes));
        require(indices && indices->create(), "RHI index allocation failed");
    }
    if (!uniforms) {
        uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
        require(uniforms->create(), "RHI uniform allocation failed");
        bindings.reset(rhi->newShaderResourceBindings());
        bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0,
            QRhiShaderResourceBinding::VertexStage, uniforms.get())});
        require(bindings->create(), "RHI bindings creation failed");
    }
    pipelines->prepare(target, bindings.get(), frame);
}

Executor::Counts Executor::render(QRhiRenderTarget* target, const Frame& frame, QRhiCommandBuffer* cb) {
    require(target && target->rhi() && cb && target->rhi() == cb->rhi(),
            "RHI target and command buffer must share a device");
    prepareResources(target, frame);
    Counts counts;
    auto* updates = device->nextResourceUpdateBatch();
    QMatrix4x4 matrix = device->clipSpaceCorrMatrix();
    matrix.ortho(0, float(frame.width), float(frame.height), 0, -1, 1);
    const int lineBytes = int(frame.analyticLines.size() * sizeof(AnalyticLine));
    updates->updateDynamicBuffer(uniforms.get(), 0, 64, matrix.constData());
    if (!frame.vertices.empty())
        updates->updateDynamicBuffer(vertices.get(), 0, int(frame.vertices.size() * sizeof(Vertex)), frame.vertices.data());
    if (!frame.analyticLines.empty())
        updates->updateDynamicBuffer(analyticLines.get(), 0, lineBytes, frame.analyticLines.data());
    if (!frame.coverageBoundaries.empty())
        updates->updateDynamicBuffer(coverageBoundaries.get(), 0,
            int(frame.coverageBoundaries.size() * sizeof(CoverageBoundary)), frame.coverageBoundaries.data());
    if (needsStencilClear(frame)) {
        // This triangle covers every pixel centre without touching color.
        const Vertex clear[] = {{0, 0, 0, 0, 0, 0}, {2.f * frame.width, 0, 0, 0, 0, 0},
                                {0, 2.f * frame.height, 0, 0, 0, 0}};
        updates->updateDynamicBuffer(vertices.get(), int(frame.vertices.size() * sizeof(Vertex)), sizeof(clear), clear);
    }
    if (!frame.indices.empty())
        updates->updateDynamicBuffer(indices.get(), 0, int(frame.indices.size() * sizeof(std::uint32_t)), frame.indices.data());
    cb->beginPass(target, QColor::fromRgbF(frame.clear[0], frame.clear[1], frame.clear[2], frame.clear[3]), {1, 0}, updates);
    cb->setGraphicsPipeline(pipelines->base()); cb->setShaderResources(bindings.get());
    cb->setViewport({0, 0, float(frame.width), float(frame.height)});
    if (!frame.vertices.empty() || !frame.analyticLines.empty() || !frame.coverageBoundaries.empty()) {
        const QRhiCommandBuffer::VertexInput baseInput(vertices.get(), 0);
        cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : indices.get(), 0,
                           QRhiCommandBuffer::IndexUInt32);
        if (frame.draws.empty()) {
            if (frame.indices.empty()) cb->draw(quint32(frame.vertices.size()));
            else { cb->drawIndexed(quint32(frame.indices.size())); ++counts.indexed; }
            ++counts.draws;
        } else {
            unsigned reference = 0;
            for (const auto& draw : frame.draws) {
                cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : indices.get(), 0,
                                   QRhiCommandBuffer::IndexUInt32);
                const bool unionDraw = resolvesCoverage(draw.coverage);
                if (draw.hasStencilMask()) {
                    // The mask uses stencil value 1; its clipped union uses 2.
                    cb->setGraphicsPipeline(pipelines->clearStencil()); cb->setShaderResources(bindings.get());
                    cb->setStencilRef(0); cb->draw(3, 1, quint32(frame.vertices.size()));
                    cb->setGraphicsPipeline(pipelines->mask()); cb->setShaderResources(bindings.get());
                    cb->setStencilRef(1);
                    cb->draw(quint32(draw.stencilMask.count), 1, quint32(draw.stencilMask.first));
                    cb->setGraphicsPipeline(pipelines->maskedUnion()); cb->setShaderResources(bindings.get());
                    cb->setStencilRef(1); reference = 2;
                } else if (unionDraw && reference == 255) {
                    cb->setGraphicsPipeline(pipelines->clearStencil()); cb->setShaderResources(bindings.get());
                    cb->setStencilRef(0); cb->draw(3, 1, quint32(frame.vertices.size())); reference = 0;
                }
                if (!draw.hasStencilMask()) {
                    cb->setGraphicsPipeline(pipelines->forDraw(draw)); cb->setShaderResources(bindings.get());
                    if (unionDraw) cb->setStencilRef(++reference);
                }
                if (draw.hasBoundaryCoverage()) {
                    const QRhiCommandBuffer::VertexInput input(coverageBoundaries.get(), 0);
                    cb->setGraphicsPipeline(pipelines->coverageBoundary());
                    cb->setShaderResources(bindings.get()); cb->setStencilRef(reference);
                    cb->setVertexInput(0, 1, &input);
                    cb->draw(6, quint32(draw.boundary.count), 0, quint32(draw.boundary.first));
                    cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : indices.get(), 0,
                                       QRhiCommandBuffer::IndexUInt32);
                    cb->setGraphicsPipeline(pipelines->forDraw(draw)); cb->setShaderResources(bindings.get());
                }
                if (draw.source == DrawSource::AnalyticLines) {
                    const QRhiCommandBuffer::VertexInput input(analyticLines.get(), 0);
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

QByteArray Executor::shaderIdentity() const { return pipelines->shaderIdentity(); }
}}}
