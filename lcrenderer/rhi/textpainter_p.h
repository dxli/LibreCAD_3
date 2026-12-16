#pragma once
#include "fontface_p.h"
#include "painters/recordingadapter.h"
#include <map>
#include <tuple>
#include <QString>

namespace lc { namespace rhi { namespace detail {
std::string documentFontDirectory(const std::string& configured, const std::string& sourceDefault,
                                  const QString& executableDirectory, const QString& buildDirectory,
                                  const QString& installedRelative);
// Explicit font sources, owner-thread layout and retained glyph images.
class TextPainter final : public viewer::render::RecordingAdapter {
public:
    TextPainter(std::shared_ptr<const FontRegistry> fonts, std::string defaultFamily,
                ImageResolver images = {});
    void font_size(double size, bool device) override;
    // Optional line spacing in the same units as the selected font size.
    void lineHeight(double height);
    void select_font_face(const char* family, const char* style) override;
    void text(const char* value) override;
    viewer::TextExtends text_extends(const char* value) override;
    void save() override;
    void restore() override;
    std::vector<std::string> getFontList() const override;
    void addFontsFromPath(const std::vector<std::string>& paths) override;
private:
    struct State { std::string family; FontStyle style = FontStyle::Regular; double size = 1, lineHeight = 0; bool device = false; };
    struct Face {
        std::unique_ptr<FontFace> font;
        std::map<std::pair<std::uint32_t,std::array<double,4>>,std::shared_ptr<const viewer::render::ImagePixels>> images;
        std::size_t bytes = 0;
    };
    Face& face();
    double pixelSize() const;
    double layoutScale() const;
    std::shared_ptr<const viewer::render::ImagePixels> glyphImage(Face& face, const Glyph& glyph,
                                                                 const std::array<double,4>& color);
    std::shared_ptr<const FontRegistry> fonts_;
    std::string defaultFamily_;
    State state_;
    std::vector<State> stack_;
    std::map<std::tuple<std::string,FontStyle,double>,Face> faces_;
    std::uint64_t fontRevision_ = 0;
};
}}}
