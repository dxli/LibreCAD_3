#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace lc { namespace viewer { namespace render {
// CPU grayscale pages. Handles are valid only for this atlas and generation.
struct GlyphHandle {
    std::weak_ptr<const int> owner;
    std::uint64_t generation;
    std::size_t page;
    int x, y, width, height;
};
class GlyphAtlas {
public:
    GlyphAtlas(int side, std::size_t byteLimit);
    GlyphAtlas(const GlyphAtlas&) = delete;
    GlyphAtlas& operator=(const GlyphAtlas&) = delete;
    GlyphHandle append(int width, int height, std::size_t stride, const std::vector<std::uint8_t>& pixels);
    const std::vector<std::uint8_t>& page(const GlyphHandle& handle) const;
    int side() const noexcept { return side_; }
    void clear();
private:
    struct Page { std::vector<std::uint8_t> pixels; int x = 1, y = 1, row = 0; };
    int side_;
    std::size_t limit_;
    std::uint64_t generation_ = 1;
    std::shared_ptr<const int> owner_ = std::make_shared<const int>(0);
    std::vector<Page> pages_;
};
}}}
