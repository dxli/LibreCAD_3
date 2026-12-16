#include "lcadviewer.h"
#ifdef LC_WITH_LEGACY_RENDERER
#include "glewsupport.h"
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QOpenGLDebugLogger>
#include <QSurfaceFormat>
#endif
#include <QtGui>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QTimer>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#ifdef LC_WITH_RHI_RENDERER
#include <QRhiWidget>
#include <rhi/qrhi.h>
#include "widgetrenderer.h"
#include "buildidentity.h"
#include "documentpainter.h"
#endif
#include <cad/logger/logger.h>
#include "widgets/guiAPI/menu.h"
#include "managers/contextmenumanager.h"

using namespace lc;
using namespace lc::ui;

#ifdef LC_WITH_RHI_RENDERER
namespace {
rhi::Api rhiApi(RendererChoice choice) {
    switch (choice) {
    case RendererChoice::Vulkan: return rhi::Api::Vulkan;
    case RendererChoice::Metal: return rhi::Api::Metal;
    case RendererChoice::Legacy: break;
    }
    throw std::logic_error("Legacy renderer has no RHI API");
}
}
#endif

// The surface owns the GL context; the viewer owns input and document state.
#ifdef LC_WITH_LEGACY_RENDERER
class LCADViewer::LegacySurface final : public QOpenGLWidget {
public:
    explicit LegacySurface(LCADViewer* owner) : QOpenGLWidget(owner), owner_(owner) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        QSurfaceFormat format;
        format.setVersion(3,2); format.setProfile(QSurfaceFormat::CoreProfile);
        format.setOption(QSurfaceFormat::DebugContext); setFormat(format);
        connect(this,&QOpenGLWidget::frameSwapped,owner,&LCADViewer::rendererFrameSubmitted);
    }
    bool acquire() {
        if (!context() || !context()->isValid()) return false;
        makeCurrent(); return QOpenGLContext::currentContext() == context();
    }
protected:
    void initializeGL() override { owner_->initializeGL(); }
    void resizeGL(int w,int h) override { owner_->resizeGL(w,h); }
    void paintGL() override { owner_->paintGL(); }
private:
    LCADViewer* owner_;
};
#endif

#ifdef LC_WITH_RHI_RENDERER
class LCADViewer::RhiSurface final : public QRhiWidget {
public:
    explicit RhiSurface(LCADViewer* owner) : QRhiWidget(owner), owner_(owner),
        renderer_(rhiApi(rendererChoice())) {
        setApi(rendererChoice() == RendererChoice::Metal ? Api::Metal : Api::Vulkan);
        setAttribute(Qt::WA_TransparentForMouseEvents); setFocusPolicy(Qt::NoFocus);
        connect(this,&QRhiWidget::frameSubmitted,owner,[this] {
            if (rendered_ && !failed_) emit owner_->rendererFrameSubmitted();
        });
        connect(this,&QRhiWidget::renderFailed,this,[this] {
            fail(tr("Renderer initialization failed"));
        });
    }
    ~RhiSurface() override = default;
    rhi::DeviceInfo deviceInfo() const { return renderer_.deviceInfo(); }
protected:
    void initialize(QRhiCommandBuffer*) override {
        // The target or its pass descriptor may have changed on resize.
        renderer_.release();
        failed_=false;
        rendered_=false;
        if (owner_->_docCanvas) owner_->_docCanvas->setPainter(nullptr);
        if (owner_->_docCanvas && owner_->_documentPainter)
            owner_->resizeGL(owner_->width(),owner_->height());
    }
    void releaseResources() override {
        renderer_.release(); failed_=false; rendered_=false;
        if (owner_->_docCanvas) owner_->_docCanvas->setPainter(nullptr);
    }
    void render(QRhiCommandBuffer* commands) override {
        rendered_=false;
        if (failed_ || !owner_->_docCanvas || !owner_->_documentPainter || !renderTarget()) return;
        try {
            owner_->paintGL();
            renderer_.render(renderTarget(),commands,owner_->_rhiPainter->prepareFrame(devicePixelRatioF()));
            owner_->_docCanvas->setPainter(owner_->_documentPainter.get());
            rendered_=true;
            owner_->clearRendererError();
        } catch (const std::exception& e) {
            fail(QString::fromUtf8(e.what()));
        }
    }
private:
    void fail(const QString& message) {
        if (failed_) return;
        failed_=true;
        if (owner_->_docCanvas) owner_->_docCanvas->setPainter(nullptr);
        LOG_ERROR << "RHI rendering failed: " << message.toStdString() << std::endl;
        owner_->showRendererError(message);
        emit owner_->rendererFailed();
    }
    LCADViewer* owner_;
    rhi::WidgetRenderer renderer_;
    bool failed_=false;
    bool rendered_=false;
};
#endif

