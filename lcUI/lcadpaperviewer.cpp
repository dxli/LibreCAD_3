#include "lcadpaperviewer.h"

using namespace lc;
using namespace lc::ui;
using namespace lc::viewer;

#define PAPER_WIDTH 300
#define PAPER_HEIGHT -200

LCADPaperViewer::LCADPaperViewer(QWidget* parent,int id = 0):InteractiveViewer(parent),_id(id) {
    _gradientBackground = std::make_shared<drawable::PaperBackground>(PAPER_WIDTH, PAPER_HEIGHT);
    connect(this, SIGNAL(mouseMoveEvent()), this, SLOT(onMouseMoveEvent()));
}

void LCADPaperViewer::setDocument(std::shared_ptr<lc::storage::Document> document, meta::Block_CSPtr viewport) {
    bindDocument(document,viewport);
    _viewport=viewport;
    bindBackground<drawable::PaperBackground,&drawable::PaperBackground::draw>(_gradientBackground);
}

void LCADPaperViewer::onMouseMoveEvent() {
    emit setActive(_id);
};
