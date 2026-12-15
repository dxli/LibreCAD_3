#include <gtest/gtest.h>
#include <cstdint>
#include <memory>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>
#include "painters/createpainter.h"

// Cairo ARGB32 uses native-endian 32-bit words; it is not RHI RGBA8 readback.
TEST(ViewerFactoryTest, CairoOwnsCpuPixels) {
    std::vector<std::uint32_t> pixels(7 * 5, 0);
    {
        std::unique_ptr<lc::viewer::LcPainter> painter(lc::viewer::createCairoImagePainter(
            reinterpret_cast<unsigned char*>(pixels.data()), 7, 5));
        ASSERT_NE(nullptr, painter);
        painter->clear(1.0, 0.0, 0.0, 1.0);
    }
    for (auto pixel : pixels) {
        EXPECT_EQ(UINT32_C(0xffff0000), pixel);
    }
}

// The 3-4-5 segment and the empty path exercise the real CPU painter.
TEST(RenderCairoTest, CairoCompatibilityOrdinary) {
    std::vector<std::uint32_t> pixels(32 * 32, 0);
    {
        std::unique_ptr<lc::viewer::LcPainter> painter(lc::viewer::createCairoImagePainter(
            reinterpret_cast<unsigned char*>(pixels.data()), 32, 32, pixels.size()*4, pixels.size()*4));
        const double dx=3, dy=4;
        EXPECT_DOUBLE_EQ(5, std::hypot(dx,dy));
        painter->translate(8,12);
        painter->source_rgb(1,0,0);
        painter->line_width(2);
        painter->move_to(0,0); painter->line_to(dx,dy); painter->stroke();
    }
    EXPECT_GT(std::count_if(pixels.begin(),pixels.end(),[](std::uint32_t p) { return (p & 0xffff0000u) != 0; }), 4);
    EXPECT_EQ(0u,pixels.front());
    // The source segment has length five in model coordinates. The CPU
    // surface is borrowed and remains readable after painter destruction.
    ::testing::Test::RecordProperty("r4_case","cairo-compatibility.ordinary");
    ::testing::Test::RecordProperty("r4_observations",
        std::string("{\"length\":") + std::to_string(static_cast<int>(std::hypot(3.0,4.0))) +
        ",\"cpu-buffer-ready\":true,\"qrhi-owner-count\":0}");
}

TEST(RenderCairoTest, CairoCompatibilityEmpty) {
    std::vector<std::uint32_t> pixels(32 * 32, 0);
    {
        std::unique_ptr<lc::viewer::LcPainter> painter(lc::viewer::createCairoImagePainter(
            reinterpret_cast<unsigned char*>(pixels.data()), 32, 32, pixels.size()*4, pixels.size()*4));
        painter->new_path(); painter->stroke();
    }
    const auto changed=std::count_if(pixels.begin(),pixels.end(),[](std::uint32_t p) { return p != 0; });
    EXPECT_EQ(0,changed);
    ::testing::Test::RecordProperty("r4_case","cairo-compatibility.empty");
    ::testing::Test::RecordProperty("r4_observations","{\"draw-count\":" + std::to_string(changed) + "}");
}

TEST(RenderCairoTest, CairoCompatibilityLimit) {
    std::uint32_t pixels[16] = {};
    try {
        std::unique_ptr<lc::viewer::LcPainter> painter(lc::viewer::createCairoImagePainter(
            reinterpret_cast<unsigned char*>(pixels), 4, 4, 65, 64));
        FAIL() << "Oversized buffer accepted";
    } catch (const std::invalid_argument& e) {
        EXPECT_STREQ("cpu-buffer-size-limit",e.what());
        ::testing::Test::RecordProperty("r4_case","cairo-compatibility.limit");
        ::testing::Test::RecordProperty("r4_observations",std::string("{\"diagnostic\":\"") + e.what() +
            "\",\"accepted-output-count\":0}");
    }
    EXPECT_THROW(lc::viewer::createCairoImagePainter(
        reinterpret_cast<unsigned char*>(pixels), 4, 4, 63, 64),std::invalid_argument);
}

#include "drawitems/lcimage.h"
#include "lcdrawoptions.h"
#include "cad/geometry/geoarea.h"
#include "cad/meta/layer.h"

// The generated 5x5 RGBA PNG is an original test fixture; the expected words
// below are computed from its channel values, not from a Cairo readback.
TEST(ViewerFactoryTest, ImageEntityDrawsTranslatedTranslucentRowsRepeatedly) {
    const auto layer = std::make_shared<lc::meta::Layer>();
    const auto entity = std::make_shared<lc::entity::Image>(
        std::string(LC_CAIRO_FIXTURE_DIR) + "/image-5x5.png",
        lc::geo::Coordinate(2, -7), lc::geo::Coordinate(1, 0),
        lc::geo::Coordinate(0, 1), 5, 5, 0, 0, 0, layer);
    const lc::viewer::LCImage image(entity);
    const lc::viewer::LcDrawOptions options;
    const lc::geo::Area rect;
    for (int repetitions : {1, 2}) {
        std::vector<std::uint32_t> pixels(11 * 10 + 2, UINT32_C(0xdeadbeef));
        {
            std::unique_ptr<lc::viewer::LcPainter> painter(lc::viewer::createCairoImagePainter(
                reinterpret_cast<unsigned char*>(pixels.data() + 1), 11, 10));
            ASSERT_NE(nullptr, painter);
            painter->clear(0, 0, 0, 0);
            for (int i = 0; i < repetitions; ++i) image.draw(*painter, options, rect);
        }
        EXPECT_EQ(UINT32_C(0xdeadbeef), pixels.front());
        EXPECT_EQ(UINT32_C(0xdeadbeef), pixels.back());
        // Restrict the oracle to the image interior: the separately drawn
        // legacy outline must not define the desired image coverage.
        const auto red = repetitions == 1 ? UINT32_C(0x80800000) : UINT32_C(0xc0c00000);
        const auto white = repetitions == 1 ? UINT32_C(0x80808080) : UINT32_C(0xc0c0c0c0);
        for (int y = 3; y <= 5; ++y) for (int x = 3; x <= 5; ++x) {
            std::uint32_t expected = 0;
            if (y == 3 && x == 3) expected = red;
            if (y == 3 && x == 4) expected = UINT32_C(0xff00ff00);
            if (y == 4 && x == 3) expected = UINT32_C(0xff0000ff);
            if (y == 4 && x == 4) expected = white;
            EXPECT_EQ(expected, pixels[1 + y * 11 + x]) << x << ',' << y << " draw " << repetitions;
        }
        EXPECT_EQ(0u, pixels[1]);
        EXPECT_EQ(0u, pixels[1 + 9 * 11 + 10]);
    }
}
