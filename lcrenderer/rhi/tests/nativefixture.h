#pragma once
#include "renderer.h"
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QSysInfo>
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

inline void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
#include "provenance.h"

namespace lc { namespace rhi { namespace test {
using lc::rhi::Api;
using lc::viewer::render::Frame;
inline std::unique_ptr<QGuiApplication> app;
inline int appArgc = 1;
inline char appName[] = "lcrenderertest";
inline char* appArgv[] = {appName, nullptr};
#ifdef Q_OS_MACOS
inline const auto nativeApi = Api::Metal;
inline constexpr const char* apiName = "metal";
#else
inline const auto nativeApi = Api::Vulkan;
inline constexpr const char* apiName = "vulkan";
#endif

inline QByteArray contractBytes(const QString& path) {
    QFile file(path);
    check(file.open(QIODevice::ReadOnly) && file.size() > 0 && file.size() <= 2 * 1024 * 1024,
          "Missing/oversized R1 contract fixture");
    return file.readAll();
}
inline QJsonObject checkedContracts(const QByteArray& bytes) {
    check(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() == LC_RENDERER_CONTRACT_SHA256,
          "R1 contract fixture differs from the compiled input");
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    check(error.error == QJsonParseError::NoError && document.isObject(), "Invalid R1 contract JSON");
    const auto root = document.object();
    check(root.value("schema_version").toInt() == 1 && root.value("evidence_kind") == "renderer-contract-inputs" &&
          root.value("datasets").isObject(), "Invalid R1 contract header");
    const auto datasets = root.value("datasets").toObject();
    check(datasets.value("rhi-build-options").isObject(), "Missing R1 RHI dataset");
    return datasets;
}
inline QJsonObject contractDataset(const char* name) {
    const auto overridePath = qgetenv("LC_RENDERER_CONTRACT_PATH");
    return checkedContracts(contractBytes(overridePath.isEmpty() ? QString::fromUtf8(LC_RENDERER_CONTRACT_PATH)
                                                                 : QString::fromUtf8(overridePath))).value(name).toObject();
}
inline QJsonObject contracts() { return contractDataset("rhi-build-options"); }
inline QJsonValue typed(const QJsonValue& value, const char* type, const char* unit) {
    check(value.isObject(), "Missing typed R1 value");
    const auto object = value.toObject();
    check(object.keys() == QStringList({"type", "unit", "value"}) && object.value("type") == type &&
          object.value("unit") == unit, "Wrong R1 value type/unit");
    return object.value("value");
}
inline int integer(const QJsonValue& value, int minimum = 0, int maximum = lc::viewer::render::MaxFrameDimension) {
    const double v = value.toDouble(std::numeric_limits<double>::quiet_NaN());
    check(value.isDouble() && std::isfinite(v) && std::floor(v) == v && v >= minimum && v <= maximum,
          "Invalid bounded R1 integer");
    return int(v);
}
class FixtureCase {
public:
    FixtureCase(const QJsonObject& dataset, const char* variant) : body(dataset.value(variant).toObject()) {
        check(body.value("inputs").isObject() && body.value("assertions").isArray(), "Invalid renderer fixture case");
    }
    void keys(QStringList expected) const {
        std::sort(expected.begin(), expected.end());
        check(body.value("inputs").toObject().keys() == expected, "Unconsumed/unknown R1 input");
    }
    QJsonValue input(const char* key, const char* type, const char* unit) const {
        return typed(body.value("inputs").toObject().value(key), type, unit);
    }
    QJsonValue expected(const char* key, const char* type, const char* unit) const {
        for (const auto& assertion : body.value("assertions").toArray()) {
            const auto object = assertion.toObject();
            if (object.value("observed") == key) return typed(object.value("expected"), type, unit);
        }
        throw std::runtime_error("Missing R1 assertion");
    }
    Frame frame() const {
        const auto size = input("size", "integers", "physical-pixel").toArray();
        check(size.size() == 2, "R1 target requires width/height");
        Frame f; f.width = integer(size[0]); f.height = integer(size[1]);
        return f;
    }
    Frame quad() const {
        keys({"size", "vertices", "indices", "rgba", "operations", "sample-count", "format",
              "background-rgba", "output-origin", "dpr"});
        check(input("operations", "strings", "none").toArray() == QJsonArray({"create-qualified-rhi",
              "clear-black", "upload-quad", "draw-indexed", "completed-readback"}), "Unsupported R1 operation sequence");
        check(integer(input("sample-count", "integer", "count")) == 1 &&
              input("format", "text", "none") == "RGBA8" &&
              input("output-origin", "text", "none") == "top-left" &&
              input("dpr", "number", "ratio").isDouble() &&
              input("dpr", "number", "ratio").toDouble() == 1, "Unsupported R1 target convention");
        auto f = frame();
        const auto rgba = input("rgba", "bytes", "8bit-channel").toArray();
        const auto background = input("background-rgba", "bytes", "8bit-channel").toArray();
        check(rgba.size() == 4 && background == QJsonArray({0, 0, 0, 255}), "Invalid R1 clear/color");
        std::array<float, 4> color;
        for (int c = 0; c < 4; ++c) {
            color[c] = integer(rgba[c], 0, 255) / 255.0f;
            f.clear[c] = integer(background[c], 0, 255) / 255.0f;
        }
        const auto points = input("vertices", "points2", "physical-pixel").toArray();
        check(points.size() == 4, "R1 quad requires four vertices");
        for (const auto& point : points) {
            const auto xy = point.toArray();
            check(xy.size() == 2 && xy[0].isDouble() && xy[1].isDouble(), "Invalid R1 vertex");
            const double x = xy[0].toDouble(), y = xy[1].toDouble();
            check(std::isfinite(x) && std::isfinite(y) && std::abs(x) <= 1e8 && std::abs(y) <= 1e8,
                  "Invalid R1 coordinate");
            f.vertices.push_back({float(x), float(y), color[0], color[1], color[2], color[3]});
        }
        const auto indices = input("indices", "integers", "count").toArray();
        check(indices.size() == 6, "R1 quad requires six indices");
        for (const auto& index : indices) f.indices.push_back(std::uint32_t(integer(index, 0, 3)));
        lc::viewer::render::validateFrame(f);
        return f;
    }
    int policyLimit() const {
        keys({"texture-limit", "requested-width", "limit-kind"});
        check(input("limit-kind", "text", "none") == "injected-renderer-policy", "Wrong R1 limit kind");
        return integer(input("texture-limit", "integer", "physical-pixel"), 1);
    }
private:
    QJsonObject body;
};
class RenderBuildTest : public ::testing::Test {
protected:
    std::unique_ptr<lc::rhi::OffscreenRenderer> renderer;
    QJsonObject dataset;
    lc::rhi::DeviceInfo info;
    void SetUp() override {
        const char* expectedApi = std::getenv("LC_RENDERER_EXPECT_API");
        const char* expectedDevice = std::getenv("LC_RENDERER_EXPECT_DEVICE");
        ASSERT_NE(nullptr, expectedApi) << "Explicit qualification API is required";
        ASSERT_NE(nullptr, expectedDevice) << "Explicit software/hardware/verified-virtual classification is required";
        ASSERT_STREQ(apiName, expectedApi);
        ASSERT_TRUE(std::string(expectedDevice) == "software" || std::string(expectedDevice) == "hardware" ||
                    std::string(expectedDevice) == "virtual");
        dataset = contracts(); // Reject missing/changed fixture bytes before native device creation.
        const std::string test = ::testing::UnitTest::GetInstance()->current_test_info()->name();
        const int limit = test == "RhiLimit" || test == "TexturePolicyRecovery"
            ? FixtureCase(dataset, "limit").policyLimit() : lc::viewer::render::MaxFrameDimension;
        if (!app) app.reset(new QGuiApplication(appArgc, appArgv));
        const std::string suite=::testing::UnitTest::GetInstance()->current_test_info()->test_suite_name();
        if (suite=="RenderApplicationCheck" || suite=="RenderTextTest" || suite=="RenderImageTest") {
            // Qt discovers image plugins lazily. Load the fixture before taking
            // each module receipt so every native case observes the same provider.
            const FixtureCase canvas(contractDataset("image"),"ordinary");
            const auto png=QByteArray::fromBase64(canvas.input("png-base64","text","none").toString().toLatin1());
            check(!QImage::fromData(png).isNull(),"Cannot initialize canvas image decoder");
        }
        renderer = lc::rhi::createOffscreenRenderer(nativeApi, lc::rhi::OffscreenOptions{limit});
        info = renderer->deviceInfo();
        ASSERT_EQ(nativeApi, info.api);
        ASSERT_EQ(expectedDevice, info.deviceClass) << "Metal/Vulkan adapter: " << info.name;
        ASSERT_FALSE(info.name.empty());
#ifdef Q_OS_MACOS
        ASSERT_FALSE(info.native.registryId.empty());
        ASSERT_FALSE(info.native.registryClass.empty());
#endif
        ASSERT_EQ(64u, info.shaderHash.size());
        RecordProperty("rhi_api", apiName); RecordProperty("rhi_device", info.name);
        RecordProperty("rhi_device_class", info.deviceClass); RecordProperty("rhi_qt", info.qtVersion);
        RecordProperty("rhi_qrhi_device_type", info.native.backendType);
        RecordProperty("rhi_metal_registry_id", info.native.registryId);
        RecordProperty("rhi_metal_registry_class", info.native.registryClass);
        RecordProperty("rhi_shader_sha256", info.shaderHash);
        RecordProperty("rhi_fixture_sha256", LC_RENDERER_CONTRACT_SHA256);
        RecordProperty("rhi_texture_limit", info.textureSize.configuredMaximum);
        RecordProperty("rhi_texture_size_min", info.textureSize.minimum);
        RecordProperty("rhi_texture_size_max", info.textureSize.maximum);
        RecordProperty("rhi_qpa", QGuiApplication::platformName().toStdString());
        RecordProperty("rhi_arch", QSysInfo::currentCpuArchitecture().toStdString());
        RecordProperty("rhi_build_arch", QSysInfo::buildCpuArchitecture().toStdString());
        RecordProperty("rhi_qt_modules", QJsonDocument(rhiQtModules()).toJson(QJsonDocument::Compact).toStdString());
        QFile build(":/librecad/rhi/test-build.json");
        ASSERT_TRUE(build.open(QIODevice::ReadOnly));
        RecordProperty("rhi_build", build.readAll().toStdString());
    }
};

}}}
