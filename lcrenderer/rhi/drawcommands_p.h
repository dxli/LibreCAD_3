#pragma once

#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <vector>

namespace lc { namespace rhi { namespace detail {
class PipelineCache;

// All GPU resources are borrowed for one active pass; images remains owned by
// the batch that created it until draw recording finishes.
struct DrawResources {
    QRhiBuffer *vertices, *lines, *boundaries, *indices, *imageVertices;
    QRhiShaderResourceBindings* bindings;
    const std::vector<QRhiShaderResourceBindings*>& images;
};
struct DrawCounts { unsigned draws = 0, indexed = 0; };
DrawCounts recordDraws(QRhiRenderTarget* target, const viewer::render::Frame& frame,
                        QRhiCommandBuffer* commands, const PipelineCache& pipelines,
                        const DrawResources& resources);
}}}
