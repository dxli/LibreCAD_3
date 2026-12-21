#include <gtest/gtest.h>
#include "cad/geometry/geobezier.h"
#include "cad/geometry/geobezierbase.h"
#include "cad/geometry/geobeziercubic.h"
#include "cad/geometry/geospline.h"

#include "cad/math/intersectionhandler.h"
#include "cad/geometry/geovector.h"
#include <cmath>
#include <array>

#define PI 3.14159265
#define TRD PI/180

TEST(SplineGeometryTest, ClampedNonuniformKnotsDetermineBezierSpans) {
    using namespace lc::geo;
    const std::vector<Coordinate> points={{0,0},{2,4},{4,4},{6,0}};
    const auto make=[&](const std::vector<double>& knots) {
        return Spline(points,knots,{},2,false,0,0,0,0,0,0,0,0,0,1,Spline::PLANAR);
    };
    // The interior knot at 1/4 gives the shared point (3/4)P1+(1/4)P2.
    auto spline=make({10,10,10,12,18,18,18});
    ASSERT_EQ(2u,spline.bezierCount());
    const auto a=spline.bezierAt(0)->getCP(), b=spline.bezierAt(1)->getCP();
    ASSERT_EQ(3u,a.size()); ASSERT_EQ(3u,b.size());
    EXPECT_NEAR(2.5,a[2].x(),1e-12); EXPECT_NEAR(4,a[2].y(),1e-12);
    EXPECT_NEAR(a[2].x(),b[0].x(),1e-12); EXPECT_NEAR(a[2].y(),b[0].y(),1e-12);
    // Midpoint of the first span, evaluated independently in Bernstein form.
    const auto midpoint=spline.bezierAt(0)->DirectValueAt(.5);
    EXPECT_NEAR(1.625,midpoint.x(),1e-12); EXPECT_NEAR(3,midpoint.y(),1e-12);
    EXPECT_EQ(0u,make({0,0,0,1,0,1,1}).bezierCount());
    EXPECT_EQ(2u,make({0,0,0,.000001,1,1,1}).bezierCount());
    EXPECT_EQ(0u,make({0,0,1,2,3,4,4}).bezierCount());
    EXPECT_EQ(0u,make({0,0,0,1}).bezierCount());
}

TEST(SplineGeometryTest, FullMultiplicityKeepsDiscontinuousSpansSeparate) {
    using namespace lc::geo;
    Spline spline({{0,0},{1,2},{2,0},{8,0},{9,2},{10,0}},
                  {0,0,0,.5,.5,.5,1,1,1},{},2,false,0,0,0,0,0,0,0,0,0,1,Spline::PLANAR);
    ASSERT_EQ(2u,spline.bezierCount());
    EXPECT_DOUBLE_EQ(2,spline.bezierAt(0)->getCP().back().x());
    EXPECT_DOUBLE_EQ(8,spline.bezierAt(1)->getCP().front().x());
}

TEST(SplineGeometryTest, CubicSpansMatchIndependentDeBoorEvaluation) {
    using namespace lc::geo;
    const std::vector<Coordinate> points={{0,0},{1,5},{3,-2},{5,4},{8,1},{10,6}};
    const std::vector<double> knots={10,10,10,10,12,15,18,18,18,18};
    Spline spline(points,knots,{},3,false,0,0,0,0,0,0,0,0,0,1,Spline::PLANAR);
    ASSERT_EQ(3u,spline.bezierCount());
    // Evaluate the original B-spline directly with de Boor's algorithm.
    for (std::size_t span=0;span<3;++span) for (double t:{.1,.5,.9}) {
        const std::size_t k=span+3;
        const double u=knots[k]+t*(knots[k+1]-knots[k]);
        const auto controls=spline.bezierAt(span)->getCP();
        ASSERT_EQ(4u,controls.size());
        const double v=1-t;
        for (bool x:{false,true}) {
            std::array<double,4> d;
            for (std::size_t j=0;j<4;++j) d[j]=x?points[span+j].x():points[span+j].y();
            for (std::size_t r=1;r<=3;++r) for (std::size_t j=3;j>=r;--j) {
                const auto i=k-3+j;
                const double a=(u-knots[i])/(knots[i+4-r]-knots[i]);
                d[j]=d[j-1]*(1-a)+d[j]*a;
            }
            const auto coord=[&](std::size_t j) { return x?controls[j].x():controls[j].y(); };
            const double actual=coord(0)*v*v*v+3*coord(1)*v*v*t+3*coord(2)*v*t*t+coord(3)*t*t*t;
            EXPECT_NEAR(d[3],actual,1e-11);
        }
    }
}

