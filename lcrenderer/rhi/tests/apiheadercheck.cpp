#include "deviceinfo.h"
#include "choiceapi.h"
#include <type_traits>

static_assert(lc::rhi::Api::Unknown != lc::rhi::Api::Vulkan, "RHI API header is standalone");
static_assert(std::is_same<decltype(lc::rhi::apiForRenderer(lc::viewer::render::RendererChoice::Metal)),
                           lc::rhi::Api>::value, "Renderer selection adapter is standalone");
