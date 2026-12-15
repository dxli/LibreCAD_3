#include "textunicode.h"
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
std::vector<std::uint32_t> decodeText(const std::string& text, std::size_t limit) {
    // At most four bytes per scalar, checked without multiplying the limit.
    if (text.size() / 4 > limit || (text.size() / 4 == limit && text.size() % 4))
        throw std::invalid_argument("text-budget-limit");
    std::vector<std::uint32_t> result;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        std::uint32_t value = first;
        unsigned tail = 0;
        if (first >= 0xc2 && first <= 0xdf) { value &= 0x1f; tail = 1; }
        else if (first >= 0xe0 && first <= 0xef) { value &= 0x0f; tail = 2; }
        else if (first >= 0xf0 && first <= 0xf4) { value &= 7; tail = 3; }
        else if (first >= 0x80) throw std::invalid_argument("invalid-utf8");
        if (tail > text.size() - i) throw std::invalid_argument("invalid-utf8");
        for (unsigned n = 0; n < tail; ++n) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0) != 0x80) throw std::invalid_argument("invalid-utf8");
            value = (value << 6) | (byte & 0x3f);
        }
        if ((tail == 2 && value < 0x800) || (tail == 3 && value < 0x10000) ||
            (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff)
            throw std::invalid_argument("invalid-utf8");
        if (result.size() == limit) throw std::invalid_argument("text-budget-limit");
        result.push_back(value);
    }
    return result;
}
}}}
