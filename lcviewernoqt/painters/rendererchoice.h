#pragma once
#include <stdexcept>
#include <string>

namespace lc { namespace viewer { namespace render {
enum class RendererChoice { Legacy, Vulkan, Metal };
struct RendererOptions {
    bool legacy, rhi;
    RendererChoice nativeRhi;
};
inline const char* rendererName(RendererChoice choice) noexcept {
    switch (choice) {
    case RendererChoice::Legacy: return "legacy-opengl";
    case RendererChoice::Vulkan: return "vulkan";
    case RendererChoice::Metal: return "metal";
    }
    return "unknown";
}
inline RendererChoice selectRenderer(const std::string& name, RendererOptions options) {
    if (name == "auto") {
        if (options.legacy) return RendererChoice::Legacy;
        if (options.rhi) return options.nativeRhi;
    } else if (name == "legacy-opengl") {
        if (options.legacy) return RendererChoice::Legacy;
    } else if (name == "vulkan" || name == "metal") {
        const auto choice=name == "vulkan" ? RendererChoice::Vulkan : RendererChoice::Metal;
        if (options.rhi && choice == options.nativeRhi) return choice;
    }
    throw std::invalid_argument("unsupported renderer: " + name);
}
// Resolve once before constructing surfaces. Repeating the same selection is safe.
class RendererSelection {
public:
    explicit RendererSelection(RendererOptions options) : options_(options), choice_(selectRenderer("auto",options)) {}
    RendererChoice use() noexcept { locked_=true; return choice_; }
    RendererChoice select(const std::string& name) {
        const auto next=selectRenderer(name,options_);
        if (locked_ && next!=choice_) throw std::logic_error("renderer selection is already fixed");
        choice_=next; locked_=true;
        return choice_;
    }
private:
    RendererOptions options_;
    RendererChoice choice_;
    bool locked_=false;
};
// Compile-time host capabilities; no graphics headers or device creation.
static inline RendererOptions compiledRendererOptions() {
    return {
#ifdef LC_WITH_LEGACY_RENDERER
        true,
#else
        false,
#endif
#ifdef LC_WITH_RHI_RENDERER
        true,
#else
        false,
#endif
#ifdef __APPLE__
        RendererChoice::Metal
#else
        RendererChoice::Vulkan
#endif
    };
}
}}}
