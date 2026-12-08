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
    EXPECT_TRUE(std::all_of(boundary.corners.begin(), boundary.corners.end(),
                            [](const CoverageCorner& corner) { return corner.convex; }));
    const auto bottom = std::find_if(boundary.edges.begin(), boundary.edges.end(), [](const CoverageEdge& edge) {
        return edge.start.x == 0 && edge.start.y == 0 && edge.end.x == 4 && edge.end.y == 0;
    });
    ASSERT_NE(boundary.edges.end(), bottom);
    EXPECT_DOUBLE_EQ(0, bottom->outward.x);
    EXPECT_DOUBLE_EQ(-1, bottom->outward.y);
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
    ASSERT_EQ(6u, l.corners.size());
    EXPECT_EQ(1u, std::count_if(l.corners.begin(), l.corners.end(),
                                [](const CoverageCorner& corner) { return !corner.convex; }));

    const std::vector<Triangle> ring{
        Triangle{{Point{0, 0}, Point{6, 0}, Point{4, 2}}}, Triangle{{Point{0, 0}, Point{4, 2}, Point{2, 2}}},
        Triangle{{Point{6, 0}, Point{6, 6}, Point{4, 4}}}, Triangle{{Point{6, 0}, Point{4, 4}, Point{4, 2}}},
        Triangle{{Point{6, 6}, Point{0, 6}, Point{2, 4}}}, Triangle{{Point{6, 6}, Point{2, 4}, Point{4, 4}}},
        Triangle{{Point{0, 6}, Point{0, 0}, Point{2, 2}}}, Triangle{{Point{0, 6}, Point{2, 2}, Point{2, 4}}}};
    const auto hole = prepareCoverageBoundary(ring);
    ASSERT_EQ(8u, hole.edges.size());
    ASSERT_EQ(8u, hole.corners.size());
    const auto leftHole = std::find_if(hole.edges.begin(), hole.edges.end(), [](const CoverageEdge& edge) {
        return edge.start.x == 2 && edge.start.y == 2 && edge.end.x == 2 && edge.end.y == 4;
    });
    ASSERT_NE(hole.edges.end(), leftHole);
    EXPECT_DOUBLE_EQ(1, leftHole->outward.x);
    EXPECT_DOUBLE_EQ(0, leftHole->outward.y);
    const auto innerCorner = std::find_if(hole.corners.begin(), hole.corners.end(), [](const CoverageCorner& corner) {
        return corner.point.x == 2 && corner.point.y == 2;
    });
    ASSERT_NE(hole.corners.end(), innerCorner);
    EXPECT_FALSE(innerCorner->convex);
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
