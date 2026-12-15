#pragma once
#include "painters/rendererchoice.h"
#include <string>
#include <stdexcept>

namespace lc { namespace rhi {
enum class Api { Vulkan, Metal, Unknown };
// Only explicit RHI choices can be passed to a graphics host.
inline Api apiForRenderer(viewer::render::RendererChoice choice) {
    switch (choice) {
    case viewer::render::RendererChoice::Vulkan: return Api::Vulkan;
    case viewer::render::RendererChoice::Metal: return Api::Metal;
    case viewer::render::RendererChoice::Legacy: break;
    }
    throw std::invalid_argument("renderer has no RHI backend");
}
struct NativeDeviceAttestation {
    int backendType = -1;
    std::string registryId, registryClass;
};
struct TextureSizeLimits {
    // Device-supported interval and the configured cap applied by this host.
    int minimum = 0, maximum = 0, configuredMaximum = 0;
};
struct DeviceInfo {
    Api api = Api::Unknown;
    std::string name, deviceClass, qtVersion, shaderHash;
    TextureSizeLimits textureSize;
    NativeDeviceAttestation native;
};
}}
