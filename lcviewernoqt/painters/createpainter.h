#pragma once

#include "lcpainter.h"
#include <cstddef>

/**
 * \brief Create new Cairo painter for images.
 * Used to remove dependencies of Qt Widget with Cairo.
 * \return LcPainter*
 */
namespace lc {
namespace viewer {
LcPainter* createCairoImagePainter(unsigned char* data, const unsigned int width, const unsigned int height);
// Checked borrowed ARGB32 buffer. Capacity and policy limit are in bytes.
LcPainter* createCairoImagePainter(unsigned char* data, unsigned int width, unsigned int height,
                                   std::size_t capacity, std::size_t byteLimit);
LcPainter* createOpenGLPainter(unsigned char* data, const unsigned int width, const unsigned int height);
}
}
