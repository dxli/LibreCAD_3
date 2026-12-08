#include <gtest/gtest.h>
#include "painters/pathcoverage.h"
#include <algorithm>
#include <stdexcept>

namespace {
using namespace lc::viewer::render;
const std::vector<Triangle> square{
    Triangle{{Point{0, 0}, Point{4, 0}, Point{4, 4}}},
    Triangle{{Point{0, 4}, Point{4, 4}, Point{0, 0}}}};
}

TEST(CpuCoverageBoundaryTest, ExtractsOrientedDisjointLoopsFromMixedWindingTriangles) {
    using namespace lc::viewer::render;
    auto input = square;
    for (auto triangle : square) {
        for (auto& point : triangle) point.x += 6;
        input.push_back(triangle);
    }
    const auto boundary = prepareCoverageBoundary(input);
    ASSERT_EQ(8u, boundary.edges.size());
    ASSERT_EQ(8u, boundary.corners.size());
    ASSERT_EQ(2u, boundary.loops.size());
    for (const auto& loop : boundary.loops) {
        ASSERT_EQ(4u, loop.edgeCount);
        ASSERT_EQ(4u, loop.cornerCount);
        for (std::size_t i=0;i<loop.edgeCount;++i) {
            const auto& edge=boundary.edges[loop.firstEdge+i];
            const auto& next=boundary.edges[loop.firstEdge+(i+1)%loop.edgeCount];
            EXPECT_DOUBLE_EQ(edge.end.x,next.start.x);
            EXPECT_DOUBLE_EQ(edge.end.y,next.start.y);
        }
        for (std::size_t i=0;i<loop.cornerCount;++i) {
            const auto& corner=boundary.corners[loop.firstCorner+i];
            EXPECT_GE(corner.edge,loop.firstEdge);
            EXPECT_LT(corner.edge,loop.firstEdge+loop.edgeCount);
            EXPECT_TRUE(corner.convex);
        }
    }
    const auto bottom = std::find_if(boundary.edges.begin(), boundary.edges.end(), [](const CoverageEdge& edge) {
        return edge.start.x == 0 && edge.start.y == 0 && edge.end.x == 4 && edge.end.y == 0;
    });
    ASSERT_NE(boundary.edges.end(), bottom);
    EXPECT_DOUBLE_EQ(0, bottom->outward.x);
    EXPECT_DOUBLE_EQ(-1, bottom->outward.y);

    std::reverse(input.begin(),input.end());
    const auto reordered=prepareCoverageBoundary(input);
    ASSERT_EQ(boundary.edges.size(),reordered.edges.size());
    ASSERT_EQ(boundary.loops.size(),reordered.loops.size());
    for (std::size_t i=0;i<boundary.loops.size();++i) {
        EXPECT_EQ(boundary.loops[i].firstEdge,reordered.loops[i].firstEdge);
        EXPECT_EQ(boundary.loops[i].edgeCount,reordered.loops[i].edgeCount);
    }
    for (std::size_t i=0;i<boundary.edges.size();++i) {
        const auto& a=boundary.edges[i];
        const auto& b=reordered.edges[i];
        EXPECT_DOUBLE_EQ(a.start.x,b.start.x); EXPECT_DOUBLE_EQ(a.start.y,b.start.y);
        EXPECT_DOUBLE_EQ(a.end.x,b.end.x); EXPECT_DOUBLE_EQ(a.end.y,b.end.y);
        EXPECT_DOUBLE_EQ(a.outward.x,b.outward.x); EXPECT_DOUBLE_EQ(a.outward.y,b.outward.y);
    }
    ASSERT_EQ(boundary.corners.size(),reordered.corners.size());
    for (std::size_t i=0;i<boundary.corners.size();++i) {
        EXPECT_EQ(boundary.corners[i].edge,reordered.corners[i].edge);
        EXPECT_DOUBLE_EQ(boundary.corners[i].nextOutward.x,reordered.corners[i].nextOutward.x);
        EXPECT_DOUBLE_EQ(boundary.corners[i].nextOutward.y,reordered.corners[i].nextOutward.y);
        EXPECT_EQ(boundary.corners[i].convex,reordered.corners[i].convex);
    }
}

