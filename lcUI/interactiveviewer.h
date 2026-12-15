#pragma once

#include "lcadviewer.h"
#include "lcui_api.h"
#include <drawables/grid.h>
#include <drawables/lccursor.h>
#include <drawables/tempentities.h>
#include <drawables/dragpoints.h>
#include <managers/snapmanagerimpl.h>
#include <cad/storage/undomanagerimpl.h>
#include <functional>
#include <vector>

namespace lc { namespace ui {
// Shared interaction bindings for model and paper surfaces. A canvas may be
// retained by scripts after the view changes documents or is destroyed.
class LC_UI_API InteractiveViewer : public LCADViewer {
public:
    explicit InteractiveViewer(QWidget* parent);
    ~InteractiveViewer() override;
    viewer::manager::SnapManagerImpl_SPtr snapManager() const { return snap_; }
    std::shared_ptr<viewer::drawable::Cursor> cursor() const { return cursor_; }
    viewer::drawable::TempEntities_SPtr tempEntities() const { return temporary_; }
    viewer::manager::DragManager_SPtr dragManager() const { return drag_; }
    storage::UndoManagerImpl_SPtr undoManager() const { return undo_; }
protected:
    void bindDocument(std::shared_ptr<storage::Document> document, meta::Block_CSPtr viewport=nullptr);
    template<class T, void (T::*Draw)(const viewer::event::DrawEvent&) const>
    void bindBackground(std::shared_ptr<T> background) {
        auto canvas=documentCanvas();
        if (!canvas) return;
        canvas->background().connect<T,Draw>(background.get());
        backgrounds_.push_back([canvas,background] { canvas->background().disconnect<T,Draw>(background.get()); });
    }
    std::shared_ptr<viewer::drawable::Grid> grid_;
private:
    void unbindDocument();
    std::vector<std::function<void()>> backgrounds_;
    std::shared_ptr<storage::Document> bound_;
    std::shared_ptr<viewer::drawable::Cursor> cursor_;
    viewer::manager::SnapManagerImpl_SPtr snap_;
    viewer::drawable::TempEntities_SPtr temporary_;
    viewer::manager::DragManager_SPtr drag_;
    viewer::drawable::DragPoints_SPtr points_;
    storage::UndoManagerImpl_SPtr undo_;
};
}}
