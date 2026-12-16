#include "textpainter_p.h"
#include "documentpainter.h"
#include "imageasset_p.h"
#include "fontdirectory.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCoreApplication>
#include <QRawFont>

static void initFontResource() { Q_INIT_RESOURCE(lc_rhi_fonts); }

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
    : RecordingAdapter(std::move(images),Coordinates::Cad), fonts_(std::move(fonts)) {
    if (!fonts_ || family.empty()) throw std::invalid_argument("invalid-font-input");
    defaultFamily_ = state_.family = std::move(family);
}
void TextPainter::font_size(double size,bool device) {
    if (!std::isfinite(size) || size <= 0) throw std::invalid_argument("invalid-font-size");
    state_.size = size; state_.device = device;
}
void TextPainter::lineHeight(double height) {
    if (!std::isfinite(height) || height < 0) throw std::invalid_argument("invalid-line-height");
    state_.lineHeight=height;
}
void TextPainter::select_font_face(const char* family,const char* style) {
    if (!family || !*family || !style) throw std::invalid_argument("invalid-font-input");
    const auto selected = styleOf(style);
    state_.family = family; state_.style = selected;
}
double TextPainter::pixelSize() const { return state_.device ? state_.size : state_.size*recorder().state().transform.scale(); }
double TextPainter::layoutScale() const {
    const double size=pixelSize();
    if (!std::isfinite(size) || size <= 0) throw std::invalid_argument("invalid-font-size");
    return size/std::clamp(size,1.0,1024.0);
}
TextPainter::Face& TextPainter::face() {
    if (fontRevision_!=fonts_->revision()) {
        faces_.clear();
        fontRevision_=fonts_->revision();
    }
    const double size = pixelSize();
    if (!std::isfinite(size) || size <= 0) throw std::invalid_argument("invalid-font-size");
    const double rasterSize=std::clamp(size,1.0,1024.0);
    const auto family = fonts_->contains(state_.family,state_.style) ||
        fonts_->contains(state_.family,FontStyle::Regular) ? state_.family : defaultFamily_;
    const auto style = fonts_->contains(family,state_.style) ? state_.style : FontStyle::Regular;
    const auto key = std::make_tuple(family,style,rasterSize);
    auto it = faces_.find(key);
    if (it == faces_.end()) {
        auto font = fonts_->open(family,style,rasterSize,1024,4u*1024u*1024u);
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
    const auto layout = font.font->layoutLines(value,state_.lineHeight*pixelSize()/state_.size/layoutScale());
    const auto& t = recorder().state().transform;
    const auto scale = t.scale();
    const double layoutFactor=layoutScale();
    const auto u = t.distance({1,0}), v = t.distance({0,1});
    const auto color = recorder().state().rgba;
    for (const auto& g : layout.glyphs) if (g.glyph.hasBitmap) {
        const auto& h = g.glyph.bitmap;
        drawImage(glyphImage(font,g.glyph,color),
            {baseline.x+(u.x*g.x+v.x*g.y)*layoutFactor/scale,baseline.y+(u.y*g.x+v.y*g.y)*layoutFactor/scale},
            {u.x*h.width*layoutFactor/scale,u.y*h.width*layoutFactor/scale},
            {v.x*h.height*layoutFactor/scale,v.y*h.height*layoutFactor/scale});
    }
    // Advance the current point in user coordinates, keeping the path intact.
    const auto user = input(t.inversePoint(baseline));
    const auto lines = layout.lineWidths.size();
    move_to(user.x+layout.lineWidths.back()*layoutFactor/scale,user.y-(lines-1)*layout.lineHeight*layoutFactor/scale);
}
viewer::TextExtends TextPainter::text_extends(const char* value) {
    if (!value) throw std::invalid_argument("invalid-text");
    const auto layout = face().font->layoutLines(value,state_.lineHeight*pixelSize()/state_.size/layoutScale());
    const double scale = recorder().state().transform.scale()/layoutScale();
    double left=std::numeric_limits<double>::infinity(), top=left, bottom=-left;
    for (const auto& g : layout.glyphs) if (g.glyph.hasBitmap) {
        left=std::min(left,g.x); top=std::min(top,g.y);
        bottom=std::max(bottom,g.y+g.glyph.bitmap.height);
    }
    viewer::TextExtends result{};
    if (std::isfinite(left)) {
        result.x_bearing=left/scale; result.y_bearing=top/scale;
        result.height=(bottom-top)/scale;
    }
    // CAD alignment uses the advance, including spaces, as the legacy painter does.
    result.width=*std::max_element(layout.lineWidths.begin(),layout.lineWidths.end())/scale;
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
void TextPainter::addFontsFromPath(const std::vector<std::string>& paths) {
    // Publish a new registry only after all usable files have been read.
    auto next = std::make_shared<FontRegistry>(*fonts_);
    for (const auto& path : paths) {
        if (path.empty()) continue;
        const QDir dir(QString::fromStdString(path));
        for (const auto& name : dir.entryList({"*.otf","*.ttf"},QDir::Files,QDir::Name)) {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 32*1024*1024) continue;
            const auto bytes=file.readAll();
            const QRawFont font(bytes,16,QFont::PreferNoHinting);
            if (!font.isValid() || font.familyName().isEmpty()) continue;
            const bool bold=font.weight() >= QFont::DemiBold, italic=font.style() != QFont::StyleNormal;
            const auto style=bold ? (italic ? FontStyle::BoldItalic : FontStyle::Bold) :
                                    (italic ? FontStyle::Italic : FontStyle::Regular);
            const auto family=font.familyName().toStdString();
            next->add(family,style,bytes);
            // CAD styles may use the file name as their font identifier.
            const auto nameKey=QFileInfo(name).completeBaseName().toStdString();
            if (nameKey!=family && !next->contains(nameKey,style)) next->add(nameKey,style,bytes);
        }
    }
    fonts_=std::move(next); faces_.clear();
}
}}}