TEST(BEZIER_QUADRATIC, LENGTH) {
    auto p1 = lc::geo::Coordinate(50,230);
    auto p2 = lc::geo::Coordinate(50,50);
    auto p3 = lc::geo::Coordinate(230, 50);

    auto bb = lc::geo::Bezier(p1,p2,p3);
    auto len = bb.length();
    ASSERT_NEAR(292.180, len, 1e-2);
}

TEST(BEZIER_QUADRATIC, NORMAL) {
    auto p1 = lc::geo::Coordinate(50,230);
    auto p2 = lc::geo::Coordinate(50,50);
    auto p3 = lc::geo::Coordinate(230, 50);

    std::vector<double> values = {-90, -96.3402, -104.036, -113.199, -123.69,
                                  -135, -146.31, -156.801, -165.964, -173.66,
                                  -180
                                 };

    auto z = 0;
    auto bb = lc::geo::Bezier(p1,p2,p3);
    for(double i = 0.; i < 1.; i = i + 0.1) {
        //auto start = bb.DirectValueAt(i);
        auto end = bb.normal(i);
        ASSERT_NEAR(atan2 (end.x(),end.y()) * 180 / PI, values.at(z), 1e-2);
        z++;
    }

}

TEST(BEZIER_QUADRATIC, LINE) {
    auto c1 = lc::geo::Coordinate(50,50);
    auto c2 = lc::geo::Coordinate(1000,1000);
    auto line_ = lc::geo::Vector(c1,c2);

    auto p1 = lc::geo::Coordinate(100,-50);
    auto p2 = lc::geo::Coordinate(0,500);
    auto p3 = lc::geo::Coordinate(400,-200);
    auto ret_size = 2;
    auto bezier_ = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    ASSERT_EQ(ret_size, lc::maths::Intersection::bezierLine(bezier_, line_).size());


    c1 = lc::geo::Coordinate(0,0);
    c2 = lc::geo::Coordinate(500,0);
    line_ = lc::geo::Vector(c1,c2);

    p1 = lc::geo::Coordinate(100, 50);
    p2 = lc::geo::Coordinate(240,0);
    p3 = lc::geo::Coordinate(300,-200);
    ret_size = 1;
    auto bezier_2 = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    ASSERT_EQ(ret_size, lc::maths::Intersection::bezierLine(bezier_2, line_).size());

}

TEST(BEZIER_QAUDRATIC, CIRCLE) {
    auto c1 = lc::geo::Coordinate(0,0);
    auto circle_ = lc::geo::Circle(c1, 200.);

    auto p1 = lc::geo::Coordinate(200,300);
    auto p2 = lc::geo::Coordinate(0,0);
    auto p3 = lc::geo::Coordinate(-200,300);

    auto bezier_ = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    auto ret = lc::maths::Intersection::bezierCircle(bezier_, circle_);
    auto ret_size = 2;
    ASSERT_EQ(ret_size, ret.size());


    c1 = lc::geo::Coordinate(0,0);
    auto circle_2 = lc::geo::Circle(c1, 200.);

    p1 = lc::geo::Coordinate(0,5);
    p2 = lc::geo::Coordinate(200,0);
    p3 = lc::geo::Coordinate(400,0);

    auto bezier_2 = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    ret = lc::maths::Intersection::bezierCircle(bezier_2, circle_2);
    ret_size = 1;
    ASSERT_EQ(ret_size, ret.size());
}

