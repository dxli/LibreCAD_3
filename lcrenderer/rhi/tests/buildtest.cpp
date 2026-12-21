#include "nativefixture.h"
#include "choiceapi.h"
#include "executor_p.h"
#include "shader_p.h"
#include "device_p.h"
#include "widgetrenderer.h"
#include "fontface_p.h"
#include "textpainter_p.h"
#include "imageasset_p.h"
#include "faults_p.h"
#include "painters/pathrecorder.h"
#include "painters/pathfill.h"
#include "painters/pathgradient.h"
#include "painters/pathhatchtile.h"
#include "painters/pathstroke.h"
#include "painters/pathantialias.h"
#include "painters/pathframe.h"
#include "painters/recordingadapter.h"
#include <QBuffer>
#include <QtGui/private/qshaderdescription_p.h>
#include <future>

namespace {
using lc::rhi::Api;
using lc::viewer::render::Frame;
using lc::viewer::render::Snapshot;
using lc::viewer::render::Coverage;
using lc::viewer::render::DrawSource;
using namespace lc::rhi::test;
Frame ordinary(int width = 65, int height = 49) {
    Frame f; f.width = width; f.height = height; f.clear = {{0, 0, 1, 1}};
    f.vertices = {{4, 4, 1, 0, 0, 1}, {float(width - 4), 4, 1, 0, 0, 1},
                   {4, float(height - 4), 1, 0, 0, 1}};
    return f;
}
void pixel(const Snapshot& s, int x, int y, std::array<int, 4> expected) {
    ASSERT_EQ(std::size_t(s.width) * s.height * 4, s.rgba.size());
    for (int c = 0; c < 4; ++c)
        EXPECT_NEAR(expected[c], s.rgba[(std::size_t(y) * s.width + x) * 4 + c], 2) << x << ',' << y << ',' << c;
}
void recordR1Case(const char* variant, QJsonObject observations) {
    ::testing::Test::RecordProperty("rhi_case", std::string("rhi-build-options.") + variant);
    ::testing::Test::RecordProperty("rhi_observations",
        QJsonDocument(observations).toJson(QJsonDocument::Compact).toStdString());
}
QJsonArray bytes(const Snapshot& snapshot) {
    QJsonArray result;
    for (auto value : snapshot.rgba) result.append(int(value));
    return result;
}
QByteArray vertexBytes() {
    lc::rhi::detail::initializeResources();
    QFile file(":/librecad/rhi/triangles.vert.qsb");
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Missing test shader resource");
    return file.readAll();
}
TEST_F(RenderBuildTest, RhiOrdinary) {
    using lc::viewer::render::RendererChoice;
    EXPECT_EQ(Api::Vulkan, lc::rhi::apiForRenderer(RendererChoice::Vulkan));
    EXPECT_EQ(Api::Metal, lc::rhi::apiForRenderer(RendererChoice::Metal));
    EXPECT_THROW(lc::rhi::apiForRenderer(RendererChoice::Legacy), std::invalid_argument);
    EXPECT_THROW(lc::rhi::apiForRenderer(static_cast<RendererChoice>(-1)), std::invalid_argument);
    const lc::rhi::DeviceInfo defaults;
    EXPECT_TRUE(defaults.api == lc::rhi::Api::Unknown && defaults.textureSize.minimum == 0 &&
                defaults.textureSize.maximum == 0 && defaults.textureSize.configuredMaximum == 0);
    const FixtureCase c(dataset, "ordinary");
    const auto frame = c.quad();
    const auto result = renderer->render(frame);
    ASSERT_EQ(frame.width, result.width); ASSERT_EQ(frame.height, result.height);
    ASSERT_TRUE(result.targetReady);
    EXPECT_EQ(integer(c.expected("draw-count", "integer", "count")), int(result.drawCount));
    EXPECT_EQ(1u, result.indexedDrawCount);
    EXPECT_EQ(c.expected("normalized-rgba", "bytes", "8bit-channel"), bytes(result));
    EXPECT_EQ("backend", c.expected("actual-backend", "configuration", "none"));
    lc::rhi::detail::Executor executor;
    EXPECT_THROW(executor.render(nullptr, Frame{}, nullptr), std::runtime_error);
    RecordProperty("rhi_indexed_draw_count", result.indexedDrawCount);
    recordR1Case("ordinary",
        {{"normalized-rgba", bytes(result)}, {"draw-count", int(result.drawCount)},
         {"actual-backend", info.api == Api::Metal ? "metal" : "vulkan"}});
}
TEST_F(RenderBuildTest, RhiEmpty) {
    const FixtureCase c(dataset, "empty");
    c.keys({"size"});
    const auto result = renderer->render(c.frame());
    EXPECT_EQ(integer(c.expected("draw-count", "integer", "count")), int(result.drawCount));
    const auto ready = c.expected("target-ready", "boolean", "none");
    ASSERT_TRUE(ready.isBool());
    EXPECT_EQ(ready.toBool(), result.targetReady);
    EXPECT_TRUE(result.rgba.empty());
    EXPECT_EQ(0u, result.indexedDrawCount);
    recordR1Case("empty",
        {{"draw-count", int(result.drawCount)}, {"target-ready", result.targetReady}});
}
TEST_F(RenderBuildTest, RhiLimit) {
    const FixtureCase c(dataset, "limit");
    const int limit = c.policyLimit();
    ASSERT_EQ(limit, info.textureSize.configuredMaximum);
    ASSERT_GT(info.textureSize.maximum, limit); // Exercise policy, not physical allocation exhaustion.
    Frame f; f.width = integer(c.input("requested-width", "integer", "physical-pixel"), 1); f.height = 1;
    int accepted = 0;
    std::string diagnostic;
    try {
        const auto result = renderer->render(f);
        if (result.targetReady && !result.rgba.empty()) ++accepted;
        ADD_FAILURE() << "Over-budget frame was not rejected";
    } catch (const lc::rhi::TextureSizeLimitError& error) {
        diagnostic = error.code();
        EXPECT_EQ(limit, error.maximum());
    }
    EXPECT_EQ(c.expected("diagnostic", "text", "none").toString().toStdString(), diagnostic);
    EXPECT_EQ(integer(c.expected("accepted-output-count", "integer", "count")), accepted);
    recordR1Case("limit",
        {{"diagnostic", QString::fromStdString(diagnostic)}, {"accepted-output-count", accepted}});
}
// Preserve the nonuniform orientation check separately from the fixture's full quad.
TEST_F(RenderBuildTest, TriangleOrientation) {
    const auto result = renderer->render(ordinary());
    ASSERT_EQ(65, result.width); ASSERT_EQ(49, result.height);
    pixel(result, 10, 10, {{255, 0, 0, 255}});
    pixel(result, 1, 1, {{0, 0, 255, 255}});
    pixel(result, 60, 44, {{0, 0, 255, 255}});
}
TEST_F(RenderBuildTest, SuspendAndResume) {
    const auto old = renderer->render(ordinary());
    auto suspended = renderer->render(Frame{});
    EXPECT_FALSE(suspended.targetReady);
    EXPECT_TRUE(suspended.rgba.empty());
    EXPECT_EQ(0u, suspended.drawCount);
    EXPECT_EQ(0u, suspended.indexedDrawCount);
    pixel(old, 10, 10, {{255, 0, 0, 255}});
    pixel(renderer->render(ordinary(97, 73)), 10, 10, {{255, 0, 0, 255}});
    suspended = renderer->render(Frame{});
    EXPECT_FALSE(suspended.targetReady);
    EXPECT_TRUE(suspended.rgba.empty());
    pixel(renderer->render(ordinary()), 10, 10, {{255, 0, 0, 255}});
    pixel(renderer->render(ordinary(97, 73)), 10, 10, {{255, 0, 0, 255}});
}
TEST_F(RenderBuildTest, IndexedBufferReuse) {
    renderer->render(ordinary());
    auto quad = FixtureCase(dataset, "ordinary").quad();
    auto result = renderer->render(quad);
    EXPECT_EQ(1u, result.indexedDrawCount);
    pixel(result, 1, 1, {{255, 0, 0, 255}});
    const auto vertices = quad.vertices;
    quad.vertices.insert(quad.vertices.end(), vertices.begin(), vertices.end());
    const auto indices = quad.indices;
    for (auto i : indices) quad.indices.push_back(i + 4);
    result = renderer->render(quad); // Grow vertex and index allocations without reordering.
    EXPECT_EQ(1u, result.drawCount); EXPECT_EQ(1u, result.indexedDrawCount);
    pixel(result, 1, 1, {{255, 0, 0, 255}});
    result = renderer->render(ordinary()); // Clear the old index binding.
    EXPECT_EQ(0u, result.indexedDrawCount);
    pixel(result, 1, 1, {{0, 0, 255, 255}});
    quad.vertices[0].r = 0; quad.vertices[0].g = 1;
    EXPECT_TRUE(renderer->render(quad).targetReady); // Reuse both larger buffers.
}
TEST_F(RenderBuildTest, ImmutableFrameUploadsAreOwnedPerDeviceAndRetired) {
    auto frame = ordinary();
    auto cached = std::make_shared<const lc::rhi::CachedFrame>(frame);
    frame.vertices[0].r = 0; // The cache owns a snapshot.
    auto first = renderer->render(cached);
    pixel(first, 10, 10, {{255, 0, 0, 255}});
    pixel(renderer->render(cached), 10, 10, {{255, 0, 0, 255}});
    EXPECT_EQ(1u, renderer->frameCacheStats().uploads);
    EXPECT_EQ(1u, renderer->frameCacheStats().hits);
    auto other = lc::rhi::createOffscreenRenderer(nativeApi);
    pixel(other->render(cached), 10, 10, {{255, 0, 0, 255}});
    EXPECT_EQ(1u, other->frameCacheStats().uploads);
    EXPECT_EQ(0u, other->frameCacheStats().hits);
    renderer->clearFrameCache();
    pixel(renderer->render(cached), 10, 10, {{255, 0, 0, 255}});
    EXPECT_EQ(2u, renderer->frameCacheStats().uploads);
    // A retained CPU snapshot remains usable after the GPU LRU evicts it.
    for (int i = 0; i < 64; ++i)
        renderer->render(std::make_shared<const lc::rhi::CachedFrame>(ordinary()));
    pixel(renderer->render(cached), 10, 10, {{255, 0, 0, 255}});
    EXPECT_EQ(67u, renderer->frameCacheStats().uploads);
    EXPECT_THROW(renderer->render(std::shared_ptr<const lc::rhi::CachedFrame>{}), std::invalid_argument);
}
TEST_F(RenderBuildTest, OversizedImmutableFramesRenderWithoutEvictingCache) {
    lc::rhi::OffscreenOptions options;
    options.frameCacheBytes = 3 * sizeof(lc::viewer::render::Vertex);
    auto host = lc::rhi::createOffscreenRenderer(nativeApi, options);
    auto retained = std::make_shared<const lc::rhi::CachedFrame>(ordinary());
    auto largeFrame = ordinary();
    const auto triangle = largeFrame.vertices;
    largeFrame.vertices.insert(largeFrame.vertices.end(), triangle.begin(), triangle.end());
    auto large = std::make_shared<const lc::rhi::CachedFrame>(largeFrame);
    pixel(host->render(retained), 10, 10, {{255, 0, 0, 255}});
    pixel(host->render(large), 10, 10, {{255, 0, 0, 255}});
    pixel(host->render(large), 10, 10, {{255, 0, 0, 255}});
    pixel(host->render(retained), 10, 10, {{255, 0, 0, 255}});
    EXPECT_EQ(1u, host->frameCacheStats().uploads);
    EXPECT_EQ(1u, host->frameCacheStats().hits);
}
TEST_F(RenderBuildTest, InvalidIndexRecovery) {
    auto quad = FixtureCase(dataset, "ordinary").quad();
    quad.indices[0] = std::numeric_limits<std::uint32_t>::max();
    EXPECT_THROW(renderer->render(quad), std::invalid_argument);
    quad.indices[0] = 0;
    pixel(renderer->render(quad), 1, 1, {{255, 0, 0, 255}});
}
TEST_F(RenderBuildTest, TexturePolicyRecovery) {
    Frame f; f.width = info.textureSize.configuredMaximum + 1; f.height = 1;
    EXPECT_THROW(renderer->render(f), lc::rhi::TextureSizeLimitError);
    try {
        renderer->render(f);
        ADD_FAILURE() << "Over-budget frame was not rejected";
    } catch (const lc::rhi::TextureSizeLimitError& error) {
        EXPECT_EQ(info.textureSize.minimum, error.minimum());
        EXPECT_EQ(info.textureSize.configuredMaximum, error.maximum());
        EXPECT_STREQ(lc::rhi::TextureSizeLimitError::code(), error.what());
    }
    const lc::rhi::TextureSizeLimitError legacy(7);
    EXPECT_EQ(1, legacy.minimum());
    EXPECT_EQ(7, legacy.maximum());
    EXPECT_STREQ(lc::rhi::TextureSizeLimitError::code(), legacy.what());
    const lc::rhi::TextureSizeLimitError bounded(7, 3);
    EXPECT_EQ(3, bounded.minimum());
    EXPECT_EQ(7, bounded.maximum());
    pixel(renderer->render(FixtureCase(dataset, "ordinary").quad()), 1, 1, {{255, 0, 0, 255}});
}
TEST_F(RenderBuildTest, ClearOnly) {
    Frame f; f.width = 5; f.height = 3; f.clear = {{0, 0, 1, 1}};
    const auto result = renderer->render(f);
    EXPECT_TRUE(result.targetReady);
    EXPECT_EQ(0u, result.drawCount); EXPECT_EQ(0u, result.indexedDrawCount);
    pixel(result, 2, 1, {{0, 0, 255, 255}});
}
TEST_F(RenderBuildTest, ResizeAndSnapshotLifetime) {
    const auto old = renderer->render(ordinary());
    auto resized = renderer->render(ordinary(97, 73));
    renderer.reset();
    pixel(old, 10, 10, {{255, 0, 0, 255}});
    pixel(resized, 10, 10, {{255, 0, 0, 255}});
    pixel(resized, 92, 68, {{0, 0, 255, 255}});
}
TEST_F(RenderBuildTest, PremultipliedAlpha) {
    auto f = ordinary(); f.clear = {{0, 0, 0.5f, 0.5f}};
    for (auto& v : f.vertices) { v.r = 0.5f; v.a = 0.5f; }
    const auto result = renderer->render(f);
    pixel(result, 10, 10, {{128, 0, 64, 191}});
    pixel(result, 1, 1, {{0, 0, 128, 128}});
}
TEST_F(RenderBuildTest, UnionCoverageBlendsOnceAndPreservesDrawOrder) {
    Frame f; f.width = f.height = 16; f.clear = {{0, 0, 0, 0}};
    const std::array<lc::viewer::render::Vertex, 3> red{{
        {1, 1, .5f, 0, 0, .5f}, {15, 1, .5f, 0, 0, .5f}, {1, 15, .5f, 0, 0, .5f}}};
    f.vertices.insert(f.vertices.end(), red.begin(), red.end());
    f.vertices.insert(f.vertices.end(), red.begin(), red.end());
    for (auto v : red) { v.r = 0; v.b = .5f; f.vertices.push_back(v); }
    f.draws = {{0, 6, DrawSource::Vertices, Coverage::Union}, {6, 3, DrawSource::Vertices, Coverage::Triangles}};
    auto once = renderer->render(f);
    EXPECT_EQ(2u, once.drawCount); EXPECT_EQ(0u, once.indexedDrawCount);
    pixel(once, 3, 3, {{64, 0, 128, 191}});
    f.draws = {{0, 3, DrawSource::Vertices, Coverage::Union}, {3, 3, DrawSource::Vertices, Coverage::Union},
               {6, 3, DrawSource::Vertices, Coverage::Triangles}};
    auto separate = renderer->render(f);
    EXPECT_EQ(3u, separate.drawCount);
    pixel(separate, 3, 3, {{96, 0, 128, 223}});
    pixel(once, 3, 3, {{64, 0, 128, 191}}); // Prior snapshots stay owned.
}
TEST_F(RenderBuildTest, RecordedStrokePreparationRendersEachCommandOnceInOrder) {
    using namespace lc::viewer::render;
    PathRecorder recorder; recorder.antialias(false); recorder.lineWidth(6);
    const auto duplicate = [&] {
        recorder.moveTo({2,8}); recorder.lineTo({14,8});
        recorder.moveTo({2,8}); recorder.lineTo({14,8}); recorder.stroke();
    };
    recorder.source(1,0,0,.5); duplicate();
    recorder.source(0,0,1,.5); duplicate();
    ASSERT_EQ(2u, recorder.commands().size());
    PreparedFrameBuilder builder(16,16,{{0,0,0,0}});
    builder.append(prepareStroke(recorder.commands()[0]));
    builder.append(prepareStroke(recorder.commands()[1]));
    auto frame = std::move(builder).finish();
    ASSERT_EQ(2u, frame.draws.size());
    const auto result = renderer->render(frame);
    EXPECT_EQ(2u, result.drawCount);
    pixel(result, 5, 8, {{64,0,128,191}});
    // A normal triangle draw exposes the overdraw that coverage union prevents.
    frame.draws[0].coverage = Coverage::Triangles;
    pixel(renderer->render(frame), 5, 8, {{96,0,128,223}});
}
TEST_F(RenderBuildTest, AnalyticLineAntialiasUsesBoundedSubpixelCoverage) {
    using namespace lc::viewer::render;
    PathRecorder recorder;recorder.source(1,0,0);recorder.moveTo({2,8.25});recorder.lineTo({10,8.25});recorder.stroke();
    PreparedAnalyticLine line;ASSERT_TRUE(prepareAnalyticLine(recorder.commands()[0],{},line));
    PreparedFrameBuilder transparent(16,16,{{0,0,0,0}});transparent.append(line);
    const auto clear=renderer->render(std::move(transparent).finish());
    ASSERT_EQ(1u,clear.drawCount);EXPECT_EQ(0u,clear.indexedDrawCount);
    pixel(clear,5,7,{{64,0,0,64}});pixel(clear,5,8,{{191,0,0,191}});pixel(clear,5,9,{{0,0,0,0}});

    PreparedFrameBuilder opaque(16,16,{{0,0,1,1}});opaque.append(line);
    const auto over=renderer->render(std::move(opaque).finish());
    pixel(over,5,7,{{64,0,191,255}});pixel(over,5,8,{{191,0,64,255}});

    PathRecorder fill;fill.antialias(false);fill.source(0,0,1,.5);fill.rectangle({4,7},4,2);fill.fill();
    const auto blue=prepareFill(fill.commands()[0]);
    PreparedFrameBuilder mixed(16,16,{{0,0,0,0}});mixed.append(line);mixed.append(blue);
    const auto lineFirst=renderer->render(std::move(mixed).finish());
    ASSERT_EQ(2u,lineFirst.drawCount);pixel(lineFirst,5,7,{{32,0,128,159}});pixel(lineFirst,5,8,{{96,0,128,223}});
    PreparedFrameBuilder reversed(16,16,{{0,0,0,0}});reversed.append(blue);reversed.append(line);
    const auto fillFirst=renderer->render(std::move(reversed).finish());
    pixel(fillFirst,5,7,{{64,0,96,159}});pixel(fillFirst,5,8,{{191,0,32,223}});

    PathRecorder diagonal;diagonal.source(1,0,0);diagonal.moveTo({2,2});diagonal.lineTo({14,14});diagonal.stroke();
    PreparedAnalyticLine diagonalLine;ASSERT_TRUE(prepareAnalyticLine(diagonal.commands()[0],{},diagonalLine));
    PreparedFrameBuilder angled(16,16,{{0,0,0,0}});angled.append(diagonalLine);
    const auto diagonalPixels=renderer->render(std::move(angled).finish());
    pixel(diagonalPixels,5,5,{{255,0,0,255}});pixel(diagonalPixels,5,6,{{75,0,0,75}});

    PathRecorder green;green.source(0,1,0);green.moveTo({2,12.25});green.lineTo({10,12.25});green.stroke();
    PreparedAnalyticLine greenLine;ASSERT_TRUE(prepareAnalyticLine(green.commands()[0],{},greenLine));
    PreparedFrameBuilder batch(16,16,{{0,0,0,0}});batch.append(line);batch.append(greenLine);
    const auto twoLines=renderer->render(std::move(batch).finish());
    ASSERT_EQ(2u,twoLines.drawCount);pixel(twoLines,5,11,{{0,64,0,64}});pixel(twoLines,5,12,{{0,191,0,191}});

    PathRecorder caps;caps.lineWidth(2);caps.source(1,0,0);
    caps.moveTo({4.25,4.25});caps.lineTo({11.25,4.25});caps.stroke();
    caps.moveTo({4.25,8.25});caps.lineTo({11.25,8.25});caps.stroke();
    caps.moveTo({4.25,12.25});caps.lineTo({11.25,12.25});caps.stroke();
    PreparedAnalyticLine buttLine,roundLine,squareLine;
    ASSERT_TRUE(prepareAnalyticLine(caps.commands()[0],{},buttLine));
    ASSERT_TRUE(prepareAnalyticLine(caps.commands()[1],StrokeCap::Round,roundLine));
    ASSERT_TRUE(prepareAnalyticLine(caps.commands()[2],StrokeCap::Square,squareLine));
    PreparedFrameBuilder capBuilder(16,16,{{0,0,0,0}});
    capBuilder.append(buttLine);capBuilder.append(roundLine);capBuilder.append(squareLine);
    const auto capPixels=renderer->render(std::move(capBuilder).finish());
    ASSERT_EQ(3u,capPixels.drawCount);
    pixel(capPixels,3,3,{{0,0,0,0}});       // Butt cap stops at the endpoint.
    pixel(capPixels,3,7,{{112,0,0,112}});   // Round cap follows the endpoint circle.
    pixel(capPixels,3,11,{{191,0,0,191}});  // Square cap extends by the radius.
}
TEST_F(RenderBuildTest, TessellatedStrokeBoundaryFeathersAndResolvesOnce) {
    using namespace lc::viewer::render;
    PathRecorder recorder; recorder.source(1,0,0,.5); recorder.lineWidth(2);
    recorder.moveTo({2,6.25}); recorder.lineTo({14,6.25}); recorder.stroke();
    recorder.moveTo({2,6.25}); recorder.lineTo({14,6.25}); recorder.stroke();
    PreparedFrameBuilder builder(16,16,{{0,0,0,0}});
    builder.append(prepareStroke(recorder.commands()[0]));
    builder.append(prepareStroke(recorder.commands()[1]));
    const auto frame = std::move(builder).finish();
    ASSERT_EQ(2u, frame.draws.size());
    EXPECT_TRUE(frame.draws[0].hasBoundaryCoverage());
    EXPECT_TRUE(frame.draws[1].hasBoundaryCoverage());
    const auto image = renderer->render(frame);
    EXPECT_EQ(2u, image.drawCount);
    pixel(image,8,6,{{192,0,0,192}}); // One OVER for each duplicated stroke.
    pixel(image,8,5,{{156,0,0,156}}); // The inner side of the upper edge is feathered.
    pixel(image,8,7,{{60,0,0,60}});    // The outer side of the lower edge is feathered.
    pixel(image,8,4,{{0,0,0,0}});
    PreparedFrameBuilder opaque(16,16,{{0,0,0,1}});
    opaque.append(prepareStroke(recorder.commands()[0]));
    opaque.append(prepareStroke(recorder.commands()[1]));
    const auto opaqueImage = renderer->render(std::move(opaque).finish());
    pixel(opaqueImage,8,6,{{191,0,0,255}});
    pixel(opaqueImage,8,5,{{156,0,0,255}});

    // The document adapter must resolve crossing subpaths as one paint too.
    RecordingAdapter painter;
    painter.new_device_size(16,16);painter.clear(0,0,0,0);
    painter.source_rgba(1,0,0,.5);painter.line_width(4);
    painter.move_to(2,8);painter.line_to(14,8);
    painter.move_to(8,2);painter.line_to(8,14);painter.stroke();
    const auto crossing=renderer->render(painter.prepareFrame());
    ASSERT_EQ(1u,crossing.drawCount);
    pixel(crossing,8,8,{{128,0,0,128}});
    pixel(crossing,4,8,{{128,0,0,128}});
}
TEST_F(RenderBuildTest, TessellatedStrokeCapsDashesAndCurvesKeepBoundaryCoverage) {
    using namespace lc::viewer::render;
    PathRecorder capped; capped.source(1,0,0,.5); capped.lineWidth(2);
    capped.moveTo({4,4.25}); capped.lineTo({12,4.25}); capped.stroke();
    StrokeStyle round; round.cap = StrokeCap::Round;
    const auto roundStroke = prepareStroke(capped.commands()[0], round);
    PreparedFrameBuilder capBuilder(16,16,{{0,0,0,0}}); capBuilder.append(roundStroke);
    const auto capFrame = std::move(capBuilder).finish();
    ASSERT_TRUE(capFrame.draws[0].hasBoundaryCoverage());
    const auto capImage = renderer->render(capFrame);
    EXPECT_EQ(1u,capImage.drawCount);
    pixel(capImage,3,4,{{117,0,0,117}});

    auto dashed = capped.commands()[0]; dashed.path[0].point = {2,6.25};
    dashed.path[1].point = {14,6.25}; dashed.state.dash = {3,2};
    PreparedFrameBuilder dashBuilder(16,16,{{0,0,0,0}}); dashBuilder.append(prepareStroke(dashed));
    const auto dashFrame = std::move(dashBuilder).finish();
    ASSERT_TRUE(dashFrame.draws[0].hasBoundaryCoverage());
    const auto dashImage = renderer->render(dashFrame);
    EXPECT_EQ(1u,dashImage.drawCount);
    pixel(dashImage,3,6,{{128,0,0,128}});
    pixel(dashImage,6,6,{{0,0,0,0}});

    PathRecorder curve; curve.source(1,0,0,.5); curve.lineWidth(2);
    curve.moveTo({2,8}); curve.cubicTo({4,1},{8,1},{10,8}); curve.stroke();
    PreparedFrameBuilder curveBuilder(16,16,{{0,0,0,0}});
    curveBuilder.append(prepareStroke(curve.commands()[0]));
    const auto curveFrame = std::move(curveBuilder).finish();
    ASSERT_TRUE(curveFrame.draws[0].hasBoundaryCoverage());
    const auto curveImage = renderer->render(curveFrame);
    EXPECT_EQ(1u,curveImage.drawCount);
    pixel(curveImage,6,3,{{128,0,0,128}});
}
TEST_F(RenderBuildTest, FillBoundaryCoverageFeathersEdgesAndHole) {
    using namespace lc::viewer::render;
    PathRecorder recorder; recorder.source(1,0,0,.5);
    recorder.rectangle({2.75,2.75},8,8); recorder.rectangle({5.25,5.25},3,3); recorder.fill();
    recorder.source(0,0,1,.5); recorder.antialias(false); recorder.rectangle({3,4},1,2); recorder.fill();
    PreparedFrameBuilder builder(16,16,{{0,0,0,0}});
    builder.append(prepareFill(recorder.commands()[0],FillRule::EvenOdd));
    builder.append(prepareFill(recorder.commands()[1],FillRule::EvenOdd));
    const auto frame = std::move(builder).finish();
    ASSERT_EQ(2u,frame.draws.size()); ASSERT_TRUE(frame.draws[0].hasBoundaryCoverage());
    EXPECT_EQ(20u,frame.draws[0].boundary.count);
    const auto image = renderer->render(frame);
    EXPECT_EQ(2u,image.drawCount);
    pixel(image,4,6,{{128,0,0,128}});
    pixel(image,2,6,{{32,0,0,32}});
    pixel(image,2,2,{{19,0,0,19}});
    pixel(image,6,6,{{0,0,0,0}});
    pixel(image,5,6,{{32,0,0,32}});
    pixel(image,5,5,{{32,0,0,32}});
    pixel(image,3,4,{{64,0,128,191}});
    pixel(image,1,6,{{0,0,0,0}});

    PathRecorder gradient;gradient.rectangle({1.75,1},13.5,6);gradient.fill();
    LinearGradient axis;axis.start={0,0};axis.end={16,0};
    axis.stops={{0,{{1,0,0,0}}},{1,{{0,0,1,1}}}};
    PreparedFrameBuilder gradientBuilder(16,8,{{0,0,0,0}});
    gradientBuilder.append(prepareGradientFill(gradient.commands()[0],axis));
    const auto gradientImage=renderer->render(std::move(gradientBuilder).finish());
    pixel(gradientImage,1,4,{{6,0,1,7}}); // Outside pixel samples the gradient at its nearest boundary.
    pixel(gradientImage,2,4,{{34,0,6,40}});
    pixel(gradientImage,15,4,{{3,0,58,61}});

    PathRecorder corner;corner.rectangle({.75,.75},14,6);corner.fill();
    PreparedFrameBuilder cornerBuilder(16,8,{{0,0,0,0}});
    cornerBuilder.append(prepareGradientFill(corner.commands()[0],axis));
    const auto cornerImage=renderer->render(std::move(cornerBuilder).finish());
    pixel(cornerImage,0,0,{{2,0,0,2}}); // Corner fringe uses the gradient at its nearest shape point.

    PathRecorder hardStop;hardStop.source(1,0,0,.5);hardStop.rectangle({2.5,2.75},11,3);hardStop.fill();
    LinearGradient discontinuous;discontinuous.start={0,0};discontinuous.end={16,0};
    discontinuous.stops={{0,{{1,0,0,.5}}},{.53125,{{1,0,0,.5}}},
                         {.53125,{{0,0,1,.5}}},{1,{{0,0,1,.5}}}};
    PreparedFrameBuilder hardStopBuilder(16,8,{{0,0,0,0}});
    hardStopBuilder.append(prepareGradientFill(hardStop.commands()[0],discontinuous));
    const auto hardStopImage=renderer->render(std::move(hardStopBuilder).finish());
    pixel(hardStopImage,7,3,{{128,0,0,128}}); // The lower side remains red.
    pixel(hardStopImage,8,3,{{0,0,128,128}}); // The exact stop uses its increasing side.
    pixel(hardStopImage,7,2,{{32,0,0,32}});   // Each side feathers once at the shared stop.
    pixel(hardStopImage,8,2,{{0,0,32,32}});
}
TEST_F(RenderBuildTest, RecordedFillAndStrokePreserveHoleAndOrder) {
    using namespace lc::viewer::render;
    PathRecorder recorder; recorder.antialias(false);
    recorder.source(1,0,0,.5);
    recorder.rectangle({2,2},12,12); recorder.rectangle({6,6},4,4); recorder.fill();
    recorder.source(0,0,1,.5); recorder.lineWidth(2);
    recorder.moveTo({1,8}); recorder.lineTo({15,8}); recorder.stroke();
    ASSERT_EQ(2u, recorder.commands().size());
    const auto fill = prepareFill(recorder.commands()[0], FillRule::EvenOdd);
    const auto stroke = prepareStroke(recorder.commands()[1]);
    ASSERT_FALSE(fill.triangles.empty()); ASSERT_FALSE(stroke.triangles.empty());
    PreparedFrameBuilder fillFirst(16,16,{{0,0,0,0}});
    fillFirst.append(fill); fillFirst.append(stroke);
    const auto first = renderer->render(std::move(fillFirst).finish());
    EXPECT_EQ(2u, first.drawCount);
    pixel(first, 4, 8, {{64,0,128,191}}); // Stroke over fill.
    pixel(first, 8, 8, {{0,0,128,128}});  // Stroke through the hole.
    pixel(first, 4, 4, {{128,0,0,128}});  // Fill without stroke.
    pixel(first, 0, 0, {{0,0,0,0}});      // Outside both.
    PreparedFrameBuilder strokeFirst(16,16,{{0,0,0,0}});
    strokeFirst.append(stroke); strokeFirst.append(fill);
    const auto second = renderer->render(std::move(strokeFirst).finish());
    EXPECT_EQ(2u, second.drawCount);
    pixel(second, 4, 8, {{128,0,64,191}}); // Fill over stroke.
    pixel(second, 8, 8, {{0,0,128,128}});
    pixel(second, 4, 4, {{128,0,0,128}});
    pixel(second, 0, 0, {{0,0,0,0}});
    pixel(first, 4, 8, {{64,0,128,191}}); // The previous snapshot remains owned.
}
TEST_F(RenderBuildTest, GradientFillUsesStraightAlphaInterpolation) {
    using namespace lc::viewer::render;
    PathRecorder recorder;recorder.antialias(false);recorder.rectangle({1,1},14,6);recorder.fill();
    LinearGradient gradient;gradient.start={0,0};gradient.end={16,0};
    gradient.stops={{0,{{1,0,0,0}}},{1,{{0,0,1,1}}}};
    PreparedFrameBuilder builder(16,8,{{0,0,0,0}});
    builder.append(prepareGradientFill(recorder.commands()[0],gradient));
    const auto frame=std::move(builder).finish();
    ASSERT_EQ(1u,frame.draws.size());
    EXPECT_EQ(Coverage::PartitionedUnion,frame.draws[0].coverage);
    EXPECT_EQ(ColorEncoding::Straight,frame.draws[0].colorEncoding);
    const auto result=renderer->render(frame);
    ASSERT_EQ(1u,result.drawCount);
    pixel(result,4,4,{{52,0,20,72}});
    pixel(result,8,4,{{64,0,72,136}});
}
void verifyHatchMask(lc::rhi::OffscreenRenderer& renderer, const FixtureCase& c);
TEST_F(RenderBuildTest, HatchMaskClipsAndResolvesCoverage) {
    const FixtureCase c(contractDataset("rhi-hatch-mask"), "ordinary");
    verifyHatchMask(*renderer, c);
    using namespace lc::viewer::render;
    // Exercise the production tiler and clipped boundary, including partial
    // coverage at the mask edge and a transparent hole.
    PathRecorder boundary;boundary.rectangle({3.25,2.25},24,18);
    boundary.rectangle({11,7},6,6);boundary.fill();
    PathRecorder ink;ink.antialias(true);ink.lineWidth(4);ink.source(1,0,0,.5);
    ink.moveTo({0,10});ink.lineTo({30,10});ink.stroke();
    HatchTile tile;tile.minimum={0,0};tile.maximum={32,24};tile.period={32,24};
    tile.state=ink.state();tile.commands=ink.commands();
    auto hatch=prepareTiledHatch(boundary.commands()[0],tile);
    PreparedFrameBuilder clipped(32,24,{{0,0,0,0}});
    clipped.append(clipTiledHatch(hatch));
    const auto frame=std::move(clipped).finish();
    ASSERT_EQ(1u,frame.draws.size());ASSERT_TRUE(frame.draws[0].hasBoundaryCoverage());
    const auto result=renderer->render(frame);
    pixel(result,6,10,{{128,0,0,128}});
    pixel(result,13,10,{{0,0,0,0}});
    pixel(result,1,10,{{0,0,0,0}});
    const auto alpha=result.rgba[(10*result.width+3)*4+3];
    EXPECT_GT(alpha,0);EXPECT_LT(alpha,128);
}
TEST_F(RenderBuildTest, HatchMaskConcaveHoleUsesActualIntersection) {
    const FixtureCase c(contractDataset("rhi-hatch-mask"), "concave");
    verifyHatchMask(*renderer, c);
}
void verifyHatchMask(lc::rhi::OffscreenRenderer& renderer, const FixtureCase& c) {
    using namespace lc::viewer::render;
    c.keys({"size", "outer", "hole", "line", "line-width", "rgba", "duplicate-lines",
            "inside-probe", "hole-probe", "outside-probe", "operations"});
    check(c.input("operations", "strings", "none").toArray() == QJsonArray({
              "clear-transparent", "write-mask-stencil", "resolve-overlap-union", "apply-ink-once", "completed-readback"}),
          "Unsupported hatch-mask operation sequence");
    const auto size = c.input("size", "integers", "physical-pixel").toArray();
    check(size.size() == 2, "Invalid hatch-mask size");
    auto point = [&](const char* key) {
        const auto xy = c.input(key, "vec2", "physical-pixel").toArray();
        check(xy.size() == 2, "Invalid hatch-mask point");
        return Point{xy[0].toDouble(), xy[1].toDouble()};
    };
    auto points = [&](const char* key) {
        const auto values = c.input(key, "points2", "physical-pixel").toArray();
        std::vector<Point> result;
        for (const auto& value : values) {
            const auto xy = value.toArray();
            check(xy.size() == 2, "Invalid hatch-mask point");
            result.push_back({xy[0].toDouble(), xy[1].toDouble()});
        }
        check(result.size() >= 2, "Invalid hatch-mask contour");
        return result;
    };
    const int width = integer(size[0]), height = integer(size[1]);
    const auto outer = points("outer"), hole = points("hole"), line = points("line");
    check(line.size() == 2, "Invalid hatch-mask line");
    const auto rgba = c.input("rgba", "bytes", "8bit-channel").toArray();
    check(rgba.size() == 4, "Invalid hatch-mask color");
    PathRecorder maskRecorder; maskRecorder.antialias(false);
    auto contour = [&](const std::vector<Point>& vertices) {
        check(vertices.size() >= 3, "Invalid hatch-mask polygon");
        maskRecorder.moveTo(vertices.front());
        for (std::size_t i = 1; i < vertices.size(); ++i) maskRecorder.lineTo(vertices[i]);
        maskRecorder.closePath();
    };
    auto shape = [&](const std::vector<Point>& vertices) {
        if (vertices.size() == 2)
            maskRecorder.rectangle(vertices[0], vertices[1].x - vertices[0].x,
                                   vertices[1].y - vertices[0].y);
        else contour(vertices);
    };
    shape(outer); shape(hole);
    maskRecorder.fill();
    const auto mask = prepareFill(maskRecorder.commands().at(0), FillRule::EvenOdd);
    PathRecorder inkRecorder; inkRecorder.antialias(false);
    inkRecorder.source(rgba[0].toDouble() / 255, rgba[1].toDouble() / 255,
                       rgba[2].toDouble() / 255, rgba[3].toDouble() / 255);
    inkRecorder.lineWidth(c.input("line-width", "number", "physical-pixel").toDouble());
    for (int i = 0; i < integer(c.input("duplicate-lines", "integer", "count")); ++i) {
        inkRecorder.moveTo(line[0]); inkRecorder.lineTo(line[1]);
    }
    inkRecorder.stroke();
    PreparedTiledHatch hatch;
    hatch.mask = mask; hatch.ink = prepareStroke(inkRecorder.commands().at(0));
    hatch.positionBound = mask.positionBound + hatch.ink.positionBound;
    PreparedFrameBuilder builder(width, height, {{0,0,0,0}});
    builder.append(hatch);
    const auto frame = std::move(builder).finish();
    ASSERT_EQ(1u, frame.draws.size());
    ASSERT_TRUE(frame.draws[0].hasStencilMask());
    const auto result = renderer.render(frame);
    EXPECT_EQ(integer(c.expected("draw-count", "integer", "count")), int(result.drawCount));
    const auto readPixel = [&](const char* key) {
        const Point p = point(key);
        const auto offset = (std::size_t(p.y) * result.width + std::size_t(p.x)) * 4;
        check(offset + 4 <= result.rgba.size(), "Hatch-mask probe is outside the snapshot");
        return QJsonArray{int(result.rgba[offset]), int(result.rgba[offset+1]),
                          int(result.rgba[offset+2]), int(result.rgba[offset+3])};
    };
    EXPECT_EQ(c.expected("inside-rgba", "bytes", "8bit-channel").toArray(), readPixel("inside-probe"));
    EXPECT_EQ(c.expected("hole-rgba", "bytes", "8bit-channel").toArray(), readPixel("hole-probe"));
    EXPECT_EQ(c.expected("outside-rgba", "bytes", "8bit-channel").toArray(), readPixel("outside-probe"));
}
TEST_F(RenderBuildTest, HatchMaskEmptyIsNoOp) {
    using namespace lc::viewer::render;
    const FixtureCase c(contractDataset("rhi-hatch-mask"), "empty");
    c.keys({"size", "operations"});
    check(c.input("operations", "strings", "none").toArray() == QJsonArray({"clear-transparent", "empty-mask", "empty-ink"}),
          "Unsupported empty hatch-mask operation sequence");
    const auto size = c.input("size", "integers", "physical-pixel").toArray();
    check(size.size() == 2, "Invalid empty hatch-mask size");
    PreparedFrameBuilder builder(integer(size[0]), integer(size[1]), {{0,0,0,0}});
    builder.append(PreparedTiledHatch{});
    const auto result = renderer->render(std::move(builder).finish());
    EXPECT_EQ(integer(c.expected("draw-count", "integer", "count")), int(result.drawCount));
    EXPECT_EQ(c.expected("target-ready", "boolean", "none").toBool(), result.targetReady);
}
TEST(RenderFrameContractTest, HatchMaskLimitFailsAtomically) {
    using namespace lc::viewer::render;
    const FixtureCase c(contractDataset("rhi-hatch-mask"), "limit");
    c.keys({"max-mask-vertices", "requested-mask-triangles"});
    check(integer(c.input("max-mask-vertices", "integer", "count"), 0, int(MaxFrameElements)) == int(MaxFrameElements),
          "Changed hatch-mask vertex budget");
    PreparedTiledHatch hatch;
    hatch.ink.state.antialias = false;
    hatch.mask.triangles.resize(std::size_t(integer(
        c.input("requested-mask-triangles", "integer", "count"), 0, int(MaxFrameElements))));
    PreparedFrameBuilder builder(1,1,{{0,0,0,0}});
    std::string diagnostic;
    try { builder.append(hatch); }
    catch (const std::invalid_argument& error) { diagnostic = error.what(); }
    EXPECT_EQ(c.expected("diagnostic", "text", "none").toString().toStdString(), diagnostic);
    const auto frame = std::move(builder).finish();
    EXPECT_TRUE(frame.vertices.empty()); EXPECT_TRUE(frame.draws.empty());
    EXPECT_EQ(integer(c.expected("accepted-output-count", "integer", "count")), int(frame.vertices.size()));
}
TEST_F(RenderBuildTest, DefaultPathValuesAreSafe) {
    using namespace lc::viewer::render;
    PathElement element;
    PathCommand command;
    EXPECT_EQ(PathVerb::Move, element.verb);
    EXPECT_EQ(PaintOperation::Stroke, command.operation);
    EXPECT_TRUE(prepareStroke(command).triangles.empty());
    EXPECT_THROW(prepareFill(command), std::invalid_argument);
}
TEST_F(RenderBuildTest, OrderedCoverageAllowsMixedIndexedAndNonIndexedRanges) {
    Frame f; f.width = f.height = 16; f.clear = {{0, 0, 0, 0}};
    f.vertices = {{1,1,0,.5f,0,.5f}, {15,1,0,.5f,0,.5f}, {15,15,0,.5f,0,.5f}, {1,15,0,.5f,0,.5f},
                  {2,2,0,0,.5f,.5f}, {14,2,0,0,.5f,.5f}, {2,14,0,0,.5f,.5f}};
    f.indices = {0, 0,1,2, 0,2,3}; // A valid indexed range need not start at a multiple of three.
    f.draws = {{1,6, DrawSource::Indices, Coverage::Union}, {4,3, DrawSource::Vertices, Coverage::Union}};
    const auto result = renderer->render(f);
    EXPECT_EQ(2u, result.drawCount); EXPECT_EQ(1u, result.indexedDrawCount);
    pixel(result, 3, 3, {{0, 64, 128, 191}});
    pixel(result, 12, 12, {{0, 128, 0, 128}});
}
TEST_F(RenderBuildTest, UnionCoverageRecyclesStencilWithoutErasingColor) {
    Frame f; f.width = f.height = 16; f.clear = {{0, .2f, 0, .2f}};
    f.vertices = {{1,1,0,0,0,0}, {15,1,0,0,0,0}, {1,15,0,0,0,0},
                  {1,1,.5f,0,0,.5f}, {15,1,.5f,0,0,.5f}, {1,15,.5f,0,0,.5f},
                  {1,1,.5f,0,0,.5f}, {15,1,.5f,0,0,.5f}, {1,15,.5f,0,0,.5f}};
    for (int i = 0; i < 511; ++i) f.draws.push_back({0,3, DrawSource::Vertices, Coverage::Union});
    f.draws.push_back({3,6, DrawSource::Vertices, Coverage::Union});
    const auto result = renderer->render(f);
    EXPECT_EQ(512u, result.drawCount);
    pixel(result, 3, 3, {{128, 26, 0, 153}});
    pixel(result, 14, 14, {{0, 51, 0, 51}});
}
TEST_F(RenderBuildTest, CoverageTargetRecreationAndLegacyRecovery) {
    const auto legacy = renderer->render(ordinary());
    Frame f; f.width = 65; f.height = 49; f.clear = {{0,0,0,0}};
    f.vertices = {{1,1,.5f,0,0,.5f}, {15,1,.5f,0,0,.5f}, {1,15,.5f,0,0,.5f},
                  {1,1,.5f,0,0,.5f}, {15,1,.5f,0,0,.5f}, {1,15,.5f,0,0,.5f}};
    f.draws = {{0,6, DrawSource::Vertices, Coverage::Union}};
    pixel(renderer->render(f), 3, 3, {{128,0,0,128}}); // Upgrade color-only target.
    f.width = 97; f.height = 73;
    pixel(renderer->render(f), 3, 3, {{128,0,0,128}}); // Recreate stencil on resize.
    EXPECT_FALSE(renderer->render(Frame{}).targetReady);
    pixel(renderer->render(f), 3, 3, {{128,0,0,128}}); // Recreate after suspension.
    pixel(renderer->render(ordinary()), 10, 10, {{255,0,0,255}});
    pixel(legacy, 10, 10, {{255,0,0,255}});
}
TEST_F(RenderBuildTest, RejectsInvalidThenRecovers) {
    auto f = ordinary(); f.vertices[0].x = std::numeric_limits<float>::infinity();
    EXPECT_THROW(renderer->render(f), std::invalid_argument);
    pixel(renderer->render(ordinary()), 10, 10, {{255, 0, 0, 255}});
}
TEST_F(RenderBuildTest, TerminalFailuresReleaseAndRecreate) {
    using lc::rhi::test::Fault;
    struct Reset { ~Reset() { lc::rhi::test::setFault(Fault::None); } } reset;
    struct Case { Fault fault; const char* message; bool readbackQueued; };
    const Case cases[] = {
        {Fault::Begin, "RHI begin frame failed", false},
        {Fault::AfterBegin, "Injected failure after RHI begin", false},
        {Fault::QueuedReadback, "Injected failure after RHI readback queue", true},
        {Fault::Submit, "RHI submit failed", true},
        {Fault::IncompleteReadback, "Incomplete or invalid RHI readback", true},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.message);
        lc::rhi::test::setFault(c.fault);
        try { renderer->render(ordinary()); FAIL() << "Failure was not injected"; }
        catch (const std::runtime_error& e) { EXPECT_STREQ(c.message, e.what()); }
        EXPECT_EQ(c.readbackQueued ? 1u : 0u, lc::rhi::test::callbackCount());
        try { renderer->render(ordinary()); FAIL() << "Failed host was reused"; }
        catch (const std::runtime_error& e) { EXPECT_STREQ("RHI host has a latched terminal failure", e.what()); }
        renderer.reset();
        lc::rhi::test::setFault(Fault::None);
        renderer = lc::rhi::createOffscreenRenderer(nativeApi);
        pixel(renderer->render(ordinary()), 10, 10, {{255, 0, 0, 255}});
    }
}
TEST_F(RenderBuildTest, OwnerThread) {
    auto other = std::async(std::launch::async, [&] {
        EXPECT_THROW(renderer->render(ordinary()), std::logic_error);
    });
    other.get();
    pixel(renderer->render(ordinary()), 10, 10, {{255, 0, 0, 255}});
}
TEST(WidgetRendererTest, ReleaseAndRebindContract) {
    using lc::rhi::WidgetRenderer;
    EXPECT_THROW((void)WidgetRenderer{Api::Unknown}, std::invalid_argument);
    WidgetRenderer widget(nativeApi);
    EXPECT_THROW(widget.deviceInfo(), std::logic_error);
    EXPECT_THROW(widget.render(nullptr, nullptr, ordinary()), std::invalid_argument);
    EXPECT_THROW(std::async(std::launch::async, [&] { widget.release(); }).get(), std::logic_error);
    widget.release();
    widget.release();
    EXPECT_THROW(widget.deviceInfo(), std::logic_error);
    EXPECT_THROW(widget.render(nullptr, nullptr, ordinary()), std::invalid_argument);
}
TEST_F(RenderBuildTest, WrongBackendDoesNotFallback) {
    const auto wrong = nativeApi == Api::Metal ? Api::Vulkan : Api::Metal;
    EXPECT_THROW(lc::rhi::createOffscreenRenderer(wrong), std::invalid_argument);
    EXPECT_THROW(lc::rhi::createOffscreenRenderer(Api::Unknown), std::invalid_argument);
    pixel(renderer->render(ordinary()), 10, 10, {{255, 0, 0, 255}});
}
TEST(RenderDeviceClassificationTest, RequiresVerifiedPlatformAndIdentity) {
    EXPECT_THROW(lc::rhi::detail::deviceTextureLimits(nullptr, Api::Metal), std::runtime_error);
    EXPECT_THROW(lc::rhi::detail::deviceTextureLimits(nullptr, Api::Unknown), std::runtime_error);
    using D = QRhiDriverInfo;
    using lc::rhi::detail::deviceClass;
    using lc::rhi::detail::MetalPlatform;
    const lc::rhi::detail::MetalIdentity verified{1, "AppleParavirtAccelerator"};
    for (const auto type : {D::UnknownDevice, D::VirtualDevice, D::IntegratedDevice, D::DiscreteDevice,
                           D::ExternalDevice, D::CpuDevice}) {
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::None, {1, "AppleParavirtGPU"}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Intel, {1, "AppleParavirtGPU"}));
        EXPECT_EQ(type == D::IntegratedDevice ? "virtual" : "unknown",
                  deviceClass(type, MetalPlatform::Arm64, {1, "AppleParavirtGPU"}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Arm64, {0, "AppleParavirtGPU"}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::None, {1, "AppleParavirtAccelerator"}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Arm64, {1, "AppleParavirtAccelerator"}));
    }
    for (const auto* name : {"", "Apple Paravirtual device", "AppleParavirtGPUSpoof", "AppleParavirtAccelerator"})
        EXPECT_NE("virtual", deviceClass(D::IntegratedDevice, MetalPlatform::Arm64, {1, name}));
    for (const auto type : {D::UnknownDevice, D::VirtualDevice}) {
        EXPECT_EQ("virtual", deviceClass(type, MetalPlatform::Intel, verified));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Arm64, verified));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::None, verified));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Intel, {}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Intel, {0, verified.registryClass}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Intel, {1, "Apple Paravirtual device"}));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Intel, {1, "AppleParavirtAcceleratorSpoof"}));
    }
    for (const auto type : {D::IntegratedDevice, D::DiscreteDevice, D::ExternalDevice}) {
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::Intel, verified));
        EXPECT_EQ("unknown", deviceClass(type, MetalPlatform::None, verified));
        EXPECT_EQ("hardware", deviceClass(type, MetalPlatform::Intel, {}));
    }
    EXPECT_EQ("unknown", deviceClass(D::CpuDevice, MetalPlatform::Intel, verified));
    EXPECT_EQ("software", deviceClass(D::CpuDevice, MetalPlatform::Intel, {}));
}
TEST(RenderImageUnitTest, DecodeOwnsPremultipliedRowsAndEnforcesBudget) {
    QImage image(3, 2, QImage::Format_RGBA8888);
    image.fill(QColor(200, 100, 50, 128));
    QByteArray bytes; QBuffer buffer(&bytes); ASSERT_TRUE(buffer.open(QIODevice::WriteOnly));
    ASSERT_TRUE(image.save(&buffer, "PNG"));
    auto asset = lc::rhi::detail::decodeImage(bytes, 24);
    EXPECT_EQ(3, asset.width); EXPECT_EQ(2, asset.height); ASSERT_EQ(24u, asset.rgba.size());
    EXPECT_EQ(100, asset.rgba[0]); EXPECT_EQ(50, asset.rgba[1]); EXPECT_EQ(25, asset.rgba[2]); EXPECT_EQ(128, asset.rgba[3]);
    EXPECT_THROW(lc::rhi::detail::decodeImage(bytes, 23), std::invalid_argument);
    EXPECT_THROW(lc::rhi::detail::decodeImage("bad"), std::invalid_argument);
    const auto corners = lc::rhi::detail::imageCorners(asset, {{4, 5}, {-3, 1}, {2, 4}});
    EXPECT_DOUBLE_EQ(1, corners[1].x); EXPECT_DOUBLE_EQ(10, corners[2].y);
    EXPECT_THROW(lc::rhi::detail::imageCorners(asset, {{0, 0}, {1, 1}, {2, 2}}), std::invalid_argument);
    bytes.clear(); EXPECT_EQ(100, asset.rgba[0]);
}
TEST_F(RenderBuildTest, TexturedDrawsPreserveOrientationAlphaAndOrder) {
    auto image = std::make_shared<lc::viewer::render::ImagePixels>();
    image->width = image->height = 2;
    image->rgba = {255,0,0,255, 0,128,0,128, 0,0,255,255, 128,128,128,128};
    lc::viewer::render::PreparedFrameBuilder builder(16,12,{{0,0,0,0}});
    builder.appendImage(image,{0,0},{8,0},{0,8});
    builder.appendImage(image,{16,0},{-8,0},{0,8});
    auto frame = std::move(builder).finish();
    ASSERT_EQ(1u,frame.images.size()); ASSERT_EQ(2u,frame.draws.size());
    const auto result = renderer->render(frame);
    pixel(result,0,0,{{255,0,0,255}}); pixel(result,7,0,{{0,128,0,128}});
    pixel(result,0,7,{{0,0,255,255}}); pixel(result,15,0,{{255,0,0,255}});
    pixel(result,8,7,{{128,128,128,128}});
    frame.draws[0].image = 1;
    EXPECT_THROW(lc::viewer::render::validateFrame(frame),std::invalid_argument);
}
TEST_F(RenderBuildTest, CachedImagePixelsAreOwned) {
    auto pixels=std::make_shared<lc::viewer::render::ImagePixels>();
    pixels->width=pixels->height=1; pixels->rgba={255,0,0,255};
    lc::viewer::render::PreparedFrameBuilder builder(8,8,{{0,0,0,0}});
    builder.appendImage(pixels,{0,0},{8,0},{0,8});
    const auto cached=std::make_shared<const lc::rhi::CachedFrame>(std::move(builder).finish());
    pixels->rgba={0,255,0,255};
    pixel(renderer->render(cached),3,3,{{255,0,0,255}});
    pixel(renderer->render(cached),3,3,{{255,0,0,255}});
}
TEST(RenderFontTest, ExplicitFontMetricsAndOwnedAtlas) {
    if (!app) app.reset(new QGuiApplication(appArgc, appArgv));
    QFile file(QString::fromUtf8(LC_RENDERER_FONT_PATH));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const auto bytes = file.readAll();
    lc::rhi::detail::FontRegistry registry;
    using lc::rhi::detail::FontStyle;
    registry.add("ABeeZee", FontStyle::Regular, bytes);
    EXPECT_EQ((std::vector<std::string>{"ABeeZee"}), registry.families());
    EXPECT_THROW(registry.open("ABeeZee", FontStyle::Bold, 32, 128, 16384), std::invalid_argument);
    auto retained = registry.open("ABeeZee", FontStyle::Regular, 32, 128, 16384);
    EXPECT_THROW(registry.add("ABeeZee", FontStyle::Regular, "bad"), std::invalid_argument);
    EXPECT_TRUE(retained->layout("H")[0].hasBitmap);
    EXPECT_THROW(lc::rhi::detail::FontFace(QByteArray("bad"), 32, 128, 16384), std::invalid_argument);
    lc::rhi::detail::FontFace font(bytes, 32, 128, 32768);
    auto glyphs = font.layout("H\xc3\xa9 H");
    ASSERT_EQ(4u, glyphs.size());
    EXPECT_TRUE(glyphs[0].hasBitmap); EXPECT_FALSE(glyphs[2].hasBitmap);
    EXPECT_GT(glyphs[0].advanceX, 0);
    EXPECT_EQ(glyphs[0].index, glyphs[3].index);
    EXPECT_EQ(font.atlas().page(glyphs[0].bitmap), font.atlas().page(glyphs[3].bitmap));
    const auto layout = font.layoutLines("HH\nH\n");
    ASSERT_EQ(3u, layout.lineWidths.size()); ASSERT_EQ(3u, layout.glyphs.size());
    EXPECT_DOUBLE_EQ(2 * glyphs[0].advanceX, layout.lineWidths[0]);
    EXPECT_DOUBLE_EQ(glyphs[0].advanceX, layout.lineWidths[1]);
    EXPECT_DOUBLE_EQ(0, layout.lineWidths[2]);
    EXPECT_DOUBLE_EQ(layout.lineHeight, layout.glyphs[2].y - layout.glyphs[0].y);
    const auto mixed = font.layoutLines("H\xc3\xa9 \nH");
    ASSERT_EQ(glyphs.size(), mixed.glyphs.size());
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        EXPECT_EQ(glyphs[i].index, mixed.glyphs[i].glyph.index);
        EXPECT_DOUBLE_EQ(glyphs[i].advanceX, mixed.glyphs[i].glyph.advanceX);
        EXPECT_EQ(glyphs[i].hasBitmap, mixed.glyphs[i].glyph.hasBitmap);
    }
    EXPECT_THROW(font.layout("\xff"), std::invalid_argument);
}
TEST_F(RenderBuildTest, TextPainterRendersRetainedGlyphsInOrder) {
    QFile file(QString::fromUtf8(LC_RENDERER_FONT_PATH));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    auto fonts=std::make_shared<lc::rhi::detail::FontRegistry>();
    fonts->add("ABeeZee",lc::rhi::detail::FontStyle::Regular,file.readAll());
    lc::rhi::detail::TextPainter p(fonts,"ABeeZee");
    p.new_device_size(80,60); p.clear(0,0,0,0); p.font_size(24,true);
    const auto metrics=p.text_extends("HH");
    EXPECT_GT(metrics.width,0); EXPECT_GT(metrics.x_advance,0);
    p.source_rgb(1,0,0); p.move_to(4,-30); p.text("HH");
    p.source_rgb(0,1,0); p.rectangle(0,-40,10,-10); p.fill();
    const auto frame=p.prepareFrame();
    ASSERT_EQ(3u,frame.draws.size()); ASSERT_EQ(1u,frame.images.size());
    const auto result=renderer->render(frame);
    std::size_t red=0,green=0;
    for (std::size_t i=0;i<result.rgba.size();i+=4) {
        red += result.rgba[i] > 32 && result.rgba[i+1] == 0;
        green += result.rgba[i+1] > 32 && result.rgba[i] == 0;
    }
    EXPECT_GT(red,20u); EXPECT_GT(green,20u);
    pixel(result,4,44,{{0,255,0,255}});
}
TEST(RenderFactoryTest, RejectsInvalidTexturePolicyBeforeDeviceCreation) {
    for (int limit : {-1, 0, lc::viewer::render::MaxFrameDimension + 1})
        EXPECT_THROW(lc::rhi::createOffscreenRenderer(nativeApi, lc::rhi::OffscreenOptions{limit}),
                     std::invalid_argument);
}
TEST(RenderContractTest, MissingOrChangedInput) {
    EXPECT_THROW(contractBytes(QStringLiteral("/missing-librecad-contract.json")), std::runtime_error);
    const auto bytes = contractBytes(QString::fromUtf8(LC_RENDERER_CONTRACT_PATH));
    EXPECT_NO_THROW(checkedContracts(bytes));
    EXPECT_THROW(checkedContracts(bytes + QByteArray(" ")), std::runtime_error);
}
TEST(RenderShaderTest, EmbeddedVariantsAndRegistration) {
    EXPECT_NO_THROW(lc::rhi::detail::checkedShader(vertexBytes(), QShader::VertexStage));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/triangles.frag.qsb", QShader::FragmentStage));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/triangles_straight.frag.qsb", QShader::FragmentStage));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/analytic_line.vert.qsb", QShader::VertexStage,
        lc::rhi::detail::ShaderLayout::AnalyticLine));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/analytic_line.frag.qsb", QShader::FragmentStage,
        lc::rhi::detail::ShaderLayout::AnalyticLine));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/coverage_boundary.vert.qsb", QShader::VertexStage,
        lc::rhi::detail::ShaderLayout::CoverageBoundary));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/coverage_boundary.frag.qsb", QShader::FragmentStage,
        lc::rhi::detail::ShaderLayout::CoverageBoundary));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/image.vert.qsb", QShader::VertexStage,
        lc::rhi::detail::ShaderLayout::Image));
    EXPECT_NO_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/image.frag.qsb", QShader::FragmentStage,
        lc::rhi::detail::ShaderLayout::Image));
}
TEST(RenderShaderTest, MissingAndCorrupt) {
    EXPECT_THROW(lc::rhi::detail::resourceShader(":/librecad/rhi/missing.qsb", QShader::VertexStage), std::runtime_error);
    EXPECT_THROW(lc::rhi::detail::checkedShader(QByteArray(), QShader::VertexStage), std::runtime_error);
    EXPECT_THROW(lc::rhi::detail::checkedShader(vertexBytes().left(8), QShader::VertexStage), std::runtime_error);
}
TEST(RenderShaderTest, WrongStage) {
    EXPECT_THROW(lc::rhi::detail::checkedShader(vertexBytes(), QShader::FragmentStage), std::runtime_error);
}
TEST(RenderShaderTest, MissingBackendVariant) {
    auto shader = QShader::fromSerialized(vertexBytes());
    shader.removeShader(QShaderKey(QShader::MslShader, QShaderVersion(12)));
    EXPECT_THROW(lc::rhi::detail::checkedShader(shader.serialized(), QShader::VertexStage), std::runtime_error);
}
TEST(RenderShaderTest, UnexpectedVariant) {
    auto shader = QShader::fromSerialized(vertexBytes());
    shader.setShader(QShaderKey(QShader::GlslShader, QShaderVersion(440)),
                     QShaderCode(QByteArray("not a permitted backend"), QByteArray("main")));
    EXPECT_THROW(lc::rhi::detail::checkedShader(shader.serialized(), QShader::VertexStage), std::runtime_error);
}
TEST(RenderShaderTest, ReflectionMismatch) {
    auto shader = QShader::fromSerialized(vertexBytes());
    auto description = shader.description();
    QShaderDescriptionPrivate::get(&description)->uniformBlocks[0].size = 60;
    shader.setDescription(description);
    EXPECT_THROW(lc::rhi::detail::checkedShader(shader.serialized(), QShader::VertexStage), std::runtime_error);
}
}
int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    const int status = RUN_ALL_TESTS();
    app.reset(); // All owned renderers/test fixtures are already destroyed.
    return status;
}
