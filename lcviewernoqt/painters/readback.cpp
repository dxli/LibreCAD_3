#include "readback.h"
#include "renderlimits.h"
#include <algorithm>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
std::vector<std::uint8_t> normalizeReadback(const ReadbackView& v,
        std::uint64_t generation, std::size_t byteLimit) {
    if (v.generation != generation) throw std::invalid_argument("stale-readback");
    if (v.width > MaxFrameDimension || v.height > MaxFrameDimension ||
        (v.height && v.width > MaxFramePixels / v.height))
        throw std::invalid_argument("dimension-limit");
    if (v.origin != RowOrigin::TopLeft && v.origin != RowOrigin::BottomLeft)
        throw std::invalid_argument("invalid-readback-origin");
    if (!v.width || !v.height) return {};
    const auto row=std::size_t(v.width)*4, height=std::size_t(v.height);
    if (height > byteLimit / row) throw std::invalid_argument("readback-byte-limit");
    if (!v.data || v.stride < row || v.bytes < row ||
        height-1 > (v.bytes-row)/v.stride)
        throw std::invalid_argument("invalid-readback-buffer");
    std::vector<std::uint8_t> out(row*height);
    for (std::size_t y=0;y<height;++y) {
        const auto source=v.origin == RowOrigin::TopLeft ? y : height-1-y;
        std::copy_n(v.data+source*v.stride,row,out.data()+y*row);
    }
    return out;
}
}}}