void LCADViewer::positionRendererError() {
    if (_rendererError)
        _rendererError->move(std::max(0,(width()-_rendererError->width())/2),
                             std::max(0,(height()-_rendererError->height())/2));
}
void LCADViewer::retryRenderer() {
#ifdef LC_WITH_RHI_RENDERER
    if (rendererChoice()==RendererChoice::Legacy || _surfaceRecreationPending) return;
    _surfaceRecreationPending=true;
    // Recreate Qt's device as well as the executor after a terminal failure.
    // Defer destruction until the current render callback has returned.
    QTimer::singleShot(0,this,[this] {
        auto* old=_surface;
        _surface=nullptr;
        delete old;
        _surface=new RhiSurface(this);
        _surface->setGeometry(rect());
        _surface->show();
        _surface->update();
        _surfaceRecreationPending=false;
        emit rendererSurfaceRecreated();
    });
#endif
}
void LCADViewer::showRendererError(const QString& message) {
#ifdef LC_WITH_RHI_RENDERER
    if (!_rendererError) {
        _rendererError=new QWidget(this);
        _rendererError->setAutoFillBackground(true);
        auto* layout=new QVBoxLayout(_rendererError);
        auto* label=new QLabel(_rendererError);
        label->setWordWrap(true);
        label->setObjectName("rendererErrorMessage");
        layout->addWidget(label);
        auto* retry=new QPushButton(tr("Retry rendering"),_rendererError);
        layout->addWidget(retry);
        connect(retry,&QPushButton::clicked,this,&LCADViewer::retryRenderer);
    }
    _rendererError->findChild<QLabel*>("rendererErrorMessage")->setText(
        tr("Rendering failed. Your drawing remains open.\n%1").arg(message));
    _rendererError->adjustSize();
    positionRendererError();
    _rendererError->show();
    _rendererError->raise();
#else
    Q_UNUSED(message);
#endif
}
void LCADViewer::clearRendererError() {
    if (_rendererError) _rendererError->hide();
}
void LCADViewer::updateSurface() { if (_surface) _surface->update(); }
void LCADViewer::setImageDirectory(const std::string& directory) {
    if (_imageDirectory == directory) return;
    _imageDirectory=directory;
#ifdef LC_WITH_RHI_RENDERER
    if (_rhiPainter) _rhiPainter->clearImageCache();
#endif
    updateSurface();
}
QOpenGLContext* LCADViewer::context() const {
#ifdef LC_WITH_LEGACY_RENDERER
    return _legacySurface ? _legacySurface->context() : nullptr;
#else
    return nullptr;
#endif
}
QImage LCADViewer::captureRendererFrame() {
#ifdef LC_WITH_LEGACY_RENDERER
    if (rendererChoice() == RendererChoice::Legacy && _legacySurface)
        return _legacySurface->grabFramebuffer();
#endif
#ifdef LC_WITH_RHI_RENDERER
    if (rendererChoice() != RendererChoice::Legacy) {
        auto* surface = static_cast<RhiSurface*>(_surface);
        surface->setGeometry(rect());
        resizeGL(width(),height());
        const auto image=surface->grabFramebuffer();
        if (_rhiPainter && !image.isNull()) {
            using namespace viewer::render;
            if (image.width()>MaxFrameDimension || image.height()>MaxFrameDimension ||
                    std::uint64_t(image.width())*image.height()>MaxFramePixels)
                throw std::invalid_argument("readback-dimension-limit");
            const auto rgba=image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            Snapshot snapshot;
            snapshot.width=rgba.width(); snapshot.height=rgba.height(); snapshot.targetReady=true;
            const auto row=std::size_t(snapshot.width)*4;
            snapshot.rgba.resize(row*snapshot.height);
            for (int y=0;y<snapshot.height;++y)
                std::copy_n(rgba.constScanLine(y),row,snapshot.rgba.data()+std::size_t(y)*row);
            _rhiPainter->acceptSnapshot(std::move(snapshot));
        }
        return image;
    }
#endif
    return {};
}
QJsonObject LCADViewer::rendererDiagnostics() const {
#ifdef LC_WITH_RHI_RENDERER
    if (rendererChoice() != RendererChoice::Legacy) {
        const auto info=static_cast<RhiSurface*>(_surface)->deviceInfo();
        return rhi::deviceIdentity(info);
    }
#endif
    return {};
}
bool LCADViewer::makeSurfaceCurrent() {
#ifdef LC_WITH_LEGACY_RENDERER
    return _legacySurface && _legacySurface->acquire();
#else
    return false;
#endif
}
void LCADViewer::doneSurfaceCurrent() {
#ifdef LC_WITH_LEGACY_RENDERER
    if (_legacySurface) _legacySurface->doneCurrent();
#endif
}
void LCADViewer::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (_surface) _surface->setGeometry(rect());
    positionRendererError();
}

