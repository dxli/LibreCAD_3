#include "imageasset_p.h"
#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace lc { namespace rhi { namespace detail {
ImageAsset decodeImage(const QByteArray& encoded, std::size_t limit) {
    if (encoded.isEmpty() || encoded.size() > 32 * 1024 * 1024)
        throw std::invalid_argument("image-input-limit");
    QBuffer buffer;
    buffer.setData(encoded);
    if (!buffer.open(QIODevice::ReadOnly)) throw std::runtime_error("image-open-failed");
    QImageReader reader(&buffer);
    reader.setAutoTransform(false); // Document placement owns orientation.
    const auto size = reader.size();
    if (!size.isValid() || size.isEmpty()) throw std::invalid_argument("image-decode-failed");
    const auto w = std::size_t(size.width()), h = std::size_t(size.height());
    if (!viewer::render::validImageSize(size.width(), size.height(), limit))
        throw std::invalid_argument("image-budget-limit");
    const auto image = reader.read();
    if (image.isNull() || image.size() != size) throw std::invalid_argument("image-decode-failed");
    const auto rgba = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    if (rgba.isNull()) throw std::runtime_error("image-conversion-failed");
    ImageAsset out{size.width(), size.height(), std::vector<std::uint8_t>(w * h * 4)};
    for (std::size_t y = 0; y < h; ++y)
        std::memcpy(out.rgba.data() + y * w * 4, rgba.constScanLine(int(y)), w * 4);
    return out;
}
std::array<viewer::render::Point, 4> imageCorners(const ImageAsset& image, const ImagePlacement& p) {
    if (image.width <= 0 || image.height <= 0 || std::size_t(image.width) > image.rgba.size() / 4 / std::size_t(image.height) ||
        image.rgba.size() / 4 != std::size_t(image.width) * std::size_t(image.height) || image.rgba.size() % 4)
        throw std::invalid_argument("invalid-image-asset");
    using viewer::render::Point;
    for (auto q : {p.origin, p.u, p.v})
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) throw std::invalid_argument("invalid-image-placement");
    // Normalize first so large, finite axes do not overflow the determinant.
    const double scale = std::max({std::abs(p.u.x), std::abs(p.u.y), std::abs(p.v.x), std::abs(p.v.y)});
    if (!scale || (p.u.x / scale) * (p.v.y / scale) == (p.u.y / scale) * (p.v.x / scale))
        throw std::invalid_argument("invalid-image-placement");
    std::array<Point, 4> corners{{p.origin, {p.origin.x + p.u.x, p.origin.y + p.u.y},
        {p.origin.x + p.u.x + p.v.x, p.origin.y + p.u.y + p.v.y}, {p.origin.x + p.v.x, p.origin.y + p.v.y}}};
    for (auto q : corners)
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) throw std::invalid_argument("invalid-image-placement");
    return corners;
}
}}}
