#pragma once

#include "api.h"
#include "painters/rendererchoice.h"
#include <stdexcept>

namespace lc { namespace rhi {
// Translate the CPU selection at the host boundary. Legacy has no RHI API.
inline Api apiForRenderer(viewer::render::RendererChoice choice) {
    switch (choice) {
    case viewer::render::RendererChoice::Vulkan: return Api::Vulkan;
    case viewer::render::RendererChoice::Metal: return Api::Metal;
    case viewer::render::RendererChoice::Legacy: break;
    }
    throw std::invalid_argument("renderer has no RHI API");
}
}}
