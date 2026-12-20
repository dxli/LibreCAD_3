#pragma once

#include <memory>
#include <QImage>
#include <QJsonObject>
#include <QWidget>
#include "lcui_api.h"
class QOpenGLContext;
#include "rendererselection.h"
namespace lc { namespace viewer { namespace render { class RecordingAdapter; } } }
namespace lc { namespace ui { class RhiSurface; } }

#include "cad/storage/document.h"
#include "cad/storage/entitycontainer.h"
#include "drawitems/lcvdrawitem.h"

#include "events/mousemoveevent.h"

#include <cad/events/addentityevent.h>
#include <cad/events/removeentityevent.h>

#include <events/drawevent.h>
#include <events/mousereleaseevent.h>
#include <events/selecteditemsevent.h>

#include <managers/dragmanager.h>
#include <managers/hookmanager.h>

#include "documentcanvas.h"

#include "painters/createpainter.h"


namespace lc {
namespace ui {
struct MouseEvent {
    enum Modifier {
        NoModifer = 0,
        SHIFT = 1,
        META = 2,
        CTRL = 4,
        ALT = 8,
        UNICODE_ACCEL = 16
    };

    enum Button {
        NoButton = 0,
        LeftButton = 1,
        RightButton = 2,
        MidButton = 4
    };

    enum Type {
        move = 1,
        scroll = 2,
        click = 3,
        release = 4,
        drag = 5
    };


    Type eventType;
    unsigned int buttons;
    unsigned int modifiers;
    int mouseX;
    int mouseY;
    int scale;
};

// Retained documents/previews may outlive the Qt view. Disconnect their Nano
// subscriptions automatically instead of leaving callbacks to deleted widgets.
class LC_UI_API LCADViewer : public QWidget, public Nano::Observer
{
    Q_OBJECT

public:
    LCADViewer(QWidget* parent = 0);

    ~LCADViewer();

    virtual void setDocument(std::shared_ptr<lc::storage::Document> document, meta::Block_CSPtr viewport=nullptr);
    void setImageDirectory(const std::string& directory);

    void setSnapManager(std::shared_ptr<lc::viewer::manager::SnapManager> snapmanager);

    void setDragManager(lc::viewer::manager::DragManager_SPtr dragManager);

    std::shared_ptr<lc::viewer::DocumentCanvas> documentCanvas() const;

    void autoScale() const {
        if (_docCanvas != nullptr && _documentPainter != nullptr) {
            _docCanvas->autoScale(*_documentPainter);
        }
    }

    void setOperationActive(bool operationActiveIn);

    bool operationActive() const;

    const std::shared_ptr<lc::viewer::DocumentCanvas>& docCanvas() const;

    void updateHelper();
    QOpenGLContext* context() const; // legacy surface diagnostic
    QImage captureRendererFrame(); // Explicit smoke capture; never creates a legacy surface.
    QJsonObject rendererDiagnostics() const;
    void retryRenderer(); // Recreate the RHI surface without changing the document.

    void setContextMenuManagerId(int contextMenuManagerId);

protected:
    void paintGL();

    void mousePressEvent(QMouseEvent* event) override;

    void mouseMoveEvent(QMouseEvent* event) override;

    void mouseReleaseEvent(QMouseEvent* event) override;

    void wheelEvent(QWheelEvent* event) override;

    void keyPressEvent(QKeyEvent* event) override;

    void keyReleaseEvent(QKeyEvent* event) override;

    void resizeGL(int w, int h);

    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

signals:
    void rendererFrameSubmitted();
    void rendererSurfaceRecreated();
    void rendererFailed();
    void mouseMoveEvent();

    void mousePressEvent();

    void mouseReleaseEvent();

    void selectionChangeEvent();

    void keyPressEvent(int);

    void drawEvent(const lc::viewer::event::DrawEvent&);

    void selectedItemsEvent(const lc::viewer::event::SelectedItemsEvent&);

private:
    class LegacySurface;
    RhiSurface* createRhiSurface();
    QWidget* _surface = nullptr; // QWidget owns the surface
    LegacySurface* _legacySurface = nullptr;
    QWidget* _rendererError = nullptr;
    bool _fitOnFirstFrame = false;
    bool _surfaceRecreationPending = false;
    void showRendererError(const QString& message);
    void clearRendererError();
    void positionRendererError();
    void updateSurface();
    bool makeSurfaceCurrent();
    void doneSurfaceCurrent();
    void _selectionChanged();

    bool dragHandler(lc::ui::HookEvent&);
    bool selectHandler(lc::ui::HookEvent&);
    bool panHandler(lc::ui::HookEvent&);

    void initializeGL();

    void createPainters(unsigned int width, unsigned int height);

    void deletePainters();

    void updateBackground();

    void updateDocument();

    void on_commitProcessEvent(const lc::event::CommitProcessEvent& event);

    /* for panning */
    bool _altKeyActive;
    // For selection
    bool _ctrlKeyActive;
    std::shared_ptr<lc::viewer::DocumentCanvas> _docCanvas;
    bool _mouseScrollKeyActive;

    bool _operationActive;

    double _scale;
    double _zoomMin;
    double _zoomMax;

    // When set to true, the line width on screen will scale with the zoom factor
    bool _scaleLineWidth;

    QPoint startSelectPos;

    // Entity container that track's all entities within the document
    std::shared_ptr<lc::storage::Document> _document;
    std::shared_ptr<lc::viewer::manager::SnapManager> _snapManager;
    lc::viewer::manager::DragManager_SPtr _dragManager;
    lc::ui::HookManager _hookManager;

    std::unique_ptr<lc::viewer::LcPainter> _documentPainter;
    lc::viewer::render::RecordingAdapter* _rhiPainter = nullptr; // borrowed from _documentPainter
    std::string _imageDirectory;

    int _contextMenuManagerId = -1;
};
}
}
