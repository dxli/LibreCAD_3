#pragma once
#include "painters/renderframe.h"
#include "deviceinfo.h"
#include "painters/rendersnapshot.h"
#include <cstddef>
#include <memory>
#include <stdexcept>

namespace lc { namespace rhi {
// Immutable frame snapshot; copies at construction so callers cannot mutate an
// uploaded frame through another alias. GPU resources belong to each host.
class CachedFrame {
public:
    explicit CachedFrame(const viewer::render::Frame& frame);
    const viewer::render::Frame& frame() const noexcept { return frame_; }
private:
    const viewer::render::Frame frame_;
};
struct FrameCacheStats { std::size_t uploads = 0, hits = 0; };
// Counts device-local image allocations owned by the executor and retained frames.
struct ImageCacheStats { std::size_t uploads = 0, hits = 0, evictions = 0, live = 0, peak = 0, cachedBytes = 0; };
struct OffscreenOptions {
    int textureLimit = viewer::render::MaxFrameDimension;
    std::size_t imageCacheEntries = 4096;
    std::size_t imageCacheBytes = 64u*1024u*1024u;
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
    viewer::render::Snapshot render(const std::shared_ptr<const CachedFrame>& frame);
    void clearFrameCache();
    FrameCacheStats frameCacheStats() const;
    ImageCacheStats imageCacheStats() const;
    DeviceInfo deviceInfo() const;
private:
    struct Impl;
    explicit OffscreenRenderer(Api api, OffscreenOptions options);
    std::unique_ptr<Impl> impl;
    friend std::unique_ptr<OffscreenRenderer> createOffscreenRenderer(Api, OffscreenOptions);
};
// Immutable per-instance policy, bounded by the CPU and actual device limits.
std::unique_ptr<OffscreenRenderer> createOffscreenRenderer(
    Api api, int textureLimit = viewer::render::MaxFrameDimension);
std::unique_ptr<OffscreenRenderer> createOffscreenRenderer(Api api, OffscreenOptions options);
}}
