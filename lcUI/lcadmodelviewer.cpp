#include "lcadmodelviewer.h"

using namespace lc::ui;
using namespace lc::viewer;

LCADModelViewer::LCADModelViewer(QWidget* parent,int id = 0):InteractiveViewer(parent),_id(id) {
    _gradientBackground = std::make_shared<drawable::GradientBackground>(lc::Color(0x07, 0x15, 0x11), lc::Color(0x06, 0x35, 0x06));
    connect(this, SIGNAL(mouseMoveEvent()), this, SLOT(onMouseMoveEvent()));
}

void LCADModelViewer::setDocument(std::shared_ptr<lc::storage::Document> document, meta::Block_CSPtr viewport) {
    bindDocument(document,viewport);
    bindBackground<drawable::GradientBackground,&drawable::GradientBackground::draw>(_gradientBackground);
    bindBackground<drawable::Grid,&drawable::Grid::draw>(grid_);
}

void LCADModelViewer::onMouseMoveEvent() {
    emit setActive(_id);
};
