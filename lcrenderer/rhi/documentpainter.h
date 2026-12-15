#pragma once

#include "painters/recordingadapter.h"
#include <memory>

namespace lc { namespace rhi {
// CAD coordinates and asset policy for a document surface. The returned painter
// owns its CPU resources; prepared frames can outlive it.
std::unique_ptr<viewer::render::RecordingAdapter> createDocumentPainter(
    std::function<std::string()> imageDirectory = {});
}}
