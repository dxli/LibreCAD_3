#include "textpainter_p.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
namespace {
FontStyle styleOf(const std::string& style) {
    if (style == "REGULAR" || style.empty()) return FontStyle::Regular;
    if (style == "BOLD") return FontStyle::Bold;
    if (style == "ITALIC") return FontStyle::Italic;
    if (style == "BOLD_ITALIC") return FontStyle::BoldItalic;
    throw std::invalid_argument("invalid-font-style");
}
}
TextPainter::TextPainter(std::shared_ptr<const FontRegistry> fonts, std::string family, ImageResolver images)
    : RecordingAdapter(std::move(images)), fonts_(std::move(fonts)) {
    if (!fonts_ || family.empty()) throw std::invalid_argument("invalid-font-input");
    state_.family = std::move(family);
}
void TextPainter::font_size(double size,bool device) {
    if (!std::isfinite(size) || size <= 0) throw std::invalid_argument("invalid-font-size");
    state_.size = size; state_.device = device;
}
void TextPainter::select_font_face(const char* family,const char* style) {
    if (!family || !*family || !style) throw std::invalid_argument("invalid-font-input");
    const auto selected = styleOf(style);
    state_.family = family; state_.style = selected;
}
double TextPainter::pixelSize() const { return state_.device ? state_.size : state_.size*recorder().state().transform.scale(); }
TextPainter::Face& TextPainter::face() {
    const double size = pixelSize();
    if (!std::isfinite(size) || size < 1 || size > 1024) throw std::invalid_argument("invalid-font-size");
    const auto key = std::make_tuple(state_.family,state_.style,size);
    auto it = faces_.find(key);
    if (it == faces_.end()) {
        auto font = fonts_->open(state_.family,state_.style,size,1024,4u*1024u*1024u);
        if (faces_.size() >= 16) faces_.clear();
        it = faces_.emplace(key,Face{std::move(font),{},0}).first;
    }
    return it->second;
}
std::shared_ptr<const viewer::render::ImagePixels> TextPainter::glyphImage(Face& face,const Glyph& glyph,
        const std::array<double,4>& color) {
    const auto key = std::make_pair(glyph.index,color);
    auto found = face.images.find(key);
    if (found != face.images.end()) return found->second;
    const auto& h = glyph.bitmap;
    const auto& page = face.font->atlas().page(h);
    const int side = face.font->atlas().side();
    const auto bytes = std::size_t(h.width)*h.height*4;
    if (bytes > 16u*1024u*1024u-face.bytes || face.images.size() >= 4096)
        throw std::invalid_argument("glyph-image-budget-limit");
    auto image = std::make_shared<viewer::render::ImagePixels>();
    image->width=h.width; image->height=h.height;
    image->rgba.resize(std::size_t(h.width)*h.height*4);
    for (int y=0;y<h.height;++y) for (int x=0;x<h.width;++x) {
        const double alpha = color[3]*page[std::size_t(h.y+y)*side+h.x+x]/255.;
        const auto i = (std::size_t(y)*h.width+x)*4;
        for (int c=0;c<3;++c) image->rgba[i+c]=std::uint8_t(std::lround(color[c]*alpha*255));
        image->rgba[i+3]=std::uint8_t(std::lround(alpha*255));
    }
    face.images.emplace(key,image); face.bytes += bytes;
    return image;
}
void TextPainter::text(const char* value) {
    if (!value) throw std::invalid_argument("invalid-text");
    viewer::render::Point baseline;
    if (!recorder().currentPoint(baseline)) throw std::invalid_argument("missing-current-point");
    auto& font = face();
    const auto layout = font.font->layoutLines(value);
    const auto& t = recorder().state().transform;
    const auto scale = t.scale();
    const auto u = t.distance({1,0}), v = t.distance({0,1});
    const auto color = recorder().state().rgba;
    for (const auto& g : layout.glyphs) if (g.glyph.hasBitmap) {
        const auto& h = g.glyph.bitmap;
        drawImage(glyphImage(font,g.glyph,color),
            {baseline.x+(u.x*g.x+v.x*g.y)/scale,baseline.y+(u.y*g.x+v.y*g.y)/scale},
            {u.x*h.width/scale,u.y*h.width/scale},{v.x*h.height/scale,v.y*h.height/scale});
    }
    // Advance the current point in user coordinates, keeping the path intact.
    const auto user = t.inversePoint(baseline);
    const auto lines = layout.lineWidths.size();
    move_to(user.x+layout.lineWidths.back()/scale,user.y+(lines-1)*layout.lineHeight/scale);
}
viewer::TextExtends TextPainter::text_extends(const char* value) {
    if (!value) throw std::invalid_argument("invalid-text");
    const auto layout = face().font->layoutLines(value);
    const double scale = recorder().state().transform.scale();
    double left=std::numeric_limits<double>::infinity(), top=left, right=-left, bottom=-left;
    for (const auto& g : layout.glyphs) if (g.glyph.hasBitmap) {
        left=std::min(left,g.x); top=std::min(top,g.y);
        right=std::max(right,g.x+g.glyph.bitmap.width); bottom=std::max(bottom,g.y+g.glyph.bitmap.height);
    }
    viewer::TextExtends result{};
    if (std::isfinite(left)) {
        result.x_bearing=left/scale; result.y_bearing=top/scale;
        result.width=(right-left)/scale; result.height=(bottom-top)/scale;
    }
    result.x_advance=layout.lineWidths.back()/scale;
    result.y_advance=(layout.lineWidths.size()-1)*layout.lineHeight/scale;
    return result;
}
void TextPainter::save() {
    stack_.push_back(state_);
    try { RecordingAdapter::save(); } catch (...) { stack_.pop_back(); throw; }
}
void TextPainter::restore() {
    if (stack_.empty()) throw std::invalid_argument("state-underflow");
    RecordingAdapter::restore(); state_=std::move(stack_.back()); stack_.pop_back();
}
std::vector<std::string> TextPainter::getFontList() const { return fonts_->families(); }
}}}