TEST(CpuCoverageBoundaryTest, ClassifiesConcaveAndHoleCorners) {
    using namespace lc::viewer::render;
    const std::vector<Triangle> concave{
        Triangle{{Point{0, 0}, Point{4, 0}, Point{4, 2}}},
        Triangle{{Point{0, 0}, Point{4, 2}, Point{2, 2}}},
        Triangle{{Point{0, 0}, Point{2, 2}, Point{2, 4}}},
        Triangle{{Point{0, 0}, Point{2, 4}, Point{0, 4}}}};
    const auto l = prepareCoverageBoundary(concave);
    ASSERT_EQ(6u, l.edges.size());
    ASSERT_EQ(1u, l.loops.size());
    EXPECT_EQ(1u, std::count_if(l.corners.begin(), l.corners.end(),
                                [](const CoverageCorner& corner) { return !corner.convex; }));

    const std::vector<Triangle> ring{
        Triangle{{Point{0, 0}, Point{6, 0}, Point{4, 2}}}, Triangle{{Point{0, 0}, Point{4, 2}, Point{2, 2}}},
        Triangle{{Point{6, 0}, Point{6, 6}, Point{4, 4}}}, Triangle{{Point{6, 0}, Point{4, 4}, Point{4, 2}}},
        Triangle{{Point{6, 6}, Point{0, 6}, Point{2, 4}}}, Triangle{{Point{6, 6}, Point{2, 4}, Point{4, 4}}},
        Triangle{{Point{0, 6}, Point{0, 0}, Point{2, 2}}}, Triangle{{Point{0, 6}, Point{2, 2}, Point{2, 4}}}};
    const auto hole = prepareCoverageBoundary(ring);
    ASSERT_EQ(8u, hole.edges.size());
    ASSERT_EQ(2u, hole.loops.size());
    EXPECT_EQ(4u, hole.loops[0].edgeCount);
    EXPECT_EQ(4u, hole.loops[1].edgeCount);
    const auto leftHole = std::find_if(hole.edges.begin(), hole.edges.end(), [](const CoverageEdge& edge) {
        return edge.start.x == 2 && edge.start.y == 2 && edge.end.x == 2 && edge.end.y == 4;
    });
    ASSERT_NE(hole.edges.end(), leftHole);
    EXPECT_DOUBLE_EQ(1, leftHole->outward.x);
    EXPECT_DOUBLE_EQ(0, leftHole->outward.y);
    const auto innerCorner = std::find_if(hole.edges.begin(), hole.edges.end(), [](const CoverageEdge& edge) {
        return edge.end.x == 2 && edge.end.y == 2;
    });
    ASSERT_NE(hole.edges.end(), innerCorner);
    const auto edgeIndex=std::size_t(innerCorner-hole.edges.begin());
    const auto corner=std::find_if(hole.corners.begin(),hole.corners.end(),[&](const CoverageCorner& value) {
        return value.edge==edgeIndex;
    });
    ASSERT_NE(hole.corners.end(),corner);
    EXPECT_FALSE(corner->convex);
}

TEST(CpuCoverageBoundaryTest, RejectsMalformedTopologyAndIndependentResourceLimits) {
    using namespace lc::viewer::render;
    const std::vector<Triangle> nonmanifold{
        Triangle{{Point{0, 0}, Point{2, 0}, Point{0, 2}}},
        Triangle{{Point{2, 0}, Point{0, 0}, Point{0, -2}}},
        Triangle{{Point{0, 0}, Point{2, 0}, Point{1, 1}}}};
    EXPECT_THROW(prepareCoverageBoundary(nonmanifold), std::invalid_argument);
    const std::vector<Triangle> branched{
        Triangle{{Point{0, 0}, Point{1, 0}, Point{0, 1}}},
        Triangle{{Point{0, 0}, Point{-1, 0}, Point{0, -1}}}};
    EXPECT_THROW(prepareCoverageBoundary(branched), std::invalid_argument);
    const std::vector<Triangle> one{Triangle{{Point{0, 0}, Point{1, 0}, Point{0, 1}}}};
    CoverageLimits limits;
    limits.maxInputTriangles = 0;
    EXPECT_THROW(prepareCoverageBoundary(one, limits), std::invalid_argument);
    limits = {};
    limits.maxOutputElements = 5;
    EXPECT_THROW(prepareCoverageBoundary(one, limits), std::invalid_argument);
    limits = {};
    limits.maxWorkUnits = 1;
    EXPECT_THROW(prepareCoverageBoundary(one, limits), std::invalid_argument);
}
