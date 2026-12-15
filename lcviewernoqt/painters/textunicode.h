#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lc { namespace viewer { namespace render {
// Strict UTF-8 scalar decoding. Newlines are retained for layout. Invalid
// sequences and excessive input fail before any result is returned.
std::vector<std::uint32_t> decodeText(const std::string& utf8, std::size_t scalarLimit = 65536);
}}}
