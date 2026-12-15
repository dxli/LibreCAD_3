#include "interactiveviewer.h"

using namespace lc::ui;
using namespace lc::viewer;

InteractiveViewer::InteractiveViewer(QWidget* parent) : LCADViewer(parent),
    grid_(std::make_shared<drawable::Grid>(20, Color(0x40,0x48,0x40), Color(0x80,0x90,0x80))),
    cursor_(std::make_shared<drawable::Cursor>(40,nullptr,Color(0xff,0,0),Color(0,0xff,0))) {}

InteractiveViewer::~InteractiveViewer() { unbindDocument(); }

void InteractiveViewer::unbindDocument() {
    for (auto& disconnect : backgrounds_) disconnect();
    backgrounds_.clear();
    if (auto canvas=documentCanvas()) {
        if (cursor_) canvas->foreground().disconnect<drawable::Cursor,&drawable::Cursor::onDraw>(cursor_.get());
        if (temporary_) canvas->foreground().disconnect<drawable::TempEntities,&drawable::TempEntities::onDraw>(temporary_.get());
        if (points_) canvas->foreground().disconnect<drawable::DragPoints,&drawable::DragPoints::onDraw>(points_.get());
    }
    if (bound_ && undo_) bound_->commitProcessEvent().disconnect<storage::UndoManagerImpl,&storage::UndoManagerImpl::on_CommitProcessEvent>(undo_.get());
    if (snap_) snap_->snapPointEvents().disconnect<drawable::Cursor,&drawable::Cursor::onSnapPointEvent>(cursor_.get());
    if (temporary_) temporary_->requestUpdateEvent().disconnect<LCADViewer,&LCADViewer::updateHelper>(this);
    if (drag_) drag_->dragPointsEvent().disconnect<drawable::DragPoints,&drawable::DragPoints::setPoints>(points_.get());
    setSnapManager(nullptr); setDragManager(nullptr);
    bound_.reset(); snap_.reset(); temporary_.reset(); drag_.reset(); points_.reset(); undo_.reset();
}

void InteractiveViewer::bindDocument(std::shared_ptr<storage::Document> document, meta::Block_CSPtr viewport) {
    unbindDocument();
    LCADViewer::setDocument(document,viewport);
    if (!document) return;
    bound_=document;
    auto canvas=documentCanvas();
    cursor_=std::make_shared<drawable::Cursor>(40,canvas,Color(0xff,0,0),Color(0,0xff,0));
    snap_=std::make_shared<manager::SnapManagerImpl>(canvas,grid_,25.);
    setSnapManager(snap_);
    canvas->foreground().connect<drawable::Cursor,&drawable::Cursor::onDraw>(cursor_.get());
    snap_->snapPointEvents().connect<drawable::Cursor,&drawable::Cursor::onSnapPointEvent>(cursor_.get());
    temporary_=std::make_shared<drawable::TempEntities>(canvas);
    canvas->foreground().connect<drawable::TempEntities,&drawable::TempEntities::onDraw>(temporary_.get());
    temporary_->requestUpdateEvent().connect<LCADViewer,&LCADViewer::updateHelper>(this);
    drag_=std::make_shared<manager::DragManager>(canvas,cursor_,temporary_,10);
    setDragManager(drag_);
    points_=std::make_shared<drawable::DragPoints>();
    drag_->dragPointsEvent().connect<drawable::DragPoints,&drawable::DragPoints::setPoints>(points_.get());
    canvas->foreground().connect<drawable::DragPoints,&drawable::DragPoints::onDraw>(points_.get());
    undo_=std::make_shared<storage::UndoManagerImpl>(10);
    document->commitProcessEvent().connect<storage::UndoManagerImpl,&storage::UndoManagerImpl::on_CommitProcessEvent>(undo_.get());
}