TEST(BEZIER_QAUDRATIC, ARC) {
    auto c1 = lc::geo::Coordinate(0,0);
    auto arc_ = lc::geo::Arc(c1, 200., 90*TRD, 270*TRD);

    auto p1 = lc::geo::Coordinate(200,300);
    auto p2 = lc::geo::Coordinate(0,0);
    auto p3 = lc::geo::Coordinate(-200,300);

    auto bezier_ = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    auto ret = lc::maths::Intersection::bezierArc(bezier_, arc_);

    auto ret_size = 1;
    ASSERT_EQ(ret_size, ret.size());


    c1 = lc::geo::Coordinate(0,0);
    arc_ = lc::geo::Arc(c1, 200., 0, PI);

    p1 = lc::geo::Coordinate(200,300);
    p2 = lc::geo::Coordinate(0,0);
    p3 = lc::geo::Coordinate(-200,300);

    auto bezier_2 = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    ret = lc::maths::Intersection::bezierArc(bezier_2, arc_);
    ret_size = 2;
    ASSERT_EQ(ret_size, ret.size());


    c1 = lc::geo::Coordinate(0,0);
    arc_ = lc::geo::Arc(c1, 200., PI, 2*PI);

    p1 = lc::geo::Coordinate(200,300);
    p2 = lc::geo::Coordinate(0,0);
    p3 = lc::geo::Coordinate(-200,300);

    auto bezier_3 = std::make_shared<lc::geo::Bezier>(lc::geo::Bezier(p1,p2,p3));

    ret = lc::maths::Intersection::bezierArc(bezier_3, arc_);
    ret_size = 0;
    ASSERT_EQ(ret_size, ret.size());

}

TEST(BEZIER_CUBIC, LINE) {
    auto c1 = lc::geo::Coordinate(-1000,0);
    auto c2 = lc::geo::Coordinate(1000,0);
    auto line_ = lc::geo::Vector(c1,c2);

    auto p1 = lc::geo::Coordinate(100,-500);
    auto p2 = lc::geo::Coordinate(300,1500);
    auto p3 = lc::geo::Coordinate(600,-1500);
    auto p4 = lc::geo::Coordinate(1000,500);

    auto ret_size = 3;
    auto bezier_ = std::make_shared<lc::geo::CubicBezier>(lc::geo::CubicBezier(p1,p2,p3,p4));

    ASSERT_EQ(ret_size, lc::maths::Intersection::bezierLine(bezier_, line_).size());


    c1 = lc::geo::Coordinate(-1000,0);
    c2 = lc::geo::Coordinate(1000,0);
    line_ = lc::geo::Vector(c1,c2);

    p1 = lc::geo::Coordinate(100,-500);
    p2 = lc::geo::Coordinate(300,500);
    p3 = lc::geo::Coordinate(600,-500);
    p4 = lc::geo::Coordinate(1000,500);

    ret_size = 1;

    auto bezier_2 = std::make_shared<lc::geo::CubicBezier>(lc::geo::CubicBezier(p1,p2,p3,p4));

    ASSERT_EQ(ret_size, lc::maths::Intersection::bezierLine(bezier_2, line_).size());

}

TEST(SPLINE, SPLINELINE) {
    using namespace lc;

    auto p1 = geo::Coordinate(87.74071358645254, -38.85660173114327);
    auto p2 = geo::Coordinate(206.8173963109239, 139.1317029728033);

    auto line = geo::Vector(p1,p2);
    std::vector<geo::Coordinate> cp = { {52.25, 57.25},
        {114.75, -4.5}, {174.5, 19.75}, {193.25, 77}, {239.75, 54}
    };

    auto degree = 2;
    auto spline_ = geo::Spline(cp, {}, {}, degree, false, 0, 0,0,0, 0,0,0, 0,0,0, static_cast<geo::Spline::splineflag>(1));

    auto expectedres = 1;
    auto result = lc::maths::Intersection::splineLine(spline_, line).size();

    ASSERT_EQ(result, expectedres);
}
