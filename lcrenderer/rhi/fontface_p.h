#pragma once
#include "painters/glyphatlas.h"
#include <QByteArray>
#include <memory>
#include <string>
#include <vector>

namespace lc { namespace rhi { namespace detail {
struct Glyph {
    std::uint32_t index;
    double advanceX, advanceY, left, top;
    viewer::render::GlyphHandle bitmap;
    bool hasBitmap;
};
// Owner-thread font snapshot. Simple scalar mapping; shaping and fallback
// require a separate policy. The atlas owns copied grayscale glyph pixels.
class FontFace {
public:
    FontFace(const QByteArray& font, double pixelSize, int pageSide, std::size_t atlasBytes);
    ~FontFace();
    std::vector<Glyph> layout(const std::string& utf8);
    const viewer::render::GlyphAtlas& atlas() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}}}
