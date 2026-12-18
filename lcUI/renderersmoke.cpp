#include "renderersmoke.h"
#include "lcadviewer.h"
#include "lcadmodelviewer.h"
#include "lcadpaperviewer.h"
#include "rendererselection.h"
#include <painters/moduleinventory.h>
#ifdef LC_WITH_RHI_RENDERER
#include "buildidentity.h"
#endif
#include <cad/storage/documentimpl.h>
#include <cad/storage/storagemanagerimpl.h>
#include <cad/primitive/line.h>
#include <cad/primitive/circle.h>
#include <cad/primitive/arc.h>
#include <cad/primitive/text.h>
#include <cad/primitive/image.h>
#include <cad/primitive/hatch.h>
#include <cad/primitive/lwpolyline.h>
#include <cad/primitive/dimlinear.h>
#include <cad/operations/entitybuilder.h>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QTimer>
#include <QTemporaryDir>
#include <QApplication>
#include <QWindow>
#ifdef LC_WITH_LEGACY_RENDERER
#include <QOpenGLContext>
#endif
#include <stdexcept>

namespace lc { namespace ui {
#ifdef LC_WITH_RHI_RENDERER
namespace {
QString smokeOption(const QStringList& args,const QString& prefix) {
    QString value;
    bool found=false;
    for (const auto& arg : args) if (arg.startsWith(prefix)) {
        if (found) throw std::invalid_argument("duplicate smoke option");
        found=true;
        value=arg.mid(prefix.size());
    }
    if (value.isEmpty()) throw std::invalid_argument("missing smoke option");
    return value;
}
}
#endif
int runLegacyRendererSmoke(const QStringList& args) {
#if !defined(LC_WITH_LEGACY_RENDERER) || !defined(LC_WITH_RHI_RENDERER)
    Q_UNUSED(args);
    throw std::runtime_error("Legacy compatibility smoke requires both renderers");
#else
    const auto variant=smokeOption(args,"--legacy-case="), report=smokeOption(args,"--renderer-report=");
    QJsonObject observations;
    if (variant=="limit") {
        // Exercise the same selection boundary with legacy support unavailable.
        bool rejected=false;
        auto options=viewer::render::compiledRendererOptions();
        options.legacy=false;
        try { viewer::render::selectRenderer("legacy-opengl",options); }
        catch (const std::invalid_argument&) { rejected=true; }
        if (!rejected) throw std::runtime_error("Unavailable legacy renderer was accepted");
        observations={{"diagnostic","legacy-backend-unavailable"},{"accepted-output-count",0}};
    } else {
        if (variant!="ordinary" && variant!="empty") throw std::invalid_argument("unknown legacy case");
        if (rendererChoice()!=RendererChoice::Legacy) throw std::runtime_error("Legacy renderer was not selected");
        auto storage=std::make_shared<storage::StorageManagerImpl>();
        auto document=std::make_shared<storage::DocumentImpl>(storage);
        if (!document->entityContainer().asVector().empty())
            throw std::runtime_error("Legacy fixture document was not empty");
        if (variant=="ordinary") {
            auto builder=std::make_shared<operation::EntityBuilder>(document);
            builder->appendEntity(std::make_shared<entity::Line>(geo::Coordinate(-20,-10),
                geo::Coordinate(20,10),document->layerByName("0")));
            builder->execute();
        }
        LCADViewer viewer;
        viewer.setDocument(document);
        viewer.resize(320,240);
        QEventLoop loop;
        QTimer timeout; timeout.setSingleShot(true);
        bool submitted=false;
        QObject::connect(&viewer,&LCADViewer::rendererFrameSubmitted,&loop,[&] { submitted=true; loop.quit(); });
        QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);
        viewer.show(); timeout.start(10000);
        if (!submitted) loop.exec();
        auto* context=viewer.context();
        if (!submitted || !context || !context->isValid() || !viewer.windowHandle() || !viewer.windowHandle()->isExposed())
            throw std::runtime_error("Legacy surface did not submit an exposed frame");
        const auto image=viewer.captureRendererFrame().convertToFormat(QImage::Format_RGBA8888);
        if (image.isNull()) throw std::runtime_error("Legacy framebuffer capture failed");
        if (variant=="ordinary") {
            int bright=0;
            for (int y=0;y<image.height();++y) for (int x=0;x<image.width();++x) {
                const auto color=image.pixelColor(x,y);
                bright += color.red()>160 && color.green()>160 && color.blue()>160;
            }
            if (bright<20) {
                // Preserve the actual framebuffer for source-CI diagnosis.
                image.save(report + ".png", "PNG");
                throw std::runtime_error("Legacy framebuffer has no fixture geometry (" + std::to_string(bright) + " pixels)");
            }
        }
        observations={{"actual-backend",rendererName(rendererChoice())}};
        if (variant=="ordinary") {
            observations.insert("fallback-used",false);
            observations.insert("submitted-exposed-frame",submitted && viewer.isVisible());
        }
    }
    QJsonObject data{{"schema",1},{"kind","legacy-compatibility"},{"case",variant},
        {"observations",observations},{"build",rhi::buildIdentity()}};
    QFile file(report);
    const auto json=QJsonDocument(data).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(json)!=json.size() || !file.flush())
        throw std::runtime_error("Legacy compatibility report write failed");
    return 0;
#endif
}

