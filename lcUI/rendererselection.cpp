#include "rendererselection.h"
#include <stdexcept>

namespace lc { namespace ui {
namespace {
#if defined(LC_WITH_LEGACY_RENDERER)
RendererChoice selected = RendererChoice::Legacy;
#elif defined(__APPLE__)
RendererChoice selected = RendererChoice::Metal;
#else
RendererChoice selected = RendererChoice::Vulkan;
#endif
}
RendererChoice rendererChoice() noexcept { return selected; }
RendererChoice selectRenderer(int argc,char* const argv[]) {
    std::string value = "auto";
    bool seen = false;
    for (int i=1;i<argc;++i) {
        const std::string arg(argv[i]);
        if (arg.compare(0,11,"--renderer=") == 0) {
            if (seen) throw std::invalid_argument("duplicate renderer selection");
            value=arg.substr(11); seen=true;
        }
    }
    selected=viewer::render::selectRenderer(value,viewer::render::compiledRendererOptions());
    return selected;
}
}}
