#include <gtest/gtest.h>
#include "painters/recordingadapter.h"
#include <cmath>
#include <stdexcept>

using namespace lc::viewer::render;

TEST(RecordingAdapter, CompletedReadbackLifetimeAndValidation) {
    RecordingAdapter painter;
    painter.new_device_size(2,1);
    try { painter.data(); FAIL() << "Unpublished readback was exposed"; }
    catch (const std::logic_error& error) { EXPECT_STREQ("readback-not-ready",error.what()); }
    Snapshot image;
    image.width=2; image.height=1; image.targetReady=true;
    image.rgba={1,2,3,4,5,6,7,8};
    painter.acceptSnapshot(image);
    auto* bytes=painter.data();
    ASSERT_NE(nullptr,bytes);
    EXPECT_EQ(5,bytes[4]);
    image.rgba.pop_back();
    EXPECT_THROW(painter.acceptSnapshot(image),std::invalid_argument);
    EXPECT_EQ(bytes,painter.data());
    painter.new_device_size(2,1);
    EXPECT_EQ(bytes,painter.data());
    painter.new_device_size(1,1);
    EXPECT_EQ(nullptr,painter.completedSnapshot());
    EXPECT_THROW(painter.data(),std::logic_error);
    image.width=1; image.rgba.resize(4);
    painter.acceptSnapshot(std::move(image));
    EXPECT_EQ(1,painter.data()[0]);
}

TEST(RecordingAdapter, PaintOrderAndStateAreRetained) {
    RecordingAdapter p;
    p.new_device_size(80,60);
    p.clear(.8,.4,.2,.5);
    p.source_rgba(1,0,0,.5);
    p.rectangle(2,3,12,9); p.fill();
    p.save(); p.translate(20,10); p.scale(2);
    p.source_rgb(0,1,0); p.line_width(2);
    p.move_to(0,0); p.line_to(8,0); p.stroke(); p.restore();
    const auto& commands = p.recorder().commands();
    ASSERT_EQ(2u,commands.size());
    EXPECT_EQ(PaintOperation::Fill,commands[0].operation);
    EXPECT_EQ(PaintOperation::Stroke,commands[1].operation);
    EXPECT_DOUBLE_EQ(20,commands[1].path[0].point.x);
    EXPECT_DOUBLE_EQ(36,commands[1].path[1].point.x);
    EXPECT_DOUBLE_EQ(1,commands[1].state.rgba[1]);
    const auto frame = p.prepareFrame();
    ASSERT_EQ(2u,frame.draws.size());
    EXPECT_FLOAT_EQ(.4f,frame.clear[0]); EXPECT_FLOAT_EQ(.5f,frame.clear[3]);
    EXPECT_EQ(frame.vertices.size(),p.prepareFrame().vertices.size());
    p.clear(0,0,0); EXPECT_TRUE(p.prepareFrame().draws.empty());
}

TEST(RecordingAdapter, TransformAndGradientSnapshots) {
    RecordingAdapter p; p.new_device_size(100,100);
    p.translate(10,20); p.scale(2); p.rotate(3.14159265358979323846/2);
    double x=3,y=4; p.user_to_device(&x,&y);
    EXPECT_NEAR(2,x,1e-12); EXPECT_NEAR(26,y,1e-12);
    p.device_to_user(&x,&y); EXPECT_NEAR(3,x,1e-12); EXPECT_NEAR(4,y,1e-12);
    p.reset_transformations();
    const auto id = p.pattern_create_linear(0,0,20,0);
    p.pattern_add_color_stop_rgba(id,0,1,0,0,1);
    p.pattern_add_color_stop_rgba(id,1,0,0,1,1);
    p.set_pattern_source(id); p.save(); p.source_rgb(0,1,0); p.restore();
    p.rectangle(1,1,10,10); p.fill();
    p.pattern_destroy(id);
    ASSERT_EQ(1u,p.prepareFrame().draws.size());
    EXPECT_THROW(p.set_pattern_source(id),std::invalid_argument);
}

TEST(RecordingAdapter, ClearAndUnsupportedOperationsFailSafely) {
    RecordingAdapter p; p.new_device_size(20,20);
    p.point(4,5,2,true);
    EXPECT_THROW(p.clear(2,0,0),std::invalid_argument);
    EXPECT_THROW(p.restore(),std::invalid_argument);
    EXPECT_THROW(p.text("x"),std::logic_error);
    EXPECT_THROW(p.image_create("x"),std::logic_error);
    EXPECT_THROW(p.set_dash(nullptr,1,0,false),std::invalid_argument);
    EXPECT_EQ(1u,p.prepareFrame().draws.size());
}

TEST(RecordingAdapter, ImageResolverRetainsPlacementAndOrderAfterDestroy) {
    auto pixels = std::make_shared<ImagePixels>();
    pixels->width=2; pixels->height=3; pixels->rgba.resize(24,0);
    int loads=0;
    RecordingAdapter p([&](const std::string& name) -> std::shared_ptr<const ImagePixels> {
        ++loads; return name == "ok" ? pixels : nullptr;
    });
    p.new_device_size(50,50);
    EXPECT_EQ(-1,p.image_create("missing"));
    const long id=p.image_create("ok"); EXPECT_EQ(id,p.image_create("ok")); EXPECT_EQ(2,loads);
    p.rectangle(1,1,4,4); p.fill(); p.translate(2,3);
    p.image(id,2,0,0,2,4,5); p.image_destroy(id);
    p.source_rgb(1,0,0); p.rectangle(20,20,4,4); p.fill();
    const auto frame=p.prepareFrame();
    ASSERT_EQ(3u,frame.draws.size()); EXPECT_EQ(DrawSource::Image,frame.draws[1].source);
    EXPECT_FLOAT_EQ(6,frame.imageVertices[0].x); EXPECT_FLOAT_EQ(14,frame.imageVertices[0].y);
    EXPECT_THROW(p.image(id,1,0,0,1,0,0),std::invalid_argument);
}
