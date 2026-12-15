#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lc { namespace viewer { namespace render {
// Borrowed RGBA8 rows. The caller retains the storage through normalization.
enum class RowOrigin { TopLeft, BottomLeft };
struct ReadbackView {
    const std::uint8_t* data = nullptr;
    std::size_t bytes = 0, stride = 0;
    std::uint64_t width = 0, height = 0;
    RowOrigin origin = RowOrigin::TopLeft;
    std::uint64_t generation = 0;
};
// Produces tight top-left RGBA8 rows. Channel values and alpha are preserved.
// Rejects stale generations and invalid sizes before accessing the buffer.
std::vector<std::uint8_t> normalizeReadback(const ReadbackView& view,
    std::uint64_t generation, std::size_t byteLimit);
}}}
