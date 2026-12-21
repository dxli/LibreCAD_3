#pragma once

#include <cad/primitive/insert.h>
#include <cad/storage/entitycontainer.h>
#include <cad/storage/document.h>
#include <map>
#include "lcvdrawitem.h"
#include "../documentcanvas.h"

namespace lc {
namespace viewer {
class LCVInsert : public LCVDrawItem {
public:
    LCVInsert(lc::entity::Insert_CSPtr& insert);

    virtual ~LCVInsert();

    void selected(bool selected) override;

    void draw(LcPainter& _painter, const LcDrawOptions& options, const lc::geo::Area& updateRect) const override;

    void draw(const DocumentCanvas_SPtr& docCanvas, LcPainter& painter,
              const InsertContext* parent = nullptr) const;

    lc::entity::CADEntity_CSPtr entity() const override;

private:
    LCVInsert(const lc::entity::Insert_CSPtr& insert, const lc::geo::Coordinate& parentOffset);
    void append(const lc::entity::CADEntity_CSPtr& entity) const;
    void refresh() const;

    void on_addEntityEvent(const lc::event::AddEntityEvent&);

    void on_removeEntityEvent(const lc::event::RemoveEntityEvent&);

private:
    lc::entity::Insert_CSPtr _insert;
    lc::geo::Coordinate _offset;
    mutable std::map<ID_DATATYPE, LCVDrawItem_SPtr> _entities;
    mutable bool _dirty = true;
    mutable const char* _error = nullptr;
};
}
}
