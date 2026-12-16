#include <gtest/gtest.h>
#include "painters/framepacking_p.h"
#include "painters/renderframe.h"
#include "painters/readback.h"
#include <string>
#include <sstream>
#include <limits>
#include <stdexcept>

namespace {
using lc::viewer::render::Frame;
using lc::viewer::render::Coverage;
using lc::viewer::render::ColorEncoding;
using lc::viewer::render::DrawSource;
using lc::viewer::render::DrawRange;
using lc::viewer::render::MaxFrameElements;
using lc::viewer::render::resolvesCoverage;
using lc::viewer::render::validateFrame;
Frame triangle() {
    Frame f; f.width = 65; f.height = 49;
    f.vertices = {{4, 4, 1, 0, 0, 1}, {61, 4, 1, 0, 0, 1}, {4, 45, 1, 0, 0, 1}};
    return f;
}
}
TEST(RenderFrameTest, ImageSizePolicyHandlesBoundaries) {
    using namespace lc::viewer::render;
    EXPECT_TRUE(validImageSize(MaxImageDimension, MaxImageBytes / 4 / MaxImageDimension));
    EXPECT_FALSE(validImageSize(MaxImageDimension, MaxImageBytes / 4 / MaxImageDimension + 1));
    EXPECT_FALSE(validImageSize(MaxImageDimension + 1, 1));
    EXPECT_FALSE(validImageSize(1, 0));
    EXPECT_FALSE(validImageSize(1, 1, 3));
    EXPECT_TRUE(validImageSize(1, 1, 4));
    ImagePixels pixels{1, 1, {0, 0, 0, 0}};
    EXPECT_TRUE(validImagePixels(pixels));
    pixels.rgba.pop_back();
    EXPECT_FALSE(validImagePixels(pixels));
}
TEST(RenderFrameTest, InvalidFrames) {
    auto f = triangle(); EXPECT_NO_THROW(validateFrame(f));
    f.width = -1; EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f = triangle(); f.width = f.height = 16384;
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f = triangle(); f.vertices.pop_back();
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f = triangle(); f.clear[0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f = triangle(); f.vertices[0].a = 0;
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
}

TEST(RenderFrameTest, PackedStreamsShareOneElementBudget) {
    using lc::viewer::render::MaxFrameElements;
    using lc::viewer::render::remainingFrameElements;
    EXPECT_EQ(MaxFrameElements, remainingFrameElements(0, 0, 0));
    EXPECT_EQ(0u, remainingFrameElements(MaxFrameElements - 2, 1, 1));
    EXPECT_THROW(remainingFrameElements(MaxFrameElements - 1, 1, 1), std::invalid_argument);
    EXPECT_THROW(remainingFrameElements(MaxFrameElements, 1, 0), std::invalid_argument);
}

TEST(RenderFrameTest, TypedCoverageBoundariesUseOneOwnedRange) {
    using namespace lc::viewer::render;
    CoverageBoundary edge;
    edge.ax = 1; edge.ay = 2; edge.bx = 5; edge.by = 2; edge.n0y = -1;
    edge.r = edge.a = 1;
    EXPECT_TRUE(validCoverageBoundary(edge));

    CoverageBoundary corner;
    corner.kind = CoverageBoundaryKind::Corner;
    corner.ax = corner.bx = 2; corner.ay = corner.by = 3;
    corner.n0x = -1; corner.n1y = -1; corner.t0x = 1; corner.t1y = 1;
    corner.r = corner.a = 1;
    EXPECT_TRUE(validCoverageBoundary(corner));

    Frame f = triangle();
    f.coverageBoundaries = {corner, corner, edge};
    DrawRange draw{0, 3, DrawSource::Vertices, Coverage::Union};
    draw.boundary = {0, f.coverageBoundaries.size()};
    f.draws = {draw};
    EXPECT_NO_THROW(validateFrame(f));

    auto invalid = f;
    invalid.draws[0].boundary.count = 4;
    EXPECT_THROW(validateFrame(invalid), std::invalid_argument);
    invalid = f;
    invalid.coverageBoundaries[0].r = 1.1f;
    EXPECT_THROW(validateFrame(invalid), std::invalid_argument);
    invalid = f;
    invalid.coverageBoundaries[0].r = .5f;
    EXPECT_THROW(validateFrame(invalid), std::invalid_argument);
    invalid = f;
    invalid.draws[0].coverage = Coverage::Triangles;
    EXPECT_THROW(validateFrame(invalid), std::invalid_argument);
    invalid = f;
    invalid.draws.clear();
    EXPECT_THROW(validateFrame(invalid), std::invalid_argument);
}
TEST(RenderFrameTest, InvalidIndices) {
    Frame f; f.width = 3; f.height = 2;
    f.vertices = {{0, 0, 1, 0, 0, 1}, {3, 0, 1, 0, 0, 1}, {3, 2, 1, 0, 0, 1}, {0, 2, 1, 0, 0, 1}};
    f.indices = {0, 1, 2, 0, 2, 3};
    EXPECT_NO_THROW(validateFrame(f));
    f.indices.back() = 4;
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f.indices.back() = 3; f.indices.pop_back();
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f.indices.clear(); // Four vertices are not a non-indexed triangle list.
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
}
TEST(RenderFrameTest, SuspendedFramesHaveNoMesh) {
    Frame f;
    EXPECT_NO_THROW(validateFrame(f));
    f.height = 49;
    EXPECT_NO_THROW(validateFrame(f));
    f.vertices = {{0, 0, 0, 0, 0, 1}};
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
}
TEST(RenderFrameTest, OrderedRangesSupportMixedIndexedAndNonIndexedDraws) {
    Frame f; f.width = 10; f.height = 10;
    // An indexed quad can be followed by an unindexed triangle at offset 4.
    f.vertices = {{0,0,.5f,0,0,.5f}, {4,0,.5f,0,0,.5f}, {4,4,.5f,0,0,.5f}, {0,4,.5f,0,0,.5f},
                  {5,5,0,0,.75f,.75f}, {8,5,0,0,.75f,.75f}, {5,8,0,0,.75f,.75f}};
    f.indices = {0,1,2,0,2,3};
    f.draws = {{0,6, DrawSource::Indices, Coverage::Union}, {4,3, DrawSource::Vertices, Coverage::Triangles}, {3,3, DrawSource::Indices, Coverage::Triangles}};
    EXPECT_NO_THROW(validateFrame(f));
    const Frame copy = f; f.vertices[0].r = 0; f.draws.clear();
    EXPECT_EQ(3u, copy.draws.size()); EXPECT_FLOAT_EQ(.5f, copy.vertices[0].r);
    EXPECT_NO_THROW(validateFrame(copy)); // The snapshot does not borrow the original arrays.
}
TEST(RenderFrameTest, UnionRequiresIdenticalColorsOnlyForReferencedVertices) {
    auto f = triangle();
    f.vertices.push_back({6,6,0,0,.5f,.5f}); // Different, but not referenced.
    f.indices = {0,1,2}; f.draws = {{0,3, DrawSource::Indices, Coverage::Union}};
    EXPECT_NO_THROW(validateFrame(f));
    f.indices[2] = 3;
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f.indices[2] = 2; f.draws = {{0,3, DrawSource::Vertices, Coverage::Union}};
    EXPECT_NO_THROW(validateFrame(f));
    f.vertices[1].r = .25f; f.vertices[1].a = .5f;
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f.draws[0].coverage = Coverage::Triangles;
    EXPECT_NO_THROW(validateFrame(f)); // Ordinary triangles may interpolate color.
}
TEST(RenderFrameTest, CoverageModesDeclareWhetherTheyResolveOnce) {
    EXPECT_FALSE(resolvesCoverage(Coverage::Triangles));
    EXPECT_TRUE(resolvesCoverage(Coverage::Union));
    EXPECT_TRUE(resolvesCoverage(Coverage::PartitionedUnion));
}
TEST(RenderFrameTest, PartitionedUnionAcceptsBoundedStraightGradientColors) {
    auto f=triangle();
    f.vertices={{0,0,1,0,0,0},{8,0,0,0,1,1},{0,8,1,0,0,0}};
    f.draws={{0,3, DrawSource::Vertices, Coverage::PartitionedUnion,ColorEncoding::Straight}};
    EXPECT_NO_THROW(validateFrame(f));
    f.draws[0].colorEncoding=ColorEncoding::Premultiplied;
    EXPECT_THROW(validateFrame(f),std::invalid_argument);
    f.draws[0].colorEncoding=ColorEncoding::Straight;
    f.draws[0].coverage=Coverage::Union;
    EXPECT_THROW(validateFrame(f),std::invalid_argument);
}
TEST(RenderFrameTest, MaskedUnionOwnsASeparateTriangleRange) {
    auto f = triangle();
    f.vertices.insert(f.vertices.end(), {{1,1,0,0,0,0}, {9,1,0,0,0,0}, {1,9,0,0,0,0}});
    f.draws = {{0,3, DrawSource::Vertices, Coverage::Union,ColorEncoding::Premultiplied,{3,3}}};
    EXPECT_NO_THROW(validateFrame(f));
    auto invalid = [&](DrawRange draw) {
        auto candidate = f; candidate.draws[0] = draw;
        EXPECT_THROW(validateFrame(candidate), std::invalid_argument);
        EXPECT_NO_THROW(validateFrame(f));
    };
    invalid({0,3, DrawSource::Vertices, Coverage::Triangles,ColorEncoding::Premultiplied,{3,3}});
    invalid({0,3, DrawSource::Vertices, Coverage::Union,ColorEncoding::Straight,{3,3}});
    invalid({0,3, DrawSource::Vertices, Coverage::Union,ColorEncoding::Premultiplied,{5,3}});
    invalid({0,3, DrawSource::Vertices, Coverage::Union,ColorEncoding::Premultiplied,{3,2}});
    invalid({0,3, DrawSource::Vertices, Coverage::Union,ColorEncoding::Premultiplied,{3,0}});
    invalid({0,3, DrawSource::Indices, Coverage::Union,ColorEncoding::Premultiplied,{3,3}});
    invalid({0,3, DrawSource::Vertices, Coverage::Union,ColorEncoding::Premultiplied,{0,3}});
}
TEST(RenderFrameTest, InvalidOrderedRangesFailWithoutMutationAndRecover) {
    auto f = triangle(); f.draws = {{0,3, DrawSource::Vertices, Coverage::Triangles}};
    const auto invalid = [&](DrawRange draw) {
        auto candidate = f; candidate.draws[0] = draw;
        EXPECT_THROW(validateFrame(candidate), std::invalid_argument);
        EXPECT_EQ(draw.first, candidate.draws[0].first);
        EXPECT_EQ(draw.count, candidate.draws[0].count);
        EXPECT_NO_THROW(validateFrame(f));
    };
    invalid({0,0, DrawSource::Vertices, Coverage::Triangles});
    invalid({0,2, DrawSource::Vertices, Coverage::Triangles});
    invalid({1,3, DrawSource::Vertices, Coverage::Triangles});
    invalid({std::numeric_limits<std::size_t>::max(),3, DrawSource::Vertices, Coverage::Triangles});
    invalid({0,std::numeric_limits<std::size_t>::max(), DrawSource::Vertices, Coverage::Triangles});
    invalid({0,3, DrawSource::Indices, Coverage::Triangles}); // No index data.
    invalid({0,3,static_cast<DrawSource>(99),Coverage::Triangles});
    invalid({0,3,DrawSource::Vertices,static_cast<Coverage>(99)});
    invalid({0,3, DrawSource::Vertices, Coverage::Triangles,static_cast<ColorEncoding>(99)});
    f.indices = {0,1,2,0,1,2};
    f.draws = {{1,3, DrawSource::Indices, Coverage::Triangles}};
    EXPECT_NO_THROW(validateFrame(f)); // A range may start at any index offset.
    f.draws = {{0,3, DrawSource::Vertices, Coverage::Triangles}};
    invalid({3,6, DrawSource::Indices, Coverage::Triangles});
    f.indices[5] = 9; // Unreferenced indices still undergo global validation.
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
    f.indices[5] = 2; EXPECT_NO_THROW(validateFrame(f));
    f.height = 0; EXPECT_THROW(validateFrame(f), std::invalid_argument);
}
TEST(RenderFrameTest, OrderedRangesHaveAnAggregateReferenceBudget) {
    auto f = triangle();
    f.draws.assign(MaxFrameElements / 3, {0,3, DrawSource::Vertices, Coverage::Triangles});
    EXPECT_NO_THROW(validateFrame(f)); // 1,048,575 referenced vertices.
    f.draws.push_back({0,3, DrawSource::Vertices, Coverage::Triangles});
    EXPECT_THROW(validateFrame(f), std::invalid_argument);
}

TEST(RenderReadbackTest, ReadbackOrdinary) {
    using namespace lc::viewer::render;
    const std::uint8_t pixels[]={255,0,0,255, 0,255,0,128, 0,0,255,0, 165,165,165,165,
                                 255,255,0,255, 0,255,255,255, 255,0,255,255, 165,165,165,165};
    const auto output=normalizeReadback({pixels,sizeof(pixels),16,3,2,RowOrigin::TopLeft,1},1,24);
    const std::vector<std::uint8_t> expected={255,0,0,255,0,255,0,128,0,0,255,0,
                                              255,255,0,255,0,255,255,255,255,0,255,255};
    EXPECT_EQ(expected,output);
    const auto flipped=normalizeReadback({pixels,sizeof(pixels),16,3,2,RowOrigin::BottomLeft,1},1,24);
    EXPECT_TRUE(std::equal(output.begin(),output.begin()+12,flipped.begin()+12));
    std::ostringstream json; json << "{\"snapshot-ready\":true,\"normalized-rgba\":[";
    for (std::size_t i=0;i<output.size();++i) json << (i?",":"") << unsigned(output[i]);
    json << "]}";
    ::testing::Test::RecordProperty("r4_case","readback.ordinary");
    ::testing::Test::RecordProperty("r4_observations",json.str());
}
TEST(RenderReadbackTest, ReadbackEmpty) {
    using namespace lc::viewer::render;
    const auto output=normalizeReadback({},0,0);
    EXPECT_TRUE(output.empty());
    ::testing::Test::RecordProperty("r4_case","readback.empty");
    ::testing::Test::RecordProperty("r4_observations",output.empty() ?
        "{\"snapshot-ready\":false,\"status\":\"not-ready\"}" :
        "{\"snapshot-ready\":true,\"status\":\"ready\"}");
}
TEST(RenderReadbackTest, ReadbackLimit) {
    using namespace lc::viewer::render;
    const std::uint8_t pixels[24]={};
    try {
        normalizeReadback({pixels,24,12,3,2,RowOrigin::TopLeft,1},1,16);
        FAIL() << "Oversized readback accepted";
    } catch (const std::invalid_argument& e) {
        EXPECT_STREQ("readback-byte-limit",e.what());
        ::testing::Test::RecordProperty("r4_case","readback.limit");
        ::testing::Test::RecordProperty("r4_observations","{\"diagnostic\":\"readback-byte-limit\",\"accepted-output-count\":0}");
    }
}
TEST(RenderReadbackTest, ReadbackOverflow) {
    using namespace lc::viewer::render;
    try {
        normalizeReadback({nullptr,0,0,UINT32_MAX,UINT32_MAX,RowOrigin::TopLeft,0},0,64);
        FAIL() << "Oversized dimensions accepted";
    } catch (const std::invalid_argument& e) {
        EXPECT_STREQ("dimension-limit",e.what());
        ::testing::Test::RecordProperty("r4_case","readback.overflow");
        ::testing::Test::RecordProperty("r4_observations","{\"diagnostic\":\"dimension-limit\",\"accepted-output-count\":0}");
    }
}
TEST(RenderReadbackTest, ReadbackStale) {
    using namespace lc::viewer::render;
    const std::uint8_t pixels[4]={};
    unsigned dropped=0;
    try { normalizeReadback({pixels,4,4,1,1,RowOrigin::TopLeft,1},2,4); }
    catch (const std::invalid_argument& e) { EXPECT_STREQ("stale-readback",e.what()); ++dropped; }
    EXPECT_EQ(1u,dropped);
    ::testing::Test::RecordProperty("r4_case","readback.stale");
    const auto json="{\"stale-delivery-drop-count\":"+std::to_string(dropped)+",\"snapshot-ready\":false}";
    ::testing::Test::RecordProperty("r4_observations",json);
}
