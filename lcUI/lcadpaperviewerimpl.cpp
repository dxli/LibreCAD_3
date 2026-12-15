#include "lcadpaperviewerimpl.h"
#include <cad/storage/storagemanagerimpl.h>

using namespace lc::ui;

#include <QVBoxLayout>
#include <QSplitter>

using namespace lc::ui;

LCADPaperViewerImpl::LCADPaperViewerImpl(QWidget* parent):_document(nullptr),_parent(parent) {
    _storageManager = std::make_shared<lc::storage::StorageManagerImpl>();

};

void LCADPaperViewerImpl::setImageDirectory(const std::string& directory) {
    _imageDirectory=directory;
    for (auto* viewer : _viewers) viewer->setImageDirectory(directory);
}

void LCADPaperViewerImpl::setDocument(std::shared_ptr<lc::storage::Document> document) {
    for (auto* viewer : _viewers) delete viewer;
    _viewers.clear();
    _activeView = 0;
    _document = document;
}

LCADPaperViewer* LCADPaperViewerImpl::getViewer() {
    auto viewer = new LCADPaperViewer(_parent,_viewers.size());
    viewer->setImageDirectory(_imageDirectory);
    _viewers.push_back(viewer);
    connect(viewer, SIGNAL(setActive(int)), this, SLOT(setActive(int)));
    //connect(viewer, SIGNAL(customContextMenuRequested(const QPoint&)), this->parent(), SLOT(ctxMenu(const QPoint&)));
    return viewer;
}

void LCADPaperViewerImpl::setActive(int v) {
    _viewers[_activeView]->setFocused(false);
    _activeView=v;
    _viewers[_activeView]->setFocused(true);
    emit setActiveView(_viewers[v],false);
};
