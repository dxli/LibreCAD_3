#pragma once

#include <string>

namespace lc { namespace viewer {
// Shared resource setting, available without the legacy renderer or settings API.
std::string configuredFontDirectory();
std::string defaultFontDirectory();
}}
