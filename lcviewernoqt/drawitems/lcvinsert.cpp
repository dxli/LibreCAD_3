#include "lcvinsert.h"
#include "../painters/regionpainter.h"
#include <cad/logger/logger.h>
#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <vector>

using namespace lc::viewer;
namespace {
void checkInsert(const char* error) {
    if (error) throw std::runtime_error(error);
}
bool canDrawInsert(const char* error,LcPainter& painter) {
    if (!error) return true;
    // The RHI host reports failures through its recovery UI. Legacy Qt paint
    // callbacks cannot propagate exceptions safely.
    if (dynamic_cast<RegionPainter*>(&painter)) checkInsert(error);
    LOG_ERROR << "Cannot draw block insert: " << error << std::endl;
    return false;
}
struct BlockValidation {
    struct Cost { std::size_t work, depth; };
    std::unordered_map<const lc::meta::Block*,Cost> validated;
    std::vector<const lc::meta::Block*> active;

    Cost check(const lc::entity::Insert_CSPtr& insert) {
        constexpr std::size_t maxWork=1048576, maxDepth=64;
        const auto* block=insert->displayBlock().get();
        if (std::find(active.begin(),active.end(),block)!=active.end()) checkInsert("cyclic-block-insert");
        if (active.size()>=maxDepth) checkInsert("insert-depth-limit");
        auto cached=validated.find(block);
        if (cached!=validated.end()) {
            if (cached->second.depth>maxDepth-active.size()) checkInsert("insert-depth-limit");
            return cached->second;
        }
        active.push_back(block);
        Cost cost{1,1};
        for (const auto& entity:insert->document()->entitiesByBlock(insert->displayBlock()).asVector()) {
            if (++cost.work>maxWork) checkInsert("insert-work-limit");
            if (auto nested=std::dynamic_pointer_cast<const lc::entity::Insert>(entity)) {
                const auto child=check(nested);
                if (child.work>maxWork-cost.work) checkInsert("insert-work-limit");
                cost.work+=child.work;
                cost.depth=std::max(cost.depth,child.depth+1);
            }
        }
        active.pop_back();
        validated.emplace(block,cost);
        return cost;
    }
};
}

LCVInsert::LCVInsert(lc::entity::Insert_CSPtr& insert) :
    LCVInsert(insert,lc::geo::Coordinate{}) {}

LCVInsert::LCVInsert(const lc::entity::Insert_CSPtr& insert,const lc::geo::Coordinate& parentOffset) :
    LCVDrawItem(insert, true),
    _insert(insert) {

    _offset = parentOffset + (_insert->position() - _insert->displayBlock()->base());
    _insert->document()->addEntityEvent().connect<LCVInsert, &LCVInsert::on_addEntityEvent>(this);
    _insert->document()->removeEntityEvent().connect<LCVInsert, &LCVInsert::on_removeEntityEvent>(this);
}

LCVInsert::~LCVInsert() {
    _insert->document()->addEntityEvent().disconnect<LCVInsert, &LCVInsert::on_addEntityEvent>(this);
    _insert->document()->removeEntityEvent().disconnect<LCVInsert, &LCVInsert::on_removeEntityEvent>(this);
}

void LCVInsert::append(const lc::entity::CADEntity_CSPtr& entity) const {
    // Moving an Insert recalculates its entire block bounding box. Accumulate
    // offsets here so nested inserts do not repeatedly materialize that tree.
    auto nested=std::dynamic_pointer_cast<const lc::entity::Insert>(entity);
    LCVDrawItem_SPtr drawable=nested ? LCVDrawItem_SPtr(new LCVInsert(nested,_offset))
                                     : DocumentCanvas::asDrawable(entity->move(_offset));

    if(drawable == nullptr) {
        return;
    }
    if (LCVDrawItem::selected()) drawable->selected(true);
    _entities.insert(std::make_pair(entity->id(), drawable));
}

void LCVInsert::refresh() const {
    if (!_dirty) return;
    _entities.clear();
    _dirty=false;_error=nullptr;
    try {
        // Validate the complete tree before publishing any child drawables.
        BlockValidation{}.check(_insert);
        for (const auto& entity:_insert->document()->entitiesByBlock(_insert->displayBlock()).asVector())
            append(entity);
    } catch (const std::runtime_error& e) {
        _entities.clear();
        if (std::string(e.what())=="cyclic-block-insert") _error="cyclic-block-insert";
        else if (std::string(e.what())=="insert-depth-limit") _error="insert-depth-limit";
        else if (std::string(e.what())=="insert-work-limit") _error="insert-work-limit";
        else throw;
    }
}

void LCVInsert::draw(lc::viewer::LcPainter& _painter, const lc::viewer::LcDrawOptions& options,
                     const lc::geo::Area& updateRect) const {
    refresh();if (!canDrawInsert(_error,_painter)) return;
    for(auto entity : _entities) {
        entity.second->draw(_painter, options, updateRect);
    }
}

void LCVInsert::draw(const DocumentCanvas_SPtr& docCanvas, LcPainter& painter, const InsertContext* parent) const {
    refresh();if (!canDrawInsert(_error,painter)) return;
    const InsertContext context{_insert,parent};

    for(auto entity : _entities) {
        docCanvas->drawEntity(painter, entity.second, &context);
    }
}

void LCVInsert::on_addEntityEvent(const lc::event::AddEntityEvent& event) {
    auto entity = event.entity();
    if (entity->block()) _dirty=true;
}

void LCVInsert::on_removeEntityEvent(const lc::event::RemoveEntityEvent& event) {
    auto entity = event.entity();

    if(!entity->block() || entity->id() == _insert->id()) {
        return;
    }

    _dirty=true;
}

void LCVInsert::selected(bool selected) {
    LCVDrawItem::selected(selected);

    for(auto entity : _entities) {
        entity.second->selected(selected);
    }
}

lc::entity::CADEntity_CSPtr LCVInsert::entity() const {
    return _insert;
}
