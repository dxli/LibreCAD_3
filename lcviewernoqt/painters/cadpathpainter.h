#pragma once

#include <memory>

namespace lc { namespace entity { class CADEntity; }
namespace viewer {
// Optional capability for stroking a complete CAD path in one operation.
class CadPathPainter {
public:
    virtual ~CadPathPainter() = default;
    virtual void strokeCadPath(const std::shared_ptr<const entity::CADEntity>& entity) = 0;
};
}}
