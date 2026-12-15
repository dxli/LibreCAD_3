#pragma once
#include "lcui_api.h"
#include "painters/rendererchoice.h"

namespace lc { namespace ui {
using viewer::render::RendererChoice;
using viewer::render::rendererName;
// Resolve before QApplication and before constructing any graphics surface.
LC_UI_API RendererChoice selectRenderer(int argc, char* const argv[]);
LC_UI_API RendererChoice rendererChoice() noexcept;
}}
