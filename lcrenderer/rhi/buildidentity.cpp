#include "buildidentity.h"
#include <QFile>
#include <QJsonDocument>
#include <stdexcept>

// Reference the resource explicitly when linking the static renderer.
static void initBuildIdentity() { Q_INIT_RESOURCE(lc_rhi_build); }

QJsonObject lc::rhi::buildIdentity() {
    initBuildIdentity();
    QFile file(":/librecad/rhi/production-build.json");
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("renderer build identity unavailable");
    const auto doc=QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) throw std::runtime_error("invalid renderer build identity");
    return doc.object();
}

QJsonObject lc::rhi::deviceIdentity(const DeviceInfo& d) {
    const char* api=d.api==Api::Metal ? "metal" : d.api==Api::Vulkan ? "vulkan" : "unknown";
    return {{"api",api},{"name",QString::fromStdString(d.name)},
        {"device",QString::fromStdString(d.deviceClass)},{"qt",QString::fromStdString(d.qtVersion)},
        {"shaderHash",QString::fromStdString(d.shaderHash)},{"nativeType",d.native.backendType},
        {"registryId",QString::fromStdString(d.native.registryId)},
        {"registryClass",QString::fromStdString(d.native.registryClass)}};
}
