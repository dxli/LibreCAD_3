#pragma once
#include <QByteArray>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "painters/pathpoint.h"
#include "painters/imagepixels.h"
#include <array>

namespace lc { namespace rhi { namespace detail {
// Owned, top-down, tightly packed premultiplied RGBA8. Decode on a CPU thread;
// GPU texture ownership is separate. No file or network resolution is performed.
using ImageAsset = viewer::render::ImagePixels;
ImageAsset decodeImage(const QByteArray& encoded, std::size_t decodedLimit = viewer::render::MaxImageBytes);
struct ImagePlacement {
    // Origin is the top-left pixel edge. Axes span the complete image.
    viewer::render::Point origin, u, v;
};
std::array<viewer::render::Point, 4> imageCorners(const ImageAsset& image, const ImagePlacement& placement);
}}}
