#include <gtest/gtest.h>
#include "painters/glyphatlas.h"
#include <stdexcept>

using namespace lc::viewer::render;
TEST(GlyphAtlasTest, CopiesRowsWithPaddingAndKeepsTransparentBorder) {
    GlyphAtlas atlas(8, 128);
    auto h = atlas.append(2, 2, 3, {1, 2, 99, 3, 4, 99});
    auto pixels = atlas.page(h);
    EXPECT_EQ(0, pixels[0]); EXPECT_EQ(1, pixels[h.y * 8 + h.x]);
    EXPECT_EQ(4, pixels[(h.y + 1) * 8 + h.x + 1]);
    EXPECT_EQ(0, pixels[(h.y + 2) * 8 + h.x]);
    GlyphAtlas other(8, 128);
    EXPECT_THROW(other.page(h), std::invalid_argument);
    atlas.clear(); EXPECT_THROW(atlas.page(h), std::invalid_argument);
}
TEST(GlyphAtlasTest, BoundsPagesAndRejectsInvalidBitmapAtomically) {
    GlyphAtlas atlas(4, 16);
    auto h = atlas.append(2, 2, 2, {1, 2, 3, 4});
    EXPECT_THROW(atlas.append(2, 2, 1, {1, 2}), std::invalid_argument);
    EXPECT_THROW(atlas.append(1, 1, 1, {1}), std::invalid_argument);
    EXPECT_EQ(4, atlas.page(h)[h.y * 4 + h.x + 5]);
}
