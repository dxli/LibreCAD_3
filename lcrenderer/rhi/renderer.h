#pragma once
#include "painters/renderframe.h"
#include "painters/rendersnapshot.h"
#include <memory>
#include <string>
#include <stdexcept>

namespace lc { namespace rhi {
enum class Api { Vulkan, Metal, Unknown };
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
class TextureSizeLimitError : public std::invalid_argument {
public:
    static constexpr const char* code() noexcept { return "texture-size-limit"; }
    // Legacy one-argument callers assume the smallest non-suspended size is 1.
    explicit TextureSizeLimitError(int maximum) : TextureSizeLimitError(maximum, 1) {}
    TextureSizeLimitError(int maximum, int minimum)
        : std::invalid_argument(code()), maximum_(maximum), minimum_(minimum) {}
    int maximum() const noexcept { return maximum_; }
    int minimum() const noexcept { return minimum_; }
private:
    int maximum_;
    int minimum_;
};
// Private owned offscreen host. Requires a live QGuiApplication. Create, use and
// destroy on the same thread; it owns no document, widget or borrowed QRhi.
class OffscreenRenderer {
public:
    ~OffscreenRenderer();
    OffscreenRenderer(const OffscreenRenderer&) = delete;
    OffscreenRenderer& operator=(const OffscreenRenderer&) = delete;
    viewer::render::Snapshot render(const viewer::render::Frame& frame);
    DeviceInfo deviceInfo() const;
private:
    struct Impl;
    explicit OffscreenRenderer(Api api, int textureLimit);
    std::unique_ptr<Impl> impl;
    friend std::unique_ptr<OffscreenRenderer> createOffscreenRenderer(Api, int);
};
// Immutable per-instance policy, bounded by the CPU and actual device limits.
std::unique_ptr<OffscreenRenderer> createOffscreenRenderer(
    Api api, int textureLimit = viewer::render::MaxFrameDimension);
}}
