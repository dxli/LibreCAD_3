#pragma once
#include "painters/rendererchoice.h"

namespace lc { namespace ui {
using viewer::render::RendererChoice;
using viewer::render::rendererName;
// Resolve before QApplication and before constructing any graphics surface.
RendererChoice selectRenderer(int argc, char* const argv[]);
RendererChoice rendererChoice() noexcept;
}}
