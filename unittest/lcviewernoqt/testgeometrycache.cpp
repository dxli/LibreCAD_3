#include <gtest/gtest.h>
#include "painters/geometrycache.h"
#include "painters/pathframe.h"
#include "painters/recordingadapter.h"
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

TEST(GeometryCacheTest, RecordedFramesReuseGeometryAndApplyCurrentColor) {
    RecordingAdapter painter;
    painter.new_device_size(64,64);
    const auto draw = [&](double x, double red, double green) {
        painter.clear(0,0,0);
        painter.source_rgb(red,green,0);
        painter.move_to(x,4); painter.line_to(x+20,16); painter.stroke();
        return painter.prepareFrame();
    };
    const auto first=draw(2,1,0);
    EXPECT_EQ(1u,painter.geometryCacheStats().misses);
    const auto recolored=draw(2,0,1);
    EXPECT_EQ(1u,painter.geometryCacheStats().hits);
    ASSERT_FALSE(first.vertices.empty());
    ASSERT_EQ(first.vertices.size(),recolored.vertices.size());
    EXPECT_FLOAT_EQ(1,first.vertices[0].r);
    EXPECT_FLOAT_EQ(1,recolored.vertices[0].g);
    EXPECT_FLOAT_EQ(first.vertices[0].x,recolored.vertices[0].x);
    draw(3,0,1); // Edit or undo/reinsert changes the actual path key.
    EXPECT_EQ(2u,painter.geometryCacheStats().misses);
    draw(2,1,0);
    EXPECT_EQ(2u,painter.geometryCacheStats().hits);
    painter.prepareFrame(1.25); // Physical scale must have a distinct key.
    EXPECT_EQ(3u,painter.geometryCacheStats().misses);
}

TEST(GeometryCacheTest, PathKeysIncludePolicyAndBoundEviction) {
    PathGeometryCache cache(8192, 2);
    PathCommand command;
    command.path = {{PathVerb::Move,{1,2}},{PathVerb::Line,{5,6}}};
    const auto first=cache.insert(command,PreparedStroke{});
    auto changed=command; changed.state.rgba={{1,0,0,1}};
    EXPECT_EQ(first,cache.find(changed));
    changed.state.lineWidth=2;
    EXPECT_FALSE(cache.find(changed));
    cache.insert(changed,PreparedStroke{});
    auto third=command; third.state.transform.xx=2;
    cache.insert(third,PreparedFill{});
    EXPECT_FALSE(cache.find(command));
    EXPECT_TRUE(cache.find(changed));
    EXPECT_EQ(1u,cache.stats().evictions);
    PathGeometryCache disabled(1,0);
    EXPECT_TRUE(disabled.insert(command,PreparedStroke{}));
    EXPECT_FALSE(disabled.find(command));
    EXPECT_EQ(0u,disabled.bytes());
}

TEST(GeometryCacheTest, FrameReuseComparesGeometryDrawOrderAndImageContents) {
    Frame a;
    a.width=8; a.height=8;
    a.vertices={{1,2,1,0,0,1},{2,2,1,0,0,1},{1,3,1,0,0,1}};
    a.draws.push_back({0,3});
    auto image=std::make_shared<ImagePixels>();
    image->width=image->height=1; image->rgba={1,2,3,255};
    a.images.push_back(image);
    auto b=a;
    b.images[0]=std::make_shared<const ImagePixels>(*image);
    EXPECT_TRUE(sameFrame(a,b));
    b.vertices[0].r=0;
    EXPECT_FALSE(sameFrame(a,b));
    b=a; b.draws[0].first=1;
    EXPECT_FALSE(sameFrame(a,b));
    b=a;
    auto edited=std::make_shared<ImagePixels>(*image); edited->rgba[0]=4;
    b.images[0]=edited;
    EXPECT_FALSE(sameFrame(a,b));
    b=a; b.width=9;
    EXPECT_FALSE(sameFrame(a,b));
}
