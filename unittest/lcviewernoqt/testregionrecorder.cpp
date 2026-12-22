#include <gtest/gtest.h>
#include "painters/regiongeometry.h"
#include "painters/regiongradient.h"
#include "painters/regionhatch.h"
#include "painters/pathhatchtile.h"
#include "painters/pathfill.h"
#include "painters/pathrecorder.h"
#include "painters/recordingadapter.h"
#include "painters/strokecoverage_p.h"
#include "drawitems/lcvhatch.h"
#include "drawitems/lcvinsert.h"
#include "cad/builders/insert.h"
#include "cad/storage/documentimpl.h"
#include "cad/storage/storagemanagerimpl.h"
#include "cad/meta/block.h"
#include "lcdrawoptions.h"
#include "cad/geometry/georegion.h"
#include "cad/primitive/circle.h"
#include "cad/primitive/point.h"
#include "cad/primitive/image.h"
#include "drawitems/lcimage.h"
#include "drawitems/lcvspline.h"
#include "drawitems/lclwpolyline.h"
#include "cad/primitive/lwpolyline.h"
#include "cad/objects/pattern.h"
#include <boost/multiprecision/cpp_bin_float.hpp>
#include <cmath>
#include <limits>

namespace {
using namespace lc::viewer::render;
using Entity=lc::entity::CADEntity_CSPtr;
using Coordinate=lc::geo::Coordinate;
Entity line(Coordinate a,Coordinate b) {return std::make_shared<lc::entity::Line>(a,b,nullptr);}
std::vector<Entity> box(double x=0,double y=0,double w=10,double h=10,bool reverse=false) {
    std::vector<Coordinate> p{{x,y},{x+w,y},{x+w,y+h},{x,y+h}};std::vector<Entity> out;
    for (unsigned i=0;i<4;++i) out.push_back(reverse?line(p[(4-i)%4],p[(3-i)%4]):line(p[i],p[(i+1)%4]));return out;
}
lc::geo::Region region(std::vector<Entity> edges=box()) {return lc::geo::Region(std::move(edges));}
double area(const PreparedFill& p) {
    double a=0;for (const auto& t:p.triangles) a+=((t[1].x-t[0].x)*(t[2].y-t[0].y)-(t[1].y-t[0].y)*(t[2].x-t[0].x))/2;return a;
}
int orient(Point a,Point b,Point c) {
    using Big=boost::multiprecision::number<boost::multiprecision::cpp_bin_float<100>>;
    const Big v=(Big(b.x)-Big(a.x))*(Big(c.y)-Big(a.y))-(Big(b.y)-Big(a.y))*(Big(c.x)-Big(a.x));return v>0?1:(v<0?-1:0);
}
template<class Mesh> bool covers(const Mesh& p,Point q) {
    for (const auto& t:p.triangles) if (orient(t[0],t[1],q)>=0 && orient(t[1],t[2],q)>=0 && orient(t[2],t[0],q)>=0) return true;return false;
}
template<class Call> std::string error(Call call) {
    try {call();} catch (const std::invalid_argument& e) {return e.what();}ADD_FAILURE()<<"Expected an atomic diagnostic";return {};
}
lc::entity::Spline_CSPtr spline(unsigned degree,std::vector<Coordinate> points) {
    lc::builder::SplineBuilder b;b.setLayer(std::make_shared<lc::meta::Layer>("region"));b.setDegree(degree);b.setClosed(false);
    b.setFlags(lc::geo::Spline::PLANAR);b.setControlPoints(points);return b.build();
}
HatchTile pattern(PaintState state={}) {
    lc::objects::Pattern p;p.boundingBox=lc::geo::Area({0,0},{10,10});p.entities={line({2,2},{8,2})};return recordHatchTile(p,state);
}
}
TEST(RecordingAdapterRegionTest, CadFillPreservesPathAndPaintOrderAtPhysicalScale) {
    auto r=region(box(2,3,12,10));r.addLoop(lc::geo::Loop(box(5,6,4,3)));
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(80,80);
    painter.translate(10,30);painter.scale(2);
    painter.source_rgba(.2,.4,.6,.5);
    painter.move_to(1,2);painter.line_to(3,4);
    ASSERT_NO_THROW(painter.fillRegion(r));
    ASSERT_EQ(2u,painter.recorder().path().size());
    ASSERT_EQ(1u,painter.recorder().commands().size());
    const auto& command=painter.recorder().commands()[0];
    EXPECT_EQ(PaintOperation::Fill,command.operation);
    const auto fill=prepareFill(command,FillRule::EvenOdd,{},command.inputPositionBound);
    EXPECT_TRUE(covers(fill,{16,22})); // CAD (3,4)
    EXPECT_FALSE(covers(fill,{24,16})); // CAD (7,7), in the hole
    EXPECT_DOUBLE_EQ(.5,fill.state.rgba[3]);
    painter.stroke();
    ASSERT_EQ(2u,painter.recorder().commands().size());
    for (double ratio:{1.,1.25,2.}) {
        const auto frame=painter.prepareFrame(ratio);
        ASSERT_EQ(2u,frame.draws.size());
        EXPECT_EQ(int(80*ratio),frame.width);
        EXPECT_TRUE(frame.draws[0].hasBoundaryCoverage());
    }
}
TEST(RecordingAdapterRegionTest, InvalidRegionDoesNotChangePendingPathOrCommands) {
    auto bad=region({line({0,0},{5,0}),line({6,0},{0,0})});
    RecordingAdapter painter;
    painter.new_device_size(20,20);painter.move_to(1,1);painter.line_to(3,1);
    EXPECT_EQ("disconnected-region-loop",error([&]{painter.fillRegion(bad);}));
    EXPECT_TRUE(painter.recorder().commands().empty());
    EXPECT_EQ(2u,painter.recorder().path().size());
    EXPECT_NO_THROW(painter.fillRegion(region()));
    painter.stroke();EXPECT_EQ(2u,painter.prepareFrame().draws.size());
}
TEST(RecordingAdapterRegionTest, MissingCadImageReportsFailureBeforeDrawingOutline) {
    auto image=std::make_shared<lc::entity::Image>("missing.png",Coordinate{0,0},
        Coordinate{1,0},Coordinate{0,1},10,10,50,50,0,std::make_shared<lc::meta::Layer>());
    RecordingAdapter painter([](const std::string&)->std::shared_ptr<const ImagePixels> { return {}; },
                             RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(30,30);
    try {
        lc::viewer::LCImage(image).draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{30,30}));
        FAIL() << "Missing image must be reported";
    } catch (const std::runtime_error& e) {
        EXPECT_STREQ("image-unavailable: missing.png",e.what());
    }
    EXPECT_TRUE(painter.recorder().commands().empty());
}
TEST(RecordingAdapterRegionTest, CadPathsKeepOneStrokeAcrossSplineSpansAndPolylineBulges) {
    auto s=spline(3,{{0,0},{1,2},{2,3},{3,4},{4,3},{5,2},{6,0}});
    ASSERT_GT(s->bezierCount(),1u);
    auto poly=std::make_shared<lc::entity::LWPolyline>(
        std::vector<lc::entity::LWVertex2D>{{{0,0},1},{{4,0}},{{4,4}}},
        0,0,0,true,Coordinate{0,0,1},std::make_shared<lc::meta::Layer>("path"));
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(40,40);
    const double dash[]={3,2};painter.set_dash(dash,2,1,true);
    painter.move_to(20,20);painter.line_to(21,20);
    lc::viewer::LCVSpline(s).draw(painter,{},lc::geo::Area());
    lc::viewer::LCLWPolyline(poly).draw(painter,{},lc::geo::Area());
    const auto& commands=painter.recorder().commands();
    ASSERT_EQ(2u,commands.size());
    EXPECT_EQ(s->bezierCount()+1,commands[0].path.size());
    EXPECT_EQ(PathVerb::Move,commands[0].path.front().verb);
    for (std::size_t i=1;i<commands[0].path.size();++i)
        EXPECT_EQ(PathVerb::Cubic,commands[0].path[i].verb);
    EXPECT_EQ(PathVerb::Close,commands[1].path.back().verb);
    EXPECT_EQ(2u,painter.recorder().path().size());
    EXPECT_EQ(std::vector<double>({3,2}),commands[1].state.dash);
    EXPECT_NO_THROW(validateFrame(painter.prepareFrame()));
    painter.clear(0,0,0);painter.set_dash(nullptr,0,0,false);
    lc::viewer::LCLWPolyline(poly).draw(painter,{},lc::geo::Area());
    EXPECT_NO_THROW(validateFrame(painter.prepareFrame()));
}
TEST(RecordingAdapterRegionTest, StrokeCoverageUnionsOverlappingFacesAndBoundsWork) {
    PreparedStroke stroke;
    const auto square=[&](double x) {
        stroke.triangles.push_back({Point{x,0},Point{x+4,0},Point{x+4,4}});
        stroke.triangles.push_back({Point{x,0},Point{x+4,4},Point{x,4}});
    };
    square(0);square(2);
    const auto unioned=prepareStrokeCoverage(stroke);
    EXPECT_NEAR(24,area(unioned),1e-9);
    EXPECT_TRUE(covers(unioned,{3,2}));EXPECT_FALSE(covers(unioned,{7,2}));
    EXPECT_LE(unioned.positionBound,.25);
    PreparedStroke thin;
    thin.triangles.push_back({Point{0,0},Point{4,0},Point{2,1e-7}});
    const auto preserved=prepareStrokeCoverage(thin);
    EXPECT_GT(area(preserved),0);
    EXPECT_TRUE(covers(preserved,{2,0}));
    stroke.triangles.resize(4097);
    EXPECT_EQ("coverage-work-limit",error([&]{prepareStrokeCoverage(stroke);}));
}
TEST(RecordingAdapterRegionTest, CrossingStrokeSubpathsResolveAsOnePaint) {
    RecordingAdapter painter;
    painter.new_device_size(40,40);
    painter.source_rgba(1,0,0,.5);painter.line_width(4);
    painter.move_to(5,20);painter.line_to(35,20);
    painter.move_to(20,5);painter.line_to(20,35);painter.stroke();
    const auto frame=painter.prepareFrame();
    ASSERT_EQ(1u,frame.draws.size());
    EXPECT_TRUE(frame.draws.front().hasBoundaryCoverage());
    EXPECT_NO_THROW(validateFrame(frame));
}
TEST(RecordingAdapterRegionTest, SelfCrossingStrokeFallsBackToUnion) {
    RecordingAdapter painter;
    painter.new_device_size(40,40);
    painter.source_rgba(1,0,0,.5);painter.line_width(4);
    painter.move_to(5,5);painter.line_to(35,35);painter.line_to(5,35);painter.line_to(35,5);painter.stroke();
    const auto frame=painter.prepareFrame();
    ASSERT_EQ(1u,frame.draws.size());
    EXPECT_TRUE(frame.draws.front().hasBoundaryCoverage());
    EXPECT_NO_THROW(validateFrame(frame));
}
TEST(RecordingAdapterRegionTest, CrossingFillReportsTypedTopologyError) {
    PathCommand crossing;
    crossing.operation=PaintOperation::Fill;
    crossing.path={{PathVerb::Move,{0,0}},{PathVerb::Line,{10,10}},
                   {PathVerb::Line,{0,10}},{PathVerb::Line,{10,0}},
                   {PathVerb::Close,{0,0}}};
    EXPECT_THROW(prepareFill(crossing),UnsupportedFillTopology);
    crossing.path[1].point.x=std::numeric_limits<double>::infinity();
    try {
        prepareFill(crossing);
        FAIL() << "Expected invalid coordinates";
    } catch (const UnsupportedFillTopology&) {
        FAIL() << "Invalid coordinates must not trigger the topology fallback";
    } catch (const std::invalid_argument&) {}
}
TEST(RecordingAdapterRegionTest, ClosedClampedSplineRequiresAnExactProviderSeam) {
    lc::builder::SplineBuilder b;
    b.setLayer(std::make_shared<lc::meta::Layer>("closed"));b.setDegree(3);
    b.setClosed(true);b.setFlags(lc::geo::Spline::CLOSED);
    b.setControlPoints({{0,0},{3,5},{7,5},{10,0},{7,-5},{3,-5},{0,0}});
    auto closed=b.build();
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(30,30);painter.translate(5,15);
    lc::viewer::LCVSpline(closed).draw(painter,{},lc::geo::Area());
    ASSERT_EQ(1u,painter.recorder().commands().size());
    EXPECT_EQ(PathVerb::Close,painter.recorder().commands()[0].path.back().verb);
    EXPECT_NO_THROW(validateFrame(painter.prepareFrame()));
    b.setControlPoints({{0,0},{3,5},{7,5},{10,0}});
    auto open=b.build();
    EXPECT_EQ("disconnected-cad-spline",error([&]{painter.strokeCadPath(open);}));
    EXPECT_EQ(1u,painter.recorder().commands().size());
}
TEST(RecordingAdapterRegionTest, NonuniformSplineUsesItsStoredKnots) {
    lc::builder::SplineBuilder b;
    b.setLayer(std::make_shared<lc::meta::Layer>("knots"));b.setDegree(2);
    b.setFlags(lc::geo::Spline::PLANAR);
    b.setControlPoints({{0,0},{2,4},{4,4},{6,0}});
    b.setKnotPoints({0,0,0,.25,1,1,1});
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(30,30);painter.translate(5,15);
    lc::viewer::LCVSpline(b.build()).draw(painter,{},lc::geo::Area());
    ASSERT_EQ(1u,painter.recorder().commands().size());
    const auto& path=painter.recorder().commands()[0].path;
    ASSERT_EQ(3u,path.size());
    EXPECT_EQ(PathVerb::Quadratic,path[1].verb);
    EXPECT_NEAR(7.5,path[1].point.x,1e-12);EXPECT_NEAR(11,path[1].point.y,1e-12);
    EXPECT_NO_THROW(validateFrame(painter.prepareFrame()));
    b.setKnotPoints({0,0,0,0,1,1,1});
    EXPECT_EQ("unsupported-cad-spline",error([&]{painter.strokeCadPath(b.build());}));
    EXPECT_EQ(1u,painter.recorder().commands().size());
}
TEST(RecordingAdapterRegionTest, SolidHatchDrawableUsesCadBoundaryAndHoles) {
    auto hatch=std::make_shared<lc::entity::Hatch>(lc::meta::Layer_CSPtr{});
    auto r=region(box(2,3,12,10));r.addLoop(lc::geo::Loop(box(5,6,4,3)));
    hatch->setRegion(r);hatch->setSolid(1);
    lc::viewer::LCVHatch drawable(hatch);
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(40,40);painter.translate(0,20);
    drawable.draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{40,40}));
    ASSERT_EQ(1u,painter.recorder().commands().size());
    const auto& command=painter.recorder().commands()[0];
    auto fill=prepareFill(command,FillRule::EvenOdd,{},command.inputPositionBound);
    EXPECT_TRUE(covers(fill,{3,16}));EXPECT_FALSE(covers(fill,{7,13}));
    ASSERT_EQ(1u,painter.prepareFrame().draws.size());
}
TEST(RecordingAdapterRegionTest, PatternHatchPreservesOrderAndPhysicalScale) {
    auto hatch=std::make_shared<lc::entity::Hatch>(lc::meta::Layer_CSPtr{});
    auto r=region(box(0,0,30,30));r.addLoop(lc::geo::Loop(box(10,10,10,10)));
    lc::objects::Pattern p;p.boundingBox=lc::geo::Area({0,0},{10,10});p.entities={line({2,2},{8,2})};
    hatch->setRegion(r);hatch->setPattern(p);hatch->setSolid(0);hatch->setScale(1);hatch->setAngle(0);
    lc::viewer::LCVHatch drawable(hatch);
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(40,40);painter.translate(0,35);painter.disable_antialias();
    painter.line_width(2);painter.source_rgba(.2,.4,.6,.5);
    painter.move_to(1,1);painter.line_to(3,1);painter.stroke();
    painter.move_to(1,3);painter.line_to(3,3);
    drawable.draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{40,40}));
    EXPECT_EQ(2u,painter.recorder().path().size());painter.stroke();
    for (double ratio:{1.,1.25,2.}) {
        auto frame=painter.prepareFrame(ratio);ASSERT_EQ(3u,frame.draws.size());
        EXPECT_FALSE(frame.draws[0].hasStencilMask());EXPECT_TRUE(frame.draws[1].hasStencilMask());
        EXPECT_FALSE(frame.draws[2].hasStencilMask());EXPECT_EQ(int(40*ratio),frame.width);
        EXPECT_NO_THROW(validateFrame(frame));
    }
    painter.clear(0,0,0);EXPECT_TRUE(painter.prepareFrame().draws.empty());
}
TEST(RecordingAdapterRegionTest, PatternHatchAntialiasAndGradientSelection) {
    RecordingAdapter painter;lc::objects::Pattern p;p.boundingBox=lc::geo::Area({0,0},{10,10});
    p.entities={line({2,2},{8,2})};painter.new_device_size(30,30);
    EXPECT_TRUE(painter.hatchRegion(region(),p,1,0));
    auto frame=painter.prepareFrame();ASSERT_EQ(1u,frame.draws.size());
    EXPECT_FALSE(frame.draws[0].hasStencilMask());EXPECT_TRUE(frame.draws[0].hasBoundaryCoverage());
    EXPECT_NO_THROW(validateFrame(frame));
    painter.disable_antialias();const auto id=painter.pattern_create_linear(0,0,10,0);
    painter.pattern_add_color_stop_rgba(id,0,1,0,0,1);painter.pattern_add_color_stop_rgba(id,1,0,0,1,1);
    painter.set_pattern_source(id);EXPECT_FALSE(painter.hatchRegion(region(),p,1,0));
    EXPECT_EQ(1u,painter.recorder().commands().size());
}
TEST(RecordingAdapterRegionTest, PatternCacheTracksGeometryStyleAndViewWithLiveColor) {
    RecordingAdapter painter;
    painter.new_device_size(40,40);
    lc::objects::Pattern p;p.boundingBox=lc::geo::Area({0,0},{10,10});p.entities={line({2,2},{8,2})};
    auto frame=[&](double scale,double ratio,double red) {
        painter.clear(0,0,0);painter.source_rgb(red,0,0);
        painter.hatchRegion(region(),p,scale,0);return painter.prepareFrame(ratio);
    };
    const auto first=frame(1,1,1);
    const auto recolored=frame(1,1,.5);
    ASSERT_FALSE(first.vertices.empty());ASSERT_FALSE(recolored.vertices.empty());
    EXPECT_NE(first.vertices[0].r,recolored.vertices[0].r);
    EXPECT_EQ(1u,painter.geometryCacheStats().hits);
    frame(2,1,.5);frame(2,1.25,.5);
    EXPECT_EQ(3u,painter.geometryCacheStats().misses);
    p.entities={line({2,4},{8,4})};frame(2,1.25,.5);
    EXPECT_EQ(4u,painter.geometryCacheStats().misses);
}
TEST(RecordingAdapterRegionTest, NestedInsertsPreserveOffsetsAndRejectCycles) {
    auto doc=std::make_shared<lc::storage::DocumentImpl>(std::make_shared<lc::storage::StorageManagerImpl>());
    auto layer=doc->layerByName("0");
    auto a=std::make_shared<lc::meta::Block>("a",Coordinate{1,2});
    auto b=std::make_shared<lc::meta::Block>("b",Coordinate{3,4});
    auto insert=[&](const lc::meta::Block_CSPtr& target,Coordinate pos,lc::meta::Block_CSPtr owner={}) {
        lc::builder::InsertBuilder builder;
        builder.setDocument(doc);builder.setLayer(layer);builder.setDisplayBlock(target);
        builder.setCoordinate(pos);builder.setBlock(owner);return builder.build();
    };
    auto segment=std::make_shared<lc::entity::Line>(Coordinate{3,4},Coordinate{8,4},layer,nullptr,b);
    doc->insertEntity(segment);
    auto nested=insert(b,{5,6},a);doc->insertEntity(nested);
    auto root=insert(a,{11,12});
    {
        lc::viewer::LCVInsert drawable(root);
        RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
        painter.new_device_size(50,50);painter.translate(0,40);
        drawable.draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{50,50}));
        ASSERT_EQ(1u,painter.recorder().commands().size());
        const auto& path=painter.recorder().commands()[0].path;
        ASSERT_EQ(2u,path.size());
        EXPECT_DOUBLE_EQ(15,path[0].point.x);EXPECT_DOUBLE_EQ(24,path[0].point.y);
        EXPECT_DOUBLE_EQ(20,path[1].point.x);EXPECT_DOUBLE_EQ(24,path[1].point.y);
        auto cycle=insert(a,{0,0},b);doc->insertEntity(cycle);
        try {
            drawable.draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{50,50}));
            FAIL()<<"Expected cycle diagnostic";
        } catch (const std::runtime_error& e) { EXPECT_STREQ("cyclic-block-insert",e.what()); }
        doc->removeEntity(cycle);
        painter.clear(0,0,0);
        drawable.draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{50,50}));
        EXPECT_EQ(1u,painter.recorder().commands().size());
    }
    doc->removeEntity(nested);doc->removeEntity(segment);
}
TEST(RecordingAdapterRegionTest, NestedInsertsResolveBlockAndLayerStyles) {
    using namespace lc::meta;
    auto doc=std::make_shared<lc::storage::DocumentImpl>(std::make_shared<lc::storage::StorageManagerImpl>());
    auto zero=doc->layerByName("0");
    auto layer=std::make_shared<Layer>("red",MetaLineWidthByValue(3),lc::Color(255,0,0));
    auto a=std::make_shared<Block>("style-a",Coordinate{}), b=std::make_shared<Block>("style-b",Coordinate{});
    auto byBlock=MetaInfo::create();
    byBlock->add(std::make_shared<MetaColorByBlock>());
    byBlock->add(std::make_shared<MetaLineWidthByBlock>());
    byBlock->add(std::make_shared<DxfLinePatternByBlock>());
    auto explicitStyle=MetaInfo::create();
    explicitStyle->add(std::make_shared<MetaColorByValue>(0,255,0));
    explicitStyle->add(std::make_shared<MetaLineWidthByValue>(4));
    explicitStyle->add(std::make_shared<DxfLinePatternByValue>("dash","",std::vector<double>{5,-3},8));
    auto makeInsert=[&](Block_CSPtr target,Block_CSPtr owner,Layer_CSPtr l,MetaInfo_CSPtr style) {
        lc::builder::InsertBuilder builder;
        builder.setDocument(doc);builder.setDisplayBlock(target);builder.setBlock(owner);
        builder.setLayer(l);builder.setMetaInfo(style);builder.setCoordinate({0,0});return builder.build();
    };
    auto inherited=std::make_shared<lc::entity::Line>(Coordinate{1,1},Coordinate{8,1},zero,byBlock,b);
    auto onZero=std::make_shared<lc::entity::Line>(Coordinate{1,3},Coordinate{8,3},zero,nullptr,b);
    auto nested=makeInsert(b,a,zero,byBlock);
    doc->insertEntity(inherited);doc->insertEntity(onZero);doc->insertEntity(nested);
    auto root=makeInsert(a,{},layer,explicitStyle);
    auto canvas=std::make_shared<lc::viewer::DocumentCanvas>(doc);
    RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
    painter.new_device_size(30,30);
    canvas->drawEntity(painter,std::make_shared<lc::viewer::LCVInsert>(root));
    const auto& commands=painter.recorder().commands();
    ASSERT_EQ(2u,commands.size());
    EXPECT_DOUBLE_EQ(0,commands[0].state.rgba[0]);EXPECT_DOUBLE_EQ(1,commands[0].state.rgba[1]);
    EXPECT_DOUBLE_EQ(6,commands[0].state.lineWidth);
    EXPECT_EQ(std::make_shared<DxfLinePatternByValue>("dash","",std::vector<double>{5,-3},8)->lcPattern(4),
              commands[0].state.dash);
    EXPECT_DOUBLE_EQ(1,commands[1].state.rgba[0]);EXPECT_DOUBLE_EQ(0,commands[1].state.rgba[1]);
    EXPECT_DOUBLE_EQ(4.5,commands[1].state.lineWidth);
    EXPECT_TRUE(commands[1].state.dash.empty());
    // ByBlock follows the root insert's layer even when the intermediate
    // insert has its own layer.
    auto other=std::make_shared<Layer>("other",MetaLineWidthByValue(7),lc::Color(0,0,255));
    auto layered=makeInsert(b,a,other,byBlock);
    doc->removeEntity(nested);doc->insertEntity(layered);
    auto rootLayer=makeInsert(a,{},layer,nullptr);
    painter.clear(0,0,0);
    canvas->drawEntity(painter,std::make_shared<lc::viewer::LCVInsert>(rootLayer));
    const auto& updated=painter.recorder().commands();
    ASSERT_EQ(2u,updated.size());
    EXPECT_DOUBLE_EQ(1,updated[0].state.rgba[0]);EXPECT_DOUBLE_EQ(0,updated[0].state.rgba[2]);
    EXPECT_DOUBLE_EQ(4.5,updated[0].state.lineWidth);
    EXPECT_DOUBLE_EQ(1,updated[1].state.rgba[2]);
    EXPECT_DOUBLE_EQ(10.5,updated[1].state.lineWidth);
    doc->removeEntity(layered);
    doc->removeEntity(nested);doc->removeEntity(onZero);doc->removeEntity(inherited);
}
TEST(RecordingAdapterRegionTest, SharedNestedBlocksHaveBoundedExactBounds) {
    auto doc=std::make_shared<lc::storage::DocumentImpl>(std::make_shared<lc::storage::StorageManagerImpl>());
    auto layer=doc->layerByName("0");
    auto block=std::make_shared<lc::meta::Block>("leaf",Coordinate{});
    auto segment=std::make_shared<lc::entity::Line>(Coordinate{0,0},Coordinate{1,1},layer,nullptr,block);
    doc->insertEntity(segment);
    std::vector<lc::entity::Insert_CSPtr> inserts;
    auto makeInsert=[&](const lc::meta::Block_CSPtr& target,Coordinate pos,lc::meta::Block_CSPtr owner={}) {
        lc::builder::InsertBuilder builder;
        builder.setDocument(doc);builder.setLayer(layer);builder.setDisplayBlock(target);
        builder.setCoordinate(pos);builder.setBlock(owner);return builder.build();
    };
    constexpr int depth=24;
    for (int i=0;i<depth;++i) {
        auto parent=std::make_shared<lc::meta::Block>("level"+std::to_string(i),Coordinate{});
        for (double x:{1.,2.}) {
            auto child=makeInsert(block,{x,0},parent);
            doc->insertEntity(child);inserts.push_back(child);
        }
        block=parent;
    }
    auto root=makeInsert(block,{10,20});
    const auto bounds=root->boundingBox();
    EXPECT_DOUBLE_EQ(10+depth,bounds.minP().x());
    EXPECT_DOUBLE_EQ(11+2*depth,bounds.maxP().x());
    EXPECT_DOUBLE_EQ(20,bounds.minP().y());EXPECT_DOUBLE_EQ(21,bounds.maxP().y());
    auto extra=std::make_shared<lc::entity::Line>(Coordinate{0,0},Coordinate{5,3},layer,nullptr,segment->block());
    doc->insertEntity(extra);
    EXPECT_DOUBLE_EQ(63,root->boundingBox().maxP().x());
    EXPECT_DOUBLE_EQ(23,root->boundingBox().maxP().y());
    doc->removeEntity(extra);
    EXPECT_DOUBLE_EQ(59,root->boundingBox().maxP().x());
    {
        lc::viewer::LCVInsert drawable(root);
        RecordingAdapter painter({},RecordingAdapter::Coordinates::Cad);
        try {
            drawable.draw(painter,lc::viewer::LcDrawOptions(),lc::geo::Area({0,0},{50,50}));
            FAIL()<<"Expected work limit diagnostic";
        } catch (const std::runtime_error& e) { EXPECT_STREQ("insert-work-limit",e.what()); }
        EXPECT_TRUE(painter.recorder().commands().empty());
    }
    root.reset();
    for (auto it=inserts.rbegin();it!=inserts.rend();++it) doc->removeEntity(*it);
    inserts.clear();doc->removeEntity(segment);
}
TEST(CpuRegionRecorderTest, ActualUnorderedAndReversedCadEdgesProduceOneOwnedContour) {
    auto edges=box();auto r=region({edges[0],line({0,10},{10,10}),edges[3],line({10,10},{10,0})});
    PaintState state;state.rgba={{.2,.4,.6,.5}};auto recorded=recordRegion(r,state);
    ASSERT_EQ(6u,recorded.boundary.path.size());EXPECT_EQ(PathVerb::Close,recorded.boundary.path.back().verb);
    EXPECT_DOUBLE_EQ(0,recorded.positionBound);EXPECT_EQ(PaintOperation::Fill,recorded.boundary.operation);
    r={};state.rgba[0]=1;EXPECT_DOUBLE_EQ(.2,recorded.boundary.state.rgba[0]);
    const auto filled=prepareFill(recorded.boundary,FillRule::EvenOdd,{},recorded.positionBound);
    EXPECT_DOUBLE_EQ(100,area(filled));EXPECT_TRUE(covers(filled,{5,5}));EXPECT_FALSE(covers(filled,{11,5}));
}
TEST(CpuRegionRecorderTest, FirstEdgeWindingIsPreservedForNestedAndDisconnectedCadLoops) {
    auto same=region();same.addLoop(lc::geo::Loop(box(2,2,6,6)));same.addLoop(lc::geo::Loop(box(20,0,5,5)));
    EXPECT_DOUBLE_EQ(89,area(prepareRegionFill(same)));EXPECT_DOUBLE_EQ(125,area(prepareRegionFill(same,{},FillRule::NonZero)));
    auto opposite=region();opposite.addLoop(lc::geo::Loop(box(2,2,6,6,true)));opposite.addLoop(lc::geo::Loop(box(20,0,5,5)));
    const auto f=prepareRegionFill(opposite,{},FillRule::NonZero);EXPECT_DOUBLE_EQ(89,area(f));
    EXPECT_FALSE(covers(f,{5,5}));EXPECT_TRUE(covers(f,{22,2}));
}
TEST(CpuRegionRecorderTest, RealArcsAndFullEllipsesKeepCurvesAndExplicitClosedSeams) {
    constexpr double pi=3.14159265358979323846;
    auto r=region({std::make_shared<lc::entity::Arc>(Coordinate{},2,0,pi,true,nullptr),line({-2,0},{2,0})});
    const auto captured=recordRegion(r);unsigned conics=0;for (const auto& e:captured.boundary.path) conics+=e.verb==PathVerb::Conic;
    EXPECT_EQ(2u,conics);const auto half=prepareRegionFill(r);EXPECT_NEAR(2*pi,area(half),.4);
    EXPECT_TRUE(covers(half,{0,1}));EXPECT_FALSE(covers(half,{0,-1}));
    auto full=region({std::make_shared<lc::entity::Ellipse>(Coordinate{},Coordinate{4,0},2,0,0,false,nullptr)});
    const auto f=prepareRegionFill(full);EXPECT_NEAR(8*pi,area(f),1);EXPECT_TRUE(covers(f,{0,0}));EXPECT_FALSE(covers(f,{4,2}));
    EXPECT_EQ(PathVerb::Close,recordRegion(full).boundary.path.back().verb);
}
TEST(CpuRegionRecorderTest, AnalyticEndpointClosureIsPanInvariantButRealGapsStillReject) {
    constexpr double pi=3.14159265358979323846,radius=1000;
    auto arc=std::make_shared<lc::entity::Arc>(Coordinate{},radius,0,pi,true,nullptr);
    const auto closed=region({arc,line({-radius,0},{radius,0})});
    const auto gap=region({arc,line({-radius+1e-7,0},{radius,0})});
    for (Transform linear:std::vector<Transform>{{},{-2,.25,0,.5,0,0,{}},{.5,0,0,.5,0,0,{}}}) {
        for (Point pan:{Point{},Point{1000,0},Point{-1000,17}}) {
            SCOPED_TRACE(::testing::Message()<<linear.xx<<","<<linear.xy<<","<<linear.yy<<" pan "<<pan.x<<","<<pan.y);
            PaintState state;state.transform=linear;state.transform.tx=pan.x;state.transform.ty=pan.y;
            RecordedRegion captured;ASSERT_NO_THROW(captured=recordRegion(closed,state));
            EXPECT_LE(captured.positionBound,1.0/64);EXPECT_EQ(PathVerb::Close,captured.boundary.path.back().verb);
            PreparedFill fill;ASSERT_NO_THROW(fill=prepareRegionFill(closed,state));
            const double determinant=std::abs(linear.xx*linear.yy-linear.xy*linear.yx);
            const double perimeter=(pi+2)*radius*(std::hypot(linear.xx,linear.yx)+std::hypot(linear.xy,linear.yy));
            EXPECT_NEAR(pi*radius*radius*determinant/2,area(fill),perimeter*fill.positionBound+pi*fill.positionBound*fill.positionBound);
            EXPECT_TRUE(covers(fill,state.transform.point({0,500})));EXPECT_FALSE(covers(fill,state.transform.point({0,-500})));
            auto saved=captured;EXPECT_EQ("disconnected-region-loop",error([&]{saved=recordRegion(gap,state);}));
            EXPECT_EQ(captured.boundary.path.size(),saved.boundary.path.size());
        }
    }
    // Joining remains independent of far camera placement as well. The wider
    // curve-preparation numeric domain is a separate certificate, not a reason
    // to relabel an analytic seam as a disconnected CAD loop.
    PaintState far;far.transform.tx=-1e6;far.transform.ty=1e6;
    EXPECT_NO_THROW(recordRegion(closed,far));
    EXPECT_EQ("disconnected-region-loop",error([&]{recordRegion(gap,far);}));
}
TEST(CpuRegionRecorderTest, BoundaryBulgesIgnoreStrokeDecorationWithoutEnablingPatternWidths) {
    auto p=std::make_shared<lc::entity::LWPolyline>(std::vector<lc::entity::LWVertex2D>{{{-2,0},1,2,3},{{2,0}},{{2,3}},{{-2,3}}},
        4,0,0,true,Coordinate{0,0,1},nullptr);
    auto r=region({p});const auto f=prepareRegionFill(r);EXPECT_NEAR(12+2*3.14159265358979323846,area(f),.5);
    EXPECT_TRUE(covers(f,{0,-1}));EXPECT_TRUE(covers(f,{0,2}));EXPECT_FALSE(covers(f,{3,0}));
    lc::objects::Pattern tile;tile.boundingBox=lc::geo::Area({-2,-2},{2,3});tile.entities={p};
    EXPECT_EQ("unsupported-hatch-width",error([&]{recordHatchTile(tile);}));
}
TEST(CpuRegionRecorderTest, EllipseAxesValidateBeforeAnyRegionBoundaryOrPreparedInkEscapes) {
    const double nan=std::numeric_limits<double>::quiet_NaN(),inf=std::numeric_limits<double>::infinity();
    const double tiny=std::numeric_limits<double>::denorm_min();
    auto ellipse=[](Coordinate axis,bool partial,bool reverse) {
        return std::make_shared<lc::entity::Ellipse>(Coordinate{},axis,2,0,partial?1.5707963267948966:0,reverse,nullptr);
    };
    const auto good=recordRegion(region());const auto ink=pattern();
    for (auto axis:std::vector<Coordinate>{{3,0,4},{3,0,-4},{3,0,tiny},{3,0,-tiny},
             {nan,0,0},{3,nan,0},{3,0,nan},{inf,0,0},{3,-inf,0},{3,0,inf},{3,0,-inf}}) {
        for (bool partial:{false,true}) for (bool reverse:{false,true}) {
            SCOPED_TRACE(::testing::Message()<<axis.x()<<","<<axis.y()<<","<<axis.z()<<" "<<partial<<" "<<reverse);
            auto malformed=region();malformed.addLoop(lc::geo::Loop({ellipse({3,4},false,false)}));
            // Inject malformed provider data without making the CAD bounding-box
            // constructor responsible for validating it before the adapter runs.
            auto& entities=const_cast<std::vector<Entity>&>(malformed.loopList()[1].entities());
            entities[0]=ellipse(axis,partial,reverse);auto saved=good;
            EXPECT_EQ("invalid-cad-coordinate",error([&]{saved=recordRegion(malformed);}));
            EXPECT_EQ(good.boundary.path.size(),saved.boundary.path.size());
            EXPECT_EQ("invalid-cad-coordinate",error([&]{prepareRegionFill(malformed);}));
            EXPECT_EQ("invalid-cad-coordinate",error([&]{prepareRegionHatch(malformed,ink);}));
        }
    }
    PaintState state;state.transform={-1,.25,0,2,7,11,{}};
    for (double z:{0.,-0.}) for (bool partial:{false,true}) for (bool reverse:{false,true}) {
        std::vector<Entity> edges{ellipse({3,4,z},partial,reverse)};
        if (partial) edges.push_back(line({-1.6,1.2},{3,4}));
        const auto out=recordRegion(region(edges),state);ASSERT_FALSE(out.boundary.path.empty());
        EXPECT_NEAR(5,out.boundary.path.front().point.x,1e-12);EXPECT_NEAR(19,out.boundary.path.front().point.y,1e-12);
        EXPECT_EQ(PathVerb::Close,out.boundary.path.back().verb);
        if (!partial) {
            const auto fill=prepareRegionFill(region(edges),state);EXPECT_NEAR(20*3.14159265358979323846,area(fill),2);
            EXPECT_TRUE(covers(fill,{7,11}));EXPECT_FALSE(covers(fill,{50,50}));
        }
    }
    EXPECT_DOUBLE_EQ(100,area(prepareRegionFill(region())));
}
TEST(CpuRegionRecorderTest, ReversedQuadraticAndCubicSplineEdgesSwapControlsNotTheirShapes) {
    for (unsigned degree:{2u,3u}) {
        auto s=degree==2?spline(2,{{0,0},{3,4},{6,0}}):spline(3,{{0,0},{2,3},{4,3},{6,0}});
        auto r=region({line({0,0},{6,0}),s});const auto c=recordRegion(r);
        ASSERT_EQ(4u,c.boundary.path.size());const auto& curve=c.boundary.path[2];
        EXPECT_EQ(degree==2?PathVerb::Quadratic:PathVerb::Cubic,curve.verb);EXPECT_DOUBLE_EQ(0,curve.point.x);
        EXPECT_DOUBLE_EQ(degree==2?3:4,curve.control1.x);if (degree==3) EXPECT_DOUBLE_EQ(2,curve.control2.x);
        const auto f=prepareRegionFill(r);EXPECT_NEAR(degree==2?8:9,area(f),.7);EXPECT_TRUE(covers(f,{3,1}));
    }
}
TEST(CpuRegionRecorderTest, MultipleCurrentSplineProviderSpansAreStitchedWithoutConnectorLines) {
    auto s=spline(3,{{0,0},{1,2},{2,3},{3,4},{4,3},{5,2},{6,0}});ASSERT_GT(s->bezierCount(),1u);
    const auto a=s->bezierAt(0)->getCP().front(),b=s->bezierAt(s->bezierCount()-1)->getCP().back();
    const auto captured=recordRegion(region({s,line(b,a)}));unsigned moves=0,cubics=0;
    for (const auto& e:captured.boundary.path) {moves+=e.verb==PathVerb::Move;cubics+=e.verb==PathVerb::Cubic;}
    EXPECT_EQ(1u,moves);EXPECT_EQ(s->bezierCount(),cubics);EXPECT_EQ(PathVerb::Close,captured.boundary.path.back().verb);
    EXPECT_FALSE(prepareFill(captured.boundary,FillRule::EvenOdd,{},captured.positionBound).triangles.empty());
}
TEST(CpuRegionRecorderTest, RoundoffOnlyJoinsAreCertifiedAndPassedIntoFillAndHatchPreparation) {
    auto r=region({line({0,0},{10,0}),line({10+1e-13,0},{10,10}),line({10,10},{0,0})});const auto input=recordRegion(r);
    EXPECT_GT(input.positionBound,0);EXPECT_LE(input.positionBound,1.0/64);
    const auto raw=prepareFill(input.boundary);const auto f=prepareRegionFill(r);
    EXPECT_NEAR(50,area(f),1e-10);EXPECT_GE(f.positionBound,raw.positionBound+input.positionBound);
    const auto rawHatch=prepareTiledHatch(input.boundary,pattern());const auto h=prepareRegionHatch(r,pattern());
    EXPECT_GE(h.mask.positionBound,rawHatch.mask.positionBound+input.positionBound);EXPECT_LE(h.positionBound,.25);
    RegionLimits exact;exact.joinError=0;EXPECT_EQ("disconnected-region-loop",error([&]{recordRegion(r,{},exact);}));
}
TEST(CpuRegionRecorderTest, SourceBoundaryErrorParticipatesInTopologyClearanceNotJustOutputMetadata) {
    PathRecorder r;r.rectangle({0,0},10,10);r.rectangle({10.001,0},10,10);r.fill();const auto c=r.commands()[0];
    EXPECT_FALSE(prepareFill(c).triangles.empty());EXPECT_EQ("precision-limit",error([&]{prepareFill(c,FillRule::EvenOdd,{},.01);}));
    RecordedRegion captured;captured.boundary=c;captured.positionBound=.01;
    EXPECT_EQ("precision-limit",error([&]{prepareRegionFill(captured);}));
    EXPECT_EQ("precision-limit",error([&]{prepareRegionHatch(captured,pattern());}));
    for (double bound:{-.01,.02,std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_EQ("invalid-boundary-error",error([&]{prepareFill(c,FillRule::EvenOdd,{},bound);}));
        EXPECT_EQ("invalid-boundary-error",error([&]{prepareTiledHatch(c,pattern(),1,0,FillRule::EvenOdd,{}, {},bound);}));
    }
}
TEST(CpuRegionRecorderTest, RealGapsBranchesAndMultipleCyclesInOneLoopNeverCreateInventedBridges) {
    auto gap=region({line({0,0},{10,0}),line({10+1e-7,0},{10,10}),line({10,10},{0,0})});
    EXPECT_EQ("disconnected-region-loop",error([&]{recordRegion(gap);}));
    auto edges=box();edges.push_back(line({10,0},{20,0}));EXPECT_EQ("ambiguous-region-loop",error([&]{recordRegion(region(edges));}));
    edges=box();const auto second=box(20,0);edges.insert(edges.end(),second.begin(),second.end());
    EXPECT_EQ("disconnected-region-loop",error([&]{recordRegion(region(edges));}));
}
TEST(CpuRegionRecorderTest, CrossingAndTouchingCadLoopsReachTheExistingFailClosedTopologyChecks) {
    auto cross=region({line({0,0},{10,10}),line({10,10},{0,10}),line({0,10},{10,0}),line({10,0},{0,0})});
    EXPECT_NO_THROW(recordRegion(cross));EXPECT_EQ("unsupported-fill-topology",error([&]{prepareRegionFill(cross);}));
    auto touch=region();touch.addLoop(lc::geo::Loop(box(10,0)));EXPECT_EQ("unsupported-fill-topology",error([&]{prepareRegionFill(touch);}));
}
TEST(CpuRegionRecorderTest, LargeOriginsAffineReflectionsAndPixelScaleApplyOnceBeforePreparation) {
    auto r=region(box(1e12,-1e12,4,4));PaintState state;state.transform={-2,.5,.25,3,10,20,{1e12,-1e12}};
    const auto input=recordRegion(r,state);EXPECT_DOUBLE_EQ(10,input.boundary.path[0].point.x);EXPECT_DOUBLE_EQ(20,input.boundary.path[0].point.y);
    const auto f=prepareRegionFill(r,state,FillRule::NonZero);EXPECT_DOUBLE_EQ(98,area(f));
    EXPECT_TRUE(covers(f,{7,26.5}));EXPECT_FALSE(covers(f,{33,33}));EXPECT_LE(f.positionBound,1.0/8);
}
TEST(CpuRegionRecorderTest, EndToEndCadRegionAndFinitePatternKeepHoleMaskDashPhaseAndInheritedPaint) {
    auto r=region(box(0,0,30,10));r.addLoop(lc::geo::Loop(box(10,1,10,8)));
    PaintState state;state.transform.xx=state.transform.yy=2;state.dash={2,2};state.rgba={{.2,.3,.4,.5}};
    const auto h=prepareRegionHatch(r,pattern(state));EXPECT_TRUE(covers(h.mask,{6,4}));EXPECT_TRUE(covers(h.ink,{6,4}));
    EXPECT_FALSE(covers(h.ink,{10,4}));EXPECT_TRUE(covers(h.ink,{26,4}));EXPECT_FALSE(covers(h.mask,{26,4}));
    EXPECT_EQ(state.rgba,h.ink.state.rgba);EXPECT_EQ(StrokeCoverage::UnionBeforeOver,h.ink.coverage);EXPECT_LE(h.positionBound,.25);
}
TEST(CpuRegionRecorderTest, RecordedRegionPreparationPreservesCertificatesBudgetsAndIndependentTileState) {
    const auto r=region({line({0,0},{10,0}),line({10+1e-13,0},{10,10}),line({10,10},{0,0})});
    PaintState state;state.rgba={{.2,.4,.6,.5}};const auto input=recordRegion(r,state);ASSERT_GT(input.visited,0u);ASSERT_GT(input.positionBound,0);
    const auto tile=pattern(state);const auto fill=prepareRegionFill(input),directFill=prepareRegionFill(r,state);
    EXPECT_DOUBLE_EQ(area(directFill),area(fill));EXPECT_DOUBLE_EQ(directFill.positionBound,fill.positionBound);
    EXPECT_EQ(directFill.visited,fill.visited);EXPECT_EQ(directFill.triangles.size(),fill.triangles.size());
    const auto hatch=prepareRegionHatch(input,tile),directHatch=prepareRegionHatch(r,tile);
    EXPECT_DOUBLE_EQ(directHatch.mask.positionBound,hatch.mask.positionBound);EXPECT_EQ(directHatch.visited,hatch.visited);
    EXPECT_EQ(directHatch.mask.visited,hatch.mask.visited);EXPECT_EQ(directHatch.ink.triangles.size(),hatch.ink.triangles.size());
    EXPECT_TRUE(covers(hatch.mask,{5,2}));EXPECT_EQ(state.rgba,hatch.mask.state.rgba);

    FillLimits fillLimit;fillLimit.work=fill.visited;
    EXPECT_EQ(fill.visited,prepareRegionFill(input,FillRule::EvenOdd,fillLimit).visited);
    --fillLimit.work;auto savedFill=fill;
    EXPECT_FALSE(error([&]{savedFill=prepareRegionFill(input,FillRule::EvenOdd,fillLimit);}).empty());
    EXPECT_EQ(fill.triangles.size(),savedFill.triangles.size());EXPECT_EQ(fill.visited,savedFill.visited);
    fillLimit.work=input.visited-1;
    EXPECT_EQ("region-work-limit",error([&]{savedFill=prepareRegionFill(input,FillRule::EvenOdd,fillLimit);}));
    TiledHatchLimits hatchLimit;hatchLimit.geometry.work=hatch.visited;
    EXPECT_EQ(hatch.visited,prepareRegionHatch(input,tile,1,0,FillRule::EvenOdd,{},hatchLimit).visited);
    --hatchLimit.geometry.work;auto savedHatch=hatch;
    EXPECT_FALSE(error([&]{savedHatch=prepareRegionHatch(input,tile,1,0,FillRule::EvenOdd,{},hatchLimit);}).empty());
    EXPECT_EQ(hatch.ink.triangles.size(),savedHatch.ink.triangles.size());EXPECT_EQ(hatch.visited,savedHatch.visited);
    hatchLimit.geometry.work=input.visited-1;
    EXPECT_EQ("region-work-limit",error([&]{savedHatch=prepareRegionHatch(input,tile,1,0,FillRule::EvenOdd,{},hatchLimit);}));

    fillLimit={};fillLimit.work=4*MaxFrameElements+1;
    EXPECT_EQ("invalid-limits",error([&]{prepareRegionFill(input,FillRule::EvenOdd,fillLimit);}));
    hatchLimit={};hatchLimit.geometry.vertices=MaxFrameElements+1;
    EXPECT_EQ("invalid-limits",error([&]{prepareRegionHatch(input,tile,1,0,FillRule::EvenOdd,{},hatchLimit);}));
    for (double bound:{-.01,.02,std::numeric_limits<double>::quiet_NaN()}) {
        auto corrupt=input;corrupt.positionBound=bound;
        EXPECT_EQ("invalid-boundary-error",error([&]{prepareRegionFill(corrupt);}));
        EXPECT_EQ("invalid-boundary-error",error([&]{prepareRegionHatch(corrupt,tile);}));
    }

    PaintState other=state;other.transform.tx=3;other.rgba={{.8,.3,.1,1}};const auto otherTile=pattern(other);
    const auto separate=prepareRegionHatch(input,otherTile);
    const auto raw=prepareTiledHatch(input.boundary,otherTile,1,0,FillRule::EvenOdd,{}, {},input.positionBound);
    EXPECT_EQ(state.rgba,separate.mask.state.rgba);EXPECT_EQ(other.rgba,separate.ink.state.rgba);
    EXPECT_DOUBLE_EQ(raw.mask.positionBound,separate.mask.positionBound);EXPECT_EQ(raw.visited+input.visited,separate.visited);
    EXPECT_EQ(raw.ink.triangles.size(),separate.ink.triangles.size());
}
TEST(CpuRegionRecorderTest, GlobalRecordingAndPreparationWorkCapsFailAtomicallyAndRecover) {
    auto r=region();const auto input=recordRegion(r);RecordedRegion saved=input;RegionLimits l;l.work=input.visited-1;
    EXPECT_EQ("region-work-limit",error([&]{saved=recordRegion(r,{},l);}));EXPECT_EQ(input.boundary.path.size(),saved.boundary.path.size());
    l={};l.work=input.visited;EXPECT_EQ(input.visited,recordRegion(r,{},l).visited);
    l={};l.recording.elements=7;EXPECT_EQ("vertex-limit",error([&]{recordRegion(r,{},l);}));
    l={};l.recording.commands=0;EXPECT_EQ("command-limit",error([&]{recordRegion(r,{},l);}));
    const auto f=prepareRegionFill(r);FillLimits fill;fill.work=f.visited;EXPECT_DOUBLE_EQ(100,area(prepareRegionFill(r,{},FillRule::EvenOdd,fill)));
    --fill.work;EXPECT_FALSE(error([&]{prepareRegionFill(r,{},FillRule::EvenOdd,fill);}).empty());
    const auto h=prepareRegionHatch(r,pattern());TiledHatchLimits hatch;hatch.geometry.work=h.visited;
    EXPECT_EQ(h.visited,prepareRegionHatch(r,pattern(),1,0,FillRule::EvenOdd,{},hatch).visited);--hatch.geometry.work;
    EXPECT_FALSE(error([&]{prepareRegionHatch(r,pattern(),1,0,FillRule::EvenOdd,{},hatch);}).empty());
}
TEST(CpuRegionRecorderTest, InvalidNullUnsupportedNonplanarAndDegenerateInputsDoNotDisappear) {
    auto r=region();auto& entities=const_cast<std::vector<Entity>&>(r.loopList()[0].entities());entities[0]=nullptr;
    EXPECT_EQ("invalid-cad-entity",error([&]{recordRegion(r);}));
    EXPECT_EQ("unsupported-region-entity",error([&]{recordRegion(region({std::make_shared<lc::entity::Point>(Coordinate{},nullptr)}));}));
    EXPECT_EQ("invalid-cad-coordinate",error([&]{recordRegion(region({line({0,0,1},{1,1,1})}));}));
    EXPECT_EQ("invalid-region-loop",error([&]{recordRegion(region({line({0,0},{0,0})}));}));
    RegionLimits l;l.joinError=.02;EXPECT_EQ("invalid-limits",error([&]{recordRegion(region(),{},l);}));
}
TEST(CpuRegionRecorderTest, EmptyDxfLoopsAreSkippedWithoutDroppingTheOtherLoops) {
    // Master's DXF import keeps a hatch loop whose edges were all skipped.
    lc::geo::Region r;r.addLoop(lc::geo::Loop({}));
    EXPECT_TRUE(recordRegion(r).boundary.path.empty());EXPECT_TRUE(prepareRegionFill(r).triangles.empty());
    r.addLoop(lc::geo::Loop(box()));r.addLoop(lc::geo::Loop({}));
    const auto recorded=recordRegion(r);ASSERT_EQ(6u,recorded.boundary.path.size());
    EXPECT_EQ(PathVerb::Close,recorded.boundary.path.back().verb);
    const auto filled=prepareRegionFill(r);EXPECT_DOUBLE_EQ(100,area(filled));EXPECT_TRUE(covers(filled,{5,5}));
}
TEST(CpuRegionRecorderTest, EmptyRegionsValidatePaintAndGradientSnapshotsStayOwned) {
    lc::geo::Region empty;EXPECT_TRUE(recordRegion(empty).boundary.path.empty());EXPECT_TRUE(prepareRegionFill(empty).triangles.empty());
    EXPECT_TRUE(prepareRegionHatch(empty,pattern()).ink.triangles.empty());PaintState bad;bad.rgba[0]=2;
    EXPECT_EQ("invalid-color",error([&]{recordRegion(empty,bad);}));
    LinearGradient g;g.end={10,0};g.stops={{0,{{1,0,0,1}}},{1,{{0,0,1,1}}}};
    const auto f=prepareRegionGradientFill(region(),g);g.stops.clear();
    EXPECT_FALSE(f.fill.triangles.empty());EXPECT_EQ((std::array<double,4>{{.5,0,.5,1}}),sampleGradient(f.gradient,{5,5}));
}
TEST(CpuRegionRecorderTest, RegionGradientPreparationChargesRecordingAndFillWorkTogether) {
    LinearGradient gradient;gradient.end={10,0};gradient.stops={{0,{{1,0,0,1}}},{1,{{0,0,1,1}}}};
    const auto regionPath=recordRegion(region());const auto prepared=prepareRegionGradientFill(regionPath,gradient);
    const auto direct=prepareRegionGradientFill(region(),gradient);
    ASSERT_FALSE(prepared.fill.triangles.empty());EXPECT_GE(prepared.fill.visited,regionPath.visited);
    EXPECT_EQ(prepared.fill.visited,direct.fill.visited);
    FillLimits exact;exact.work=direct.fill.visited;
    EXPECT_EQ(direct.fill.visited,prepareRegionGradientFill(region(),gradient,{},FillRule::EvenOdd,exact).fill.visited);
    --exact.work;
    EXPECT_EQ("fill-work-limit",error([&]{prepareRegionGradientFill(region(),gradient,{},FillRule::EvenOdd,exact);}));
    FillLimits limits;limits.work=prepared.fill.visited-1;
    EXPECT_EQ("fill-work-limit",error([&]{prepareRegionGradientFill(regionPath,gradient,FillRule::EvenOdd,limits);}));
}
