#include <gtest/gtest.h>
#include "painters/textunicode.h"
#include <stdexcept>

using lc::viewer::render::decodeText;
TEST(TextUnicodeTest, DecodesScalarsAcrossPlatforms) {
    const std::string text = "A\n\xc3\xa9\xe4\xb8\xad\xf0\x9f\x98\x80";
    EXPECT_EQ((std::vector<std::uint32_t>{65, 10, 0xe9, 0x4e2d, 0x1f600}), decodeText(text));
    EXPECT_TRUE(decodeText("").empty());
    EXPECT_EQ((std::vector<std::uint32_t>{0}), decodeText(std::string(1, '\0')));
}
TEST(TextUnicodeTest, RejectsMalformedAndBoundedInputs) {
    for (const auto& text : {"\x80", "\xc0\xaf", "\xe0\x80\xaf", "\xed\xa0\x80",
                             "\xf4\x90\x80\x80", "\xf0\x9f", "\xe2x\x80", "\xff"})
        EXPECT_THROW(decodeText(text), std::invalid_argument);
    EXPECT_EQ(1u, decodeText("\xf0\x9f\x98\x80", 1).size());
    EXPECT_THROW(decodeText("ab", 1), std::invalid_argument);
    EXPECT_THROW(decodeText("a", 0), std::invalid_argument);
}
