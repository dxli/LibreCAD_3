#pragma once
#include "api.h"
#include <string>

namespace lc { namespace rhi {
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