int runRendererWidgetSmoke(const QStringList& args) {
#ifndef LC_WITH_RHI_RENDERER
    Q_UNUSED(args);
    throw std::runtime_error("RHI renderer is not compiled");
#else
    if (rendererChoice() == RendererChoice::Legacy)
        throw std::invalid_argument("widget smoke requires an explicit RHI renderer");
    const auto report=smokeOption(args,"--renderer-report="), output=smokeOption(args,"--render-output=");
    QTemporaryDir assets;
    QImage asset(5,5,QImage::Format_RGBA8888);
    asset.fill(QColor(235,235,235));
    if (!assets.isValid() || !asset.save(assets.filePath("smoke.png"),"PNG"))
        throw std::runtime_error("widget fixture image write failed");
    auto storage=std::make_shared<storage::StorageManagerImpl>();
    auto document=std::make_shared<storage::DocumentImpl>(storage);
    const auto layer=document->layerByName("0");
    auto builder=std::make_shared<operation::EntityBuilder>(document);
    builder->appendEntity(std::make_shared<entity::Line>(geo::Coordinate(-20,-10),geo::Coordinate(20,10),layer));
    builder->appendEntity(std::make_shared<entity::Circle>(geo::Coordinate(0,4),3,layer));
    builder->appendEntity(std::make_shared<entity::Arc>(geo::Coordinate(8,1),3,0,1.5,true,layer));
    builder->appendEntity(std::make_shared<entity::Text>(geo::Coordinate(-18,12),"LibreCAD",5,0,"STANDARD",
        TextConst::DrawingDirection::None,TextConst::HAlign::HALeft,TextConst::VAlign::VABaseline,layer));
    builder->appendEntity(std::make_shared<entity::Image>("smoke.png",geo::Coordinate(12,10),
        geo::Coordinate(1,0),geo::Coordinate(0,1),5,5,50,50,0,layer));
    std::vector<entity::LWVertex2D> vertices{{geo::Coordinate(-18,-12)},{geo::Coordinate(-10,-12)},
        {geo::Coordinate(-10,-7)},{geo::Coordinate(-18,-7)}};
    auto boundary=std::make_shared<entity::LWPolyline>(vertices,0,0,0,true,geo::Coordinate(0,0,1),layer);
    auto hatch=std::make_shared<entity::Hatch>(layer);
    geo::Region region; region.addLoop(geo::Loop({boundary}));
    hatch->setRegion(region); hatch->setPatternName("SOLID"); hatch->setSolid(1);
    // Hatch is appended after the other fixture entities.
    builder->appendEntity(std::make_shared<entity::DimLinear>(geo::Coordinate(-5,-14),geo::Coordinate(4,-9),
        TextConst::AttachmentPoint::Middle_center,0,1,TextConst::LineSpacingStyle::Exact,"",
        geo::Coordinate(-5,-12),geo::Coordinate(12,-12),0,0,layer));
    builder->appendEntity(hatch);
    builder->execute();
    // Exercise shared documents and retained interaction objects without creating
    // a graphics surface. Script references can outlive both viewers.
    {
        auto model=std::make_unique<LCADModelViewer>(nullptr,0);
        auto paper=std::make_unique<LCADPaperViewer>(nullptr,1);
        model->setDocument(document); paper->setDocument(document);
        auto canvas=model->documentCanvas(), paperCanvas=paper->documentCanvas();
        auto snap=model->snapManager();
        auto temporary=model->tempEntities();
        auto undo=model->undoManager();
        auto line=std::make_shared<entity::Line>(geo::Coordinate(1,2),geo::Coordinate(3,4),layer);
        temporary->addEntity(line);
        if (document->entityContainer().entityByID(line->id()))
            throw std::runtime_error("preview modified the document");
        temporary->removeEntity(line); // Cancel the preview.
        auto edit=std::make_shared<operation::EntityBuilder>(document);
        edit->appendEntity(line); edit->execute();
        if (!undo->canUndo() || !document->entityContainer().entityByID(line->id()))
            throw std::runtime_error("viewer edit was not recorded");
        undo->undo();
        if (document->entityContainer().entityByID(line->id()) || !undo->canRedo())
            throw std::runtime_error("viewer undo failed");
        undo->redo();
        if (!document->entityContainer().entityByID(line->id()))
            throw std::runtime_error("viewer redo failed");
        undo->undo();
        model->setDocument(nullptr); paper.reset(); model.reset();
        if (!canvas || !paperCanvas || !canvas->background().empty() || !canvas->foreground().empty() ||
            !canvas->selectionChanged().empty() || !paperCanvas->background().empty() ||
            !paperCanvas->foreground().empty() || !paperCanvas->selectionChanged().empty() ||
            !snap->snapPointEvents().empty() || !temporary->requestUpdateEvent().empty())
            throw std::runtime_error("retained viewer callbacks were not disconnected");
    }
    LCADViewer viewer;
    viewer.setImageDirectory(assets.path().toStdString()); viewer.setDocument(document);
    viewer.resize(320,240); // Layout size is established after document attachment.
    QEventLoop loop;
    QTimer timeout; timeout.setSingleShot(true);
    bool submitted=false, failed=false, recreated=false, retryRequested=false;
    QObject::connect(&viewer,&LCADViewer::rendererSurfaceRecreated,&loop,[&] { recreated=true; });
    QObject::connect(&viewer,&LCADViewer::rendererFrameSubmitted,&loop,[&] {
        if (!retryRequested || recreated) { submitted=true; loop.quit(); }
    });
    QObject::connect(&viewer,&LCADViewer::rendererFailed,&loop,[&] { failed=true; loop.quit(); });
    QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);
    viewer.show(); timeout.start(10000);
    if (!submitted && !failed) loop.exec();
    if (!submitted || failed) throw std::runtime_error("widget frame submission failed or timed out");
    // Exercise the same device recreation used by the retry button.
    submitted=false;
    retryRequested=true;
    viewer.retryRenderer();
    if (!submitted && !failed) loop.exec();
    if (!submitted || failed || !recreated) throw std::runtime_error("widget surface recreation failed or timed out");
    const QImage image=viewer.captureRendererFrame().convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull()) throw std::runtime_error("widget capture failed");
    const auto background=image.pixelColor(0,0);
    std::size_t different=0, bright=0;
    // Regions are in logical pixels and scale with the target's DPR.
    const auto countRegion=[&](QRect logical) {
        int count=0;
        const double sx=double(image.width())/320, sy=double(image.height())/240;
        for (int y=int(logical.top()*sy);y<int((logical.bottom()+1)*sy);++y)
            for (int x=int(logical.left()*sx);x<int((logical.right()+1)*sx);++x) {
                const auto c=image.pixelColor(x,y);
                if (c.red()>160 && c.green()>160 && c.blue()>160) ++count;
            }
        return count;
    };
    QJsonObject regions;
    for (const auto& item : {std::make_pair("text",QRect(20,15,180,50)),
                             std::make_pair("image",QRect(235,25,45,50)),
                             std::make_pair("arc",QRect(210,95,25,32)),
                             std::make_pair("hatch",QRect(30,180,65,48))}) {
        const int count=countRegion(item.second);
        if (count < 20) throw std::runtime_error(std::string("missing widget fixture: ")+item.first);
        regions.insert(item.first,count);
    }
    for (int y=0;y<image.height();++y) for (int x=0;x<image.width();++x)
        if (image.pixelColor(x,y) != background) {
            ++different;
            const auto c=image.pixelColor(x,y);
            if (c.red()>160 && c.green()>160 && c.blue()>160) ++bright;
        }
    if (different < 20 || bright < 20) throw std::runtime_error("widget capture has no document geometry");
    if (!image.save(output,"PNG")) throw std::runtime_error("widget image write failed");
    QJsonObject data{{"schema",1},{"kind","widget-smoke"},{"renderer",rendererName(rendererChoice())},
        {"qpa",QGuiApplication::platformName()},{"exposed",bool(viewer.windowHandle() && viewer.windowHandle()->isExposed())},
        {"submitted",submitted},{"recreated",recreated},
        {"width",image.width()},{"height",image.height()},{"nonBackgroundPixels",qint64(different)},
        {"geometryPixels",qint64(bright)},{"regions",regions},{"device",viewer.rendererDiagnostics()},
        {"build",rhi::buildIdentity()}};
    QFile file(report);
    const auto json=QJsonDocument(data).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.flush())
        throw std::runtime_error("widget report write failed");
#ifdef _WIN32
    if (!writeRendererModuleInventory()) throw std::runtime_error("Could not record loaded renderer modules");
#endif
    return 0;
#endif
}
}}
