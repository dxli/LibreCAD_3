#pragma once
#include "interactiveviewer.h"

#include <drawables/gradientbackground.h>

namespace lc {
namespace ui {
class LC_UI_API LCADModelViewer : public InteractiveViewer {
    Q_OBJECT
public:
    LCADModelViewer(QWidget* parent,int id);
    void setDocument(std::shared_ptr<lc::storage::Document> document, meta::Block_CSPtr viewport=nullptr) override;
    void setFocused(bool v) {
        _isActive=v;
    };
signals:
    void setActive(int);
private:
    std::shared_ptr<lc::viewer::drawable::GradientBackground> _gradientBackground;
    int _id;
    bool _isActive=false;//is Active
private slots:
    void onMouseMoveEvent();
};
}
}