LCADViewer::LCADViewer(QWidget *parent) :
    QWidget(parent),
    _docCanvas(nullptr),
    _mouseScrollKeyActive(false),
    _operationActive(false),
    _scale(1.0),
    _zoomMin(0.05),
    _zoomMax(20.0),
    _scaleLineWidth(false)
{
    setMouseTracking(true);
    this->_altKeyActive = false;
    this->_ctrlKeyActive = false;
    setCursor(Qt::BlankCursor);

    setFocusPolicy(Qt::StrongFocus);
#ifdef LC_WITH_LEGACY_RENDERER
    if (rendererChoice() == RendererChoice::Legacy) _surface = _legacySurface = new LegacySurface(this);
#endif
#ifdef LC_WITH_RHI_RENDERER
    if (rendererChoice() != RendererChoice::Legacy) _surface = new RhiSurface(this);
#endif
    _surface->setGeometry(rect());

    // This list work in reverse lower loads first
    _hookManager.append("select", [&](lc::ui::HookEvent& e)->bool{return selectHandler(e);});
    _hookManager.append("drag", [&](lc::ui::HookEvent& e)->bool{return dragHandler(e);});
    _hookManager.append("pan", [&](lc::ui::HookEvent& e)->bool{return panHandler(e);});
    // Inside lambdas to can capture context
    //   bind would be better here but not sure
}

#ifdef LC_WITH_LEGACY_RENDERER
static void messageLogged(const QOpenGLDebugMessage &msg)
{
    QString error;
    error += " (";

    // Format based on source
#define CASE(c) case QOpenGLDebugMessage::c: error += #c; break
    switch (msg.source())
    {
        CASE(APISource);
        CASE(WindowSystemSource);
        CASE(ShaderCompilerSource);
        CASE(ThirdPartySource);
        CASE(ApplicationSource);
        CASE(OtherSource);
        CASE(InvalidSource);
        // AnySource/AnyType/AnySeverity are Qt's filter sentinels and
        // Invalid* cannot arrive on a real message; nothing to name.
        default: break;
    }
#undef CASE

    error += " : ";

    // Format based on type
#define CASE(c) case QOpenGLDebugMessage::c: error += #c; break
    switch (msg.type())
    {
        CASE(ErrorType);
        CASE(DeprecatedBehaviorType);
        CASE(UndefinedBehaviorType);
        CASE(PortabilityType);
        CASE(PerformanceType);
        CASE(OtherType);
        CASE(MarkerType);
        CASE(GroupPushType);
        CASE(GroupPopType);
        // AnySource/AnyType/AnySeverity are Qt's filter sentinels and
        // Invalid* cannot arrive on a real message; nothing to name.
        default: break;
    }
#undef CASE

    error += ")";

    switch (msg.severity())
    {
    case QOpenGLDebugMessage::NotificationSeverity:
        LOG_DEBUG << error.toStdString() << std::endl;
        break;
    case QOpenGLDebugMessage::HighSeverity:
        LOG_ERROR << error.toStdString() << std::endl;
        break;
    case QOpenGLDebugMessage::MediumSeverity:
        LOG_WARNING << error.toStdString() << std::endl;
        break;
    case QOpenGLDebugMessage::LowSeverity:
        LOG_INFO << error.toStdString() << std::endl;
        break;
    default:
        // AnySeverity is a filter sentinel and InvalidSeverity cannot arrive on
        // a real message; log them at debug rather than dropping them silently.
        LOG_DEBUG << error.toStdString() << std::endl;
        break;
    }
}
#endif

LCADViewer::~LCADViewer()
{
    const bool current = makeSurfaceCurrent();
    if (_docCanvas)
        _docCanvas->selectionChanged().disconnect<LCADViewer, &LCADViewer::_selectionChanged>(this);
    deletePainters();
    if (current) doneSurfaceCurrent();
    if (_document)
        _document->commitProcessEvent().disconnect<LCADViewer, &LCADViewer::on_commitProcessEvent>(this);
}

