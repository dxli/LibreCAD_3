#include "createpainter.h"
#include <limits>
#include <stdexcept>

#ifdef WITH_CAIRO
#include "lccairopainter.tcc"
#endif


namespace lc {
namespace viewer {
#ifdef WITH_CAIRO
LcPainter* createCairoImagePainter(unsigned char* data, const unsigned int width, const unsigned int height) {
    return new LcCairoPainter<CairoPainter::backend::Image>(data, width, height);
}
LcPainter* createCairoImagePainter(unsigned char* data, unsigned int width, unsigned int height,
                                   std::size_t capacity, std::size_t byteLimit) {
    if (capacity > byteLimit) throw std::invalid_argument("cpu-buffer-size-limit");
    if (!data || !width || !height || width > unsigned(std::numeric_limits<int>::max()) ||
        height > unsigned(std::numeric_limits<int>::max()))
        throw std::invalid_argument("invalid-cpu-buffer");
    const int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, int(width));
    if (stride <= 0 || std::size_t(height) > capacity / std::size_t(stride))
        throw std::invalid_argument("invalid-cpu-buffer");
    return createCairoImagePainter(data, width, height);
}
#endif

}
}
