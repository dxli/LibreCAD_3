#include "imageasset_p.h"
#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <cstring>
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
    if (w > 16384 || h > 16384 || w > limit / 4 / h)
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
}}}
