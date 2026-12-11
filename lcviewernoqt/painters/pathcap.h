#pragma once
#include <cstdint>

namespace lc { namespace viewer { namespace render {
enum class StrokeCap : std::uint32_t { Butt, Round, Square };
constexpr bool validStrokeCap(StrokeCap cap) noexcept {
    return cap == StrokeCap::Butt || cap == StrokeCap::Round || cap == StrokeCap::Square;
}
}}}
