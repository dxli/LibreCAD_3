#include "glyphatlas.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
GlyphAtlas::GlyphAtlas(int side, std::size_t limit) : side_(side), limit_(limit) {
    if (side < 3 || side > 4096) throw std::invalid_argument("invalid-atlas-size");
}
GlyphHandle GlyphAtlas::append(int width, int height, std::size_t stride, const std::vector<std::uint8_t>& pixels) {
    if (width <= 0 || height <= 0 || width > side_ - 2 || height > side_ - 2 ||
        stride < std::size_t(width) || stride > pixels.size() / std::size_t(height))
        throw std::invalid_argument("invalid-glyph-bitmap");
    int x = 1, y = 1, row = 0;
    if (!pages_.empty()) {
        const auto& last = pages_.back(); x = last.x; y = last.y; row = last.row;
        if (x + width >= side_) { x = 1; y += row + 1; row = 0; }
    }
    if (pages_.empty() || y + height >= side_) {
        const auto area = std::size_t(side_) * side_;
        if (pages_.size() >= limit_ / area) throw std::invalid_argument("atlas-budget-limit");
        pages_.push_back(Page{std::vector<std::uint8_t>(area, 0)});
        x = y = 1; row = 0;
    }
    auto& page = pages_.back();
    for (int i = 0; i < height; ++i)
        std::copy_n(pixels.data() + std::size_t(i) * stride, width,
                    page.pixels.data() + std::size_t(y + i) * side_ + x);
    page.x = x + width + 1; page.y = y; page.row = std::max(row, height);
    return {owner_, generation_, pages_.size() - 1, x, y, width, height};
}
const std::vector<std::uint8_t>& GlyphAtlas::page(const GlyphHandle& h) const {
    if (h.owner.lock() != owner_ || h.generation != generation_ || h.page >= pages_.size())
        throw std::invalid_argument("stale-glyph-handle");
    return pages_[h.page].pixels;
}
void GlyphAtlas::clear() {
    if (generation_ == std::numeric_limits<std::uint64_t>::max()) throw std::overflow_error("atlas-generation-limit");
    pages_.clear(); ++generation_;
}
}}}
