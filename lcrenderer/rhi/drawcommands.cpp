#include "drawcommands_p.h"
#include "pipelinecache_p.h"

namespace lc { namespace rhi { namespace detail {
using viewer::render::DrawSource;
using viewer::render::Frame;
using viewer::render::resolvesCoverage;

DrawCounts recordDraws(QRhiRenderTarget* target, const Frame& frame, QRhiCommandBuffer* cb,
                            const PipelineCache& pipelines, QRhiShaderResourceBindings* bindings,
                            const DrawBuffers& buffers, const std::vector<QRhiShaderResourceBindings*>& imageResources) {
    DrawCounts counts;
    cb->setGraphicsPipeline(pipelines.base()); cb->setShaderResources(bindings);
    const auto targetSize = target->pixelSize();
    cb->setViewport({0, 0, float(targetSize.width()), float(targetSize.height())});
    if (!frame.vertices.empty() || !frame.analyticLines.empty() || !frame.coverageBoundaries.empty() || !frame.imageVertices.empty()) {
        const QRhiCommandBuffer::VertexInput baseInput(buffers.vertices, 0);
        cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : buffers.indices, 0,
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
                    cb->setGraphicsPipeline(pipelines.image());
                    cb->setShaderResources(imageResources[draw.image]);
                    cb->setVertexInput(0, 1, &input);
                    cb->draw(quint32(draw.count), 1, quint32(draw.first)); ++counts.draws;
                    continue;
                }
                cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : buffers.indices, 0,
                                   QRhiCommandBuffer::IndexUInt32);
                const bool unionDraw = resolvesCoverage(draw.coverage);
                if (draw.hasStencilMask()) {
                    // The mask uses stencil value 1; its clipped union uses 2.
                    cb->setGraphicsPipeline(pipelines.clearStencil()); cb->setShaderResources(bindings);
                    cb->setStencilRef(0); cb->draw(3, 1, quint32(frame.vertices.size()));
                    cb->setGraphicsPipeline(pipelines.mask()); cb->setShaderResources(bindings);
                    cb->setStencilRef(1);
                    cb->draw(quint32(draw.stencilMask.count), 1, quint32(draw.stencilMask.first));
                    cb->setGraphicsPipeline(pipelines.maskedUnion()); cb->setShaderResources(bindings);
                    cb->setStencilRef(1); reference = 2;
                } else if (unionDraw && reference == 255) {
                    cb->setGraphicsPipeline(pipelines.clearStencil()); cb->setShaderResources(bindings);
                    cb->setStencilRef(0); cb->draw(3, 1, quint32(frame.vertices.size())); reference = 0;
                }
                if (!draw.hasStencilMask()) {
                    cb->setGraphicsPipeline(pipelines.forDraw(draw)); cb->setShaderResources(bindings);
                    if (unionDraw) cb->setStencilRef(++reference);
                }
                if (draw.hasBoundaryCoverage()) {
                    const QRhiCommandBuffer::VertexInput input(buffers.boundaries, 0);
                    cb->setGraphicsPipeline(pipelines.coverageBoundary());
                    cb->setShaderResources(bindings); cb->setStencilRef(reference);
                    cb->setVertexInput(0, 1, &input);
                    cb->draw(6, quint32(draw.boundary.count), 0, quint32(draw.boundary.first));
                    cb->setVertexInput(0, 1, &baseInput, frame.indices.empty() ? nullptr : buffers.indices, 0,
                                       QRhiCommandBuffer::IndexUInt32);
                    cb->setGraphicsPipeline(pipelines.forDraw(draw)); cb->setShaderResources(bindings);
                }
                if (draw.source == DrawSource::AnalyticLines) {
                    const QRhiCommandBuffer::VertexInput input(buffers.lines, 0);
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
}}}