void LCADViewer::initializeGL()
{
#ifdef LC_WITH_LEGACY_RENDERER
    makeSurfaceCurrent();
    QOpenGLContext* glContext = QOpenGLContext::currentContext();
    if (glContext == nullptr) {
        LOG_ERROR << "LCADViewer initialized without a current OpenGL context" << std::endl;
        return;
    }

    QOpenGLDebugLogger* logger = new QOpenGLDebugLogger(this);
    if (logger->initialize()) {
        connect(logger, &QOpenGLDebugLogger::messageLogged, this, &messageLogged);
        logger->startLogging();
    }
    else {
        LOG_WARNING << "OpenGL debug logger could not be initialized" << std::endl;
    }


    int width = size().width();
    int height = size().height();

    std::string glewError;
    if (!initialiseGlew(glewError)) {
        LOG_ERROR << glewError << std::endl;
        return;
    }

    deletePainters();
    createPainters(width, height);
    _documentPainter->create_resources();
    if (_docCanvas != nullptr) {
        _docCanvas->autoScale(*_documentPainter);
    }
#endif
}


void LCADViewer::setDocument(std::shared_ptr<lc::storage::Document> document, meta::Block_CSPtr viewport)
{
    if (_document)
        _document->commitProcessEvent().disconnect<LCADViewer, &LCADViewer::on_commitProcessEvent>(this);
    if (_docCanvas)
        _docCanvas->selectionChanged().disconnect<LCADViewer, &LCADViewer::_selectionChanged>(this);
    const bool hasValidContext = makeSurfaceCurrent();
    deletePainters();

    _docCanvas.reset();
    _document = std::move(document);
    _fitOnFirstFrame = bool(_document);
    if (!_document) {
        clearRendererError();
        if (hasValidContext) doneSurfaceCurrent();
        updateSurface();
        return;
    }

    _docCanvas = std::make_shared<lc::viewer::DocumentCanvas>(_document, nullptr, viewport);

    _document->commitProcessEvent().connect<LCADViewer, &LCADViewer::on_commitProcessEvent>(this);
    _docCanvas->selectionChanged().connect<LCADViewer, &LCADViewer::_selectionChanged>(this);

    if (rendererChoice() != RendererChoice::Legacy) {
#ifdef LC_WITH_RHI_RENDERER
        createPainters(size().width(),size().height());
        _docCanvas->autoScale(*_documentPainter);
        updateSurface();
#endif
    } else if (hasValidContext) {
        createPainters(size().width(), size().height());
        _documentPainter->create_resources();
        doneSurfaceCurrent();
    }
}

void LCADViewer::setSnapManager(std::shared_ptr<lc::viewer::manager::SnapManager> snapmanager) {
    _snapManager = std::move(snapmanager);
}

void LCADViewer::setDragManager(lc::viewer::manager::DragManager_SPtr dragManager) {
    _dragManager = std::move(dragManager);
}

void LCADViewer::updateHelper() {
    updateSurface();
}

void LCADViewer::on_commitProcessEvent(const lc::event::CommitProcessEvent& event) {
    updateDocument();
    updateSurface();
}

void LCADViewer::_selectionChanged() {
    if (_dragManager) _dragManager->onSelectionChanged();
    emit selectionChangeEvent();
}

/**
  * Handle key pressing and release to add additional states to this view
  *
  */
void LCADViewer::keyPressEvent(QKeyEvent* event) {
    QWidget::keyPressEvent(event);

    switch (event->key()) {
    case Qt::Key_Shift:
        // When shift key is released we switch back to rubber band
        //     setDragMode(QGraphicsView::ScrollHandDrag);
        break;

    case Qt::Key_Alt:
        //
        _altKeyActive = true;
        break;

    case Qt::Key_Control:
        _ctrlKeyActive = true;
        break;

    case Qt::Key_Return:
        //Change focus to command line
        break;

    default:
        emit keyPressEvent(event->key());
        break;
    }
}

void LCADViewer::keyReleaseEvent(QKeyEvent* event) {
    QWidget::keyReleaseEvent(event);

    switch (event->key()) {
    case Qt::Key_Shift:
        // When shift key is released we switch back to rubber band
        //       setDragMode(QGraphicsView::RubberBandDrag);
        break;

    case Qt::Key_Alt:
        //
        _altKeyActive = false;
        break;

    case Qt::Key_Control:
        _ctrlKeyActive = false;
        break;
    }
}

