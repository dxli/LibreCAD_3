#include "fontface_p.h"
#include "painters/textunicode.h"
#include <QImage>
#include <QRawFont>
#include <QString>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace lc { namespace rhi { namespace detail {
struct FontFace::Impl {
    QRawFont font, design;
    double metricScale = 1;
    viewer::render::GlyphAtlas atlas;
    std::unordered_map<std::uint32_t, Glyph> glyphs;
    const std::thread::id owner = std::this_thread::get_id();
    Impl(const QByteArray& bytes, double size, int side, std::size_t limit) : atlas(side, limit) {
        if (bytes.isEmpty() || bytes.size() > 32 * 1024 * 1024 || !std::isfinite(size) || size < 1 || size > 1024)
            throw std::invalid_argument("invalid-font-input");
        font = QRawFont(bytes, size, QFont::PreferNoHinting);
        if (!font.isValid()) throw std::invalid_argument("font-unavailable");
        const auto units=font.unitsPerEm();
        if (!std::isfinite(units) || units <= 0) throw std::invalid_argument("font-metrics-unavailable");
        design=font; design.setPixelSize(units);
        metricScale=size/units;
    }
    void checkOwner() const {
        if (owner != std::this_thread::get_id()) throw std::logic_error("font-owner-thread");
    }
    Glyph glyph(std::uint32_t index) {
        auto found = glyphs.find(index);
        if (found != glyphs.end()) return found->second;
        if (glyphs.size() >= 65536) throw std::invalid_argument("glyph-budget-limit");
        const quint32 id = index;
        QPointF advance;
        if (!design.advancesForGlyphIndexes(&id, &advance, 1, QRawFont::UseDesignMetrics))
            throw std::runtime_error("glyph-metrics-unavailable");
        const auto bounds = font.boundingRect(id);
        Glyph result{index, advance.x()*metricScale, advance.y()*metricScale,
                     design.boundingRect(id).left()*metricScale, bounds.top(), {}, false};
        if (!bounds.isEmpty()) {
            const QImage image = font.alphaMapForGlyph(id, QRawFont::PixelAntialiasing);
            if (image.isNull()) throw std::runtime_error("glyph-bitmap-unavailable");
            if (image.format() != QImage::Format_Alpha8 && image.format() != QImage::Format_Grayscale8)
                throw std::runtime_error("unsupported-glyph-bitmap");
            std::vector<std::uint8_t> pixels(image.constBits(), image.constBits() + image.sizeInBytes());
            result.bitmap = atlas.append(image.width(), image.height(), image.bytesPerLine(), pixels);
            result.hasBitmap = true;
        }
        glyphs.emplace(index, result);
        return result;
    }
};
FontFace::FontFace(const QByteArray& font, double size, int side, std::size_t limit)
    : impl_(new Impl(font, size, side, limit)) {}
FontFace::~FontFace() = default;
std::vector<Glyph> FontFace::layout(const std::string& text) {
    impl_->checkOwner();
    const auto scalars = viewer::render::decodeText(text);
    std::vector<Glyph> result; result.reserve(scalars.size());
    for (auto scalar : scalars) {
        const char32_t code = scalar;
        const auto indexes = impl_->font.glyphIndexesForString(QString::fromUcs4(&code, 1));
        if (indexes.size() != 1) throw std::runtime_error("glyph-mapping-unavailable");
        result.push_back(impl_->glyph(indexes[0])); // Glyph zero is the font's .notdef.
    }
    return result;
}
const viewer::render::GlyphAtlas& FontFace::atlas() const { impl_->checkOwner(); return impl_->atlas; }
TextLayout FontFace::layoutLines(const std::string& text, double lineHeight, std::size_t maxLines) {
    impl_->checkOwner();
    const auto scalars = viewer::render::decodeText(text);
    if (!maxLines || maxLines > 65536 ||
        std::size_t(std::count(scalars.begin(),scalars.end(),uint32_t('\n'))) >= maxLines)
        throw std::invalid_argument("text-line-limit");
    if (!std::isfinite(lineHeight) || lineHeight < 0) throw std::invalid_argument("invalid-line-height");
    TextLayout result;
    result.lineHeight = lineHeight ? lineHeight : impl_->font.ascent() + impl_->font.descent() + impl_->font.leading();
    if (!std::isfinite(result.lineHeight) || result.lineHeight <= 0)
        throw std::runtime_error("font-metrics-unavailable");
    result.lineWidths.push_back(0);
    double baseline = 0;
    for (auto scalar : scalars) {
        if (scalar == '\n') {
            result.lineWidths.push_back(0);
            baseline += result.lineHeight;
            continue;
        }
        const char32_t code = scalar;
        const auto indexes = impl_->font.glyphIndexesForString(QString::fromUcs4(&code, 1));
        if (indexes.size() != 1) throw std::runtime_error("glyph-mapping-unavailable");
        const auto glyph = impl_->glyph(indexes[0]);
        result.glyphs.push_back({glyph, result.lineWidths.back() + glyph.left, baseline + glyph.top});
        result.lineWidths.back() += glyph.advanceX;
    }
    return result;
}
void FontRegistry::add(std::string family, FontStyle style, QByteArray bytes) {
    constexpr std::size_t limit = 64u * 1024u * 1024u;
    if (family.empty() || family.size() > 256 || bytes.isEmpty() || bytes.size() > 32 * 1024 * 1024 ||
        (style != FontStyle::Regular && style != FontStyle::Bold && style != FontStyle::Italic && style != FontStyle::BoldItalic))
        throw std::invalid_argument("invalid-font-input");
    const auto key = std::make_pair(std::move(family), style);
    const auto old = fonts_.find(key);
    const auto previous = old == fonts_.end() ? 0 : std::size_t(old->second.size());
    if (std::size_t(bytes.size()) > limit - (bytes_ - previous) || (old == fonts_.end() && fonts_.size() >= 256))
        throw std::invalid_argument("font-budget-limit");
    if (revision_==std::numeric_limits<std::uint64_t>::max()) throw std::overflow_error("font-revision-limit");
    // Validate before replacing a working face.
    if (!QRawFont(bytes, 16, QFont::PreferNoHinting).isValid()) throw std::invalid_argument("font-unavailable");
    const auto size = std::size_t(bytes.size());
    fonts_[key] = std::move(bytes);
    bytes_ = bytes_ - previous + size;
    ++revision_;
}
std::vector<std::string> FontRegistry::families() const {
    std::vector<std::string> result;
    for (const auto& item : fonts_)
        if (result.empty() || result.back() != item.first.first) result.push_back(item.first.first);
    return result;
}
bool FontRegistry::contains(const std::string& family, FontStyle style) const {
    return fonts_.find({family,style}) != fonts_.end();
}
std::unique_ptr<FontFace> FontRegistry::open(const std::string& family, FontStyle style, double size,
                                             int side, std::size_t limit) const {
    const auto it = fonts_.find({family, style});
    if (it == fonts_.end()) throw std::invalid_argument("font-unavailable");
    return std::make_unique<FontFace>(it->second, size, side, limit);
}
}}}
