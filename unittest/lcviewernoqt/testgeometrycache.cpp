#include <gtest/gtest.h>
#include "painters/geometrycache.h"
#include "painters/pathframe.h"
#include <stdexcept>

using namespace lc::viewer::render;

TEST(GeometryCacheTest, GenerationsInstancesStylesAndViewsAreDistinct) {
    GeometryCache cache(4096, 16);
    GeometryKey key{1, 2, 3, 4, 5, 6};
    PreparedStroke stroke; stroke.triangles.resize(1);
    auto retained = cache.insert(key, stroke);
    EXPECT_EQ(retained, cache.find(key));
    for (int i = 0; i < 6; ++i) {
        auto other = key;
        switch (i) {
        case 0: ++other.document; break;
        case 1: ++other.entity; break;
        case 2: ++other.generation; break;
        case 3: ++other.instance; break;
        case 4: ++other.style; break;
        case 5: ++other.view; break;
        }
        EXPECT_FALSE(cache.find(other));
    }
    auto instance = key; ++instance.instance;
    cache.insert(instance, PreparedFill{});
    auto otherDocument = key; ++otherDocument.document;
    auto unaffected = cache.insert(otherDocument, PreparedFill{});
    cache.invalidate(key.document, key.entity);
    EXPECT_FALSE(cache.find(key)); EXPECT_FALSE(cache.find(instance));
    EXPECT_EQ(unaffected, cache.find(otherDocument));
    EXPECT_EQ(1u, std::get<PreparedStroke>(*retained).triangles.size());
}

TEST(GeometryCacheTest, LimitsAndLruPreserveRetainedValues) {
    GeometryCache cache(sizeof(Triangle) * 2, 2);
    GeometryKey a{1, 1}, b{1, 2}, c{1, 3};
    PreparedStroke stroke; stroke.triangles.resize(1);
    auto first = cache.insert(a, stroke);
    cache.insert(b, stroke);
    EXPECT_EQ(first, cache.find(a));
    cache.insert(c, stroke);
    EXPECT_FALSE(cache.find(b)); EXPECT_EQ(first, cache.find(a));
    PreparedStroke large; large.triangles.resize(3);
    EXPECT_THROW(cache.insert(a, large), std::invalid_argument);
    EXPECT_EQ(first, cache.find(a));
    cache.clear();
    EXPECT_EQ(0u, cache.bytes()); EXPECT_FALSE(cache.find(a));
    EXPECT_EQ(1u, std::get<PreparedStroke>(*first).triangles.size());
    GeometryCache disabled(0, 0);
    EXPECT_THROW(disabled.insert(a, PreparedFill{}), std::invalid_argument);
}

TEST(GeometryCacheTest, LiveColorDoesNotChangeCachedGeometry) {
    GeometryCache cache(4096, 2);
    PreparedFill fill;
    fill.triangles.push_back({{{0, 0}, {8, 0}, {0, 8}}});
    fill.state.antialias = false;
    const GeometryKey key{1, 2, 3, 4, 5, 6};
    auto stored = cache.insert(key, std::move(fill));
    PreparedFrameBuilder builder(16, 16);
    builder.append(std::get<PreparedFill>(*cache.find(key)), {{1, 0, 0, .5}});
    builder.append(std::get<PreparedFill>(*cache.find(key)), {{0, 1, 0, 1}});
    auto frame = std::move(builder).finish();
    ASSERT_EQ(6u, frame.vertices.size());
    EXPECT_FLOAT_EQ(.5f, frame.vertices[0].r);
    EXPECT_FLOAT_EQ(1.f, frame.vertices[3].g);
    EXPECT_EQ(stored, cache.find(key));
}
