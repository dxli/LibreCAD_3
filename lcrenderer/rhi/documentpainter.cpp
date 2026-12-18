#include "documentpainter.h"
#include "textpainter_p.h"
#include "imageasset_p.h"
#include "fontdirectory.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRawFont>

static void initFontResource() { Q_INIT_RESOURCE(lc_rhi_fonts); }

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