void LCADViewer::resizeGL(int width, int height)
{
    if (_docCanvas == nullptr || _documentPainter == nullptr) {
        return;
    }

    _docCanvas->newDeviceSize(width,height);
    _documentPainter->new_device_size(width,height);
    updateBackground();
    updateDocument();
}

void LCADViewer::wheelEvent(QWheelEvent *event) {
    // Make 10% for 15deg turn, enable slow zoom for mouse with more precision
    // May be use accumulation if very sensitive
    QPoint numDegrees = event->angleDelta()/8;
    double zoom;

    if(numDegrees.isNull()) return;
    zoom = 1.+(double)numDegrees.y()/150.;

    if (_docCanvas && _documentPainter) {
        // pos() is deprecated; position() is QPointF, and zoom() takes
        // integral device coordinates, so round back to a QPoint.
        const QPoint wheelPos = event->position().toPoint();
        _docCanvas->zoom(*_documentPainter, zoom, true, wheelPos.x(), wheelPos.y());
    }

    updateBackground();
    updateDocument();
    updateSurface();
}

bool LCADViewer::dragHandler(lc::ui::HookEvent& e) {
    //It shouldn't happen during operation
    // And should be strong check
    // Drag
    // Left click check if clicked in any drag point
    // After that only move
    // And finally release leaves hook
    if(_operationActive || !_dragManager)return false;
    if(e.eventType=="pressMouseEvent") {
        if (e.mouseEvent->buttons() != Qt::LeftButton)return false;
        _dragManager->onMousePress();
        if(_dragManager->entityDragged())
            e.grab();// Grab we are dragging now no interference
    } else if(e.eventType=="moveMouseEvent") {
        _dragManager->onMouseMove();
    } else if(e.eventType=="releaseMouseEvent") {
        bool grabbed=_dragManager->entityDragged();
        _dragManager->onMouseRelease();
        if(grabbed) { //If we have grabbed
            e.free();
            return true;
        }
    }
    return false;
};

// Select should always be at last
bool LCADViewer::selectHandler(lc::ui::HookEvent& e) {
    /**
    * Select works this way
    * if we click and release mouse, no move point mode
    * else area mode
    */
    // We need to add stronger check if some handler come after it
    if(e.eventType=="pressMouseEvent") {
        if (e.mouseEvent->buttons() != Qt::LeftButton)return false;
        startSelectPos = e.mouseEvent->pos();// Save it
        e.grab();// Grab we are selecting now no interference
    } else if(e.eventType=="moveMouseEvent") {
        if (!startSelectPos.isNull()) {
            bool occopies = startSelectPos.x() < e.mouseEvent->pos().x();
            _docCanvas->makeSelectionDevice(
                *_documentPainter,
                std::min(startSelectPos.x(), e.mouseEvent->pos().x()), std::min(startSelectPos.y(), e.mouseEvent->pos().y()),
                std::abs(startSelectPos.x() - e.mouseEvent->pos().x()),
                std::abs(startSelectPos.y() - e.mouseEvent->pos().y()), occopies);

            updateDocument();
        }
    } else if(e.eventType=="releaseMouseEvent") {
        if (startSelectPos.isNull())return false;
        if(startSelectPos==e.mouseEvent->pos()) { //Point select
            double x = startSelectPos.x();
            double y = startSelectPos.y();
            _documentPainter->device_to_user(&x, &y);
            docCanvas()->selectPoint(x, y);
        } else { //Rectangular select
            _docCanvas->closeSelection();
            _docCanvas->removeSelectionArea();
        }
        updateDocument();
        startSelectPos=QPoint();
        e.free();
        return true;
    }
    return false;
};

bool LCADViewer::panHandler(lc::ui::HookEvent& e) {
    /**
    * Pan, work with middle mouse only
    * Check click, move and release
    */
    if(e.eventType=="pressMouseEvent") {
        if (e.mouseEvent->buttons() != Qt::MiddleButton)return false;
        startSelectPos = e.mouseEvent->pos();// Save it
        _mouseScrollKeyActive = true;
        e.grab();// Grab we are selecting now no interference
    } else if(e.eventType=="moveMouseEvent") {
        if (startSelectPos.isNull())return false;// No info about it
        if (_altKeyActive || _mouseScrollKeyActive) {
            if (!startSelectPos.isNull()) {
                auto translateX = e.mouseEvent->pos().x()-startSelectPos.x();
                auto translateY = e.mouseEvent->pos().y()-startSelectPos.y();
                startSelectPos = e.mouseEvent->pos();
                if (_docCanvas && _documentPainter) _docCanvas->pan(*_documentPainter, translateX, translateY);

                updateBackground();
                updateDocument();
            }
        }
    } else if(e.eventType=="releaseMouseEvent") {
        if (startSelectPos.isNull())return false;// No info about it
        startSelectPos=QPoint();
        e.free();
        _mouseScrollKeyActive = false;
        return true;
    }
    return false;
};

