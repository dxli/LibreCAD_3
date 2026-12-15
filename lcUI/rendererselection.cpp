#include "rendererselection.h"
#include <stdexcept>

namespace lc { namespace ui {
namespace {
viewer::render::RendererSelection& selection() {
    static viewer::render::RendererSelection value(viewer::render::compiledRendererOptions());
    return value;
}
}
RendererChoice rendererChoice() noexcept { return selection().use(); }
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
    return selection().select(value);
}
}}
