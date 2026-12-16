#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lc { namespace viewer { namespace render {
// Owned top-down, tightly packed, premultiplied RGBA8 pixels.
struct ImagePixels {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};
// Shared CPU image limits for decoding, recording and frame validation.
constexpr int MaxImageDimension = 16384;
constexpr std::size_t MaxImageBytes = 64u * 1024u * 1024u;
constexpr std::size_t MaxFrameImageBytes = 256u * 1024u * 1024u;
constexpr std::size_t MaxFrameImages = 4096;
inline bool validImageSize(int width, int height, std::size_t limit = MaxImageBytes) noexcept {
    return width > 0 && height > 0 && width <= MaxImageDimension && height <= MaxImageDimension &&
           std::size_t(width) <= limit / 4 / std::size_t(height);
}
inline bool validImagePixels(const ImagePixels& image) noexcept {
    return validImageSize(image.width, image.height) &&
           image.rgba.size() == std::size_t(image.width) * std::size_t(image.height) * 4;
}
}}}
