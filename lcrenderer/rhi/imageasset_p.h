#pragma once
#include <QByteArray>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lc { namespace rhi { namespace detail {
// Owned, top-down, tightly packed premultiplied RGBA8. Decode on a CPU thread;
// GPU texture ownership is separate. No file or network resolution is performed.
struct ImageAsset {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};
ImageAsset decodeImage(const QByteArray& encoded, std::size_t decodedLimit = 64u * 1024u * 1024u);
}}}