void LCADViewer::mouseMoveEvent(QMouseEvent *event) {
    QWidget::mouseMoveEvent(event);
    if (!_docCanvas || !_documentPainter) return;
    if (_snapManager) _snapManager->setDeviceLocation(event->pos().x(), event->pos().y());
    _hookManager.onMouseEvent("move", event);
    emit mouseMoveEvent();
    updateSurface();
}

void LCADViewer::mousePressEvent(QMouseEvent *event)
{
    QWidget::mousePressEvent(event);
    if (!_docCanvas || !_documentPainter) return;
    _hookManager.onMouseEvent("press", event);
    if (event->buttons() != Qt::RightButton) {
        emit mousePressEvent();
    }
}


void LCADViewer::mouseReleaseEvent(QMouseEvent *event) {
    if (!_docCanvas || !_documentPainter) return;
    _hookManager.onMouseEvent("release", event);
    emit mouseReleaseEvent();
    updateSurface();
}

std::shared_ptr<lc::viewer::DocumentCanvas> LCADViewer::documentCanvas() const {
    return _docCanvas;
}

void LCADViewer::setOperationActive(bool operationActiveIn) {
    _operationActive = operationActiveIn;

    if(!operationActiveIn && documentCanvas()) {
        documentCanvas()->removeSelection();
    }
}

bool LCADViewer::operationActive() const {
    return _operationActive;
}

void LCADViewer::paintGL()
{
    if (_docCanvas == nullptr || _documentPainter == nullptr) {
        return;
    }

    // Layout can resize a hidden view after the document is attached. Fit once
    // against the first real surface size; later resizes preserve the view.
    if (_fitOnFirstFrame && width() > 0 && height() > 0) {
        _docCanvas->autoScale(*_documentPainter);
        _fitOnFirstFrame=false;
    }

    _docCanvas->render(*_documentPainter, lc::viewer::VIEWER_BACKGROUND);
    _docCanvas->render(*_documentPainter, lc::viewer::VIEWER_DOCUMENT);
    _docCanvas->render(*_documentPainter, lc::viewer::VIEWER_FOREGROUND);
}

void LCADViewer::createPainters(unsigned int width, unsigned int height) {
#ifdef LC_WITH_RHI_RENDERER
    if (rendererChoice() != RendererChoice::Legacy) {
        auto painter = rhi::createDocumentPainter([this] { return _imageDirectory; });
        _rhiPainter = painter.get();
        _documentPainter = std::move(painter);
        _documentPainter->new_device_size(width,height);
        if (_docCanvas) _docCanvas->newDeviceSize(width,height);
        return;
    }
#endif
#ifdef LC_WITH_LEGACY_RENDERER
    _documentPainter.reset(lc::viewer::createOpenGLPainter(nullptr, width, height));

    if(_docCanvas != nullptr)
        _docCanvas->setPainter(_documentPainter.get());
#endif
}

void LCADViewer::deletePainters()
{
    if (_docCanvas) _docCanvas->setPainter(nullptr);
    _rhiPainter = nullptr;
    _documentPainter.reset();
}

void LCADViewer::updateBackground()
{
}

void LCADViewer::updateDocument()
{
}

const std::shared_ptr<lc::viewer::DocumentCanvas>& LCADViewer::docCanvas() const {
    return _docCanvas;
}

void LCADViewer::setContextMenuManagerId(int contextMenuManagerId) {
    _contextMenuManagerId = contextMenuManagerId;
}

void LCADViewer::contextMenuEvent(QContextMenuEvent* event) {
    auto* manager=ContextMenuManager::GetContextMenuManager(_contextMenuManagerId);
    if (!manager || !documentCanvas()) return;
    lc::ui::api::Menu menu("ContextMenu", this);
    manager->generateMenu(&menu, documentCanvas()->selectedEntities().asVector());
    menu.exec(event->globalPos());
}
