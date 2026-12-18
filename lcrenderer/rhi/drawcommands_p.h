#pragma once

#include "painters/renderframe.h"
#include <rhi/qrhi.h>
#include <vector>

namespace lc { namespace rhi { namespace detail {
class PipelineCache;

// All resources are borrowed for the duration of one active pass.
struct DrawBuffers {
    QRhiBuffer *vertices, *lines, *boundaries, *indices, *imageVertices;
};
struct DrawCounts { unsigned draws = 0, indexed = 0; };
DrawCounts recordDraws(QRhiRenderTarget* target, const viewer::render::Frame& frame,
                        QRhiCommandBuffer* commands, const PipelineCache& pipelines,
                        QRhiShaderResourceBindings* bindings, const DrawBuffers& buffers,
                        const std::vector<QRhiShaderResourceBindings*>& images);
}}}