namespace lc { namespace rhi {
namespace {
std::string documentFontDirectory() {
    const auto configured=viewer::configuredFontDirectory();
    if (!QCoreApplication::instance()) return configured;
    return detail::documentFontDirectory(configured,viewer::defaultFontDirectory(),QCoreApplication::applicationDirPath(),
        QString::fromUtf8(LC_RHI_BUILD_BIN),QString::fromUtf8(LC_RHI_INSTALLED_FONTS));
}
}
}}
namespace lc { namespace rhi { namespace detail {
std::string documentFontDirectory(const std::string& configured, const std::string& sourceDefault,
                                  const QString& executableDirectory, const QString& buildDirectory,
                                  const QString& installedRelative) {
    const QDir executable(executableDirectory);
    if (configured!=sourceDefault || executable.absolutePath()==QDir(buildDirectory).absolutePath()) return configured;
    // Bundles copy share/librecad into Contents/Resources/librecad.
    const QStringList candidates={executable.filePath("../Resources/librecad/fonts"),
        executable.filePath(installedRelative)};
    for (const auto& path : candidates)
        if (QFileInfo::exists(QDir(path).filePath("ABeeZee-Regular.otf"))) return QDir(path).absolutePath().toStdString();
    // Never read the original checkout from a relocated installation.
    return {};
}
}}}
namespace lc { namespace rhi {
std::unique_ptr<viewer::render::RecordingAdapter> createDocumentPainter(std::function<std::string()> imageDirectory) {
    static const bool initialized = [] { initFontResource(); return true; }();
    (void)initialized;
    QFile font(":/librecad/rhi/ABeeZee-Regular.otf");
    if (!font.open(QIODevice::ReadOnly)) throw std::runtime_error("default-font-unavailable");
    const auto bytes=font.readAll();
    const QRawFont face(bytes,16,QFont::PreferNoHinting);
    if (!face.isValid() || face.familyName().isEmpty()) throw std::runtime_error("default-font-unavailable");
    auto fonts=std::make_shared<detail::FontRegistry>();
    fonts->add("ABeeZee-Regular",detail::FontStyle::Regular,bytes);
    if (face.familyName()!="ABeeZee-Regular")
        fonts->add(face.familyName().toStdString(),detail::FontStyle::Regular,bytes);
    auto painter=std::make_unique<detail::TextPainter>(fonts,"ABeeZee-Regular",[imageDirectory=std::move(imageDirectory)](const std::string& path)
        -> std::shared_ptr<const viewer::render::ImagePixels> {
        const QString name=QString::fromStdString(path);
        const QDir base(imageDirectory ? QString::fromStdString(imageDirectory()) : QString());
        QFile file(QDir::isAbsolutePath(name) ? name : base.filePath(name));
        if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 32*1024*1024) return {};
        try { return std::make_shared<const viewer::render::ImagePixels>(detail::decodeImage(file.readAll())); }
        catch (const std::invalid_argument&) { return {}; }
    });
    painter->addFontsFromPath({documentFontDirectory()});
    return painter;
}
}}
