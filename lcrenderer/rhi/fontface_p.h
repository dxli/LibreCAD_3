#pragma once
#include "painters/glyphatlas.h"
#include <QByteArray>
#include <memory>
#include <string>
#include <vector>
#include <map>
#include <utility>

namespace lc { namespace rhi { namespace detail {
struct Glyph {
    std::uint32_t index;
    double advanceX, advanceY, left, top;
    viewer::render::GlyphHandle bitmap;
    bool hasBitmap;
};
struct PositionedGlyph { Glyph glyph; double x, y; };
struct TextLayout {
    std::vector<PositionedGlyph> glyphs;
    std::vector<double> lineWidths;
    double lineHeight = 0;
};
// Owner-thread font snapshot. Simple scalar mapping; shaping and fallback
// require a separate policy. The atlas owns copied grayscale glyph pixels.
class FontFace {
public:
    FontFace(const QByteArray& font, double pixelSize, int pageSide, std::size_t atlasBytes);
    ~FontFace();
    std::vector<Glyph> layout(const std::string& utf8);
    // Baselines advance downward; newline starts a new line. No shaping is implied.
    TextLayout layoutLines(const std::string& utf8, double lineHeight = 0,
                           std::size_t maxLines = 65536);
    const viewer::render::GlyphAtlas& atlas() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
enum class FontStyle { Regular, Bold, Italic, BoldItalic };
// Explicit font sources only. Existing face snapshots survive replacement.
class FontRegistry {
public:
    void add(std::string family, FontStyle style, QByteArray bytes);
    std::vector<std::string> families() const;
    bool contains(const std::string& family, FontStyle style) const;
    std::uint64_t revision() const noexcept { return revision_; }
    std::unique_ptr<FontFace> open(const std::string& family, FontStyle style, double size,
                                   int pageSide, std::size_t atlasBytes) const;
private:
    std::map<std::pair<std::string, FontStyle>, QByteArray> fonts_;
    std::size_t bytes_ = 0;
    std::uint64_t revision_ = 0;
};
}}}
