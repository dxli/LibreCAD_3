#pragma once
#include "lcui_api.h"
#include "interactiveviewer.h"

#include <drawables/paperbackground.h>

namespace lc {
namespace ui {
class LC_UI_API LCADPaperViewer : public InteractiveViewer {
    Q_OBJECT
public:
    LCADPaperViewer(QWidget* parent,int id);
    void setDocument(std::shared_ptr<lc::storage::Document> document, meta::Block_CSPtr viewport=nullptr) override;
    void setFocused(bool v) {
        _isActive=v;
    };
    meta::Block_CSPtr viewport() {
        return _viewport;
    };
signals:
    void setActive(int);
private:
    std::shared_ptr<lc::viewer::drawable::PaperBackground> _gradientBackground;
    meta::Block_CSPtr _viewport;
    int _id;
    bool _isActive=false;//is Active
private slots:
    void onMouseMoveEvent();
};
}
}
