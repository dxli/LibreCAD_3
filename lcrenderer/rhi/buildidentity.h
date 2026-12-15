#pragma once
#include <QJsonObject>
#include "renderer.h"

namespace lc { namespace rhi {
// Embedded at configure time; works in a relocated installation without Git.
QJsonObject buildIdentity();
QJsonObject deviceIdentity(const DeviceInfo& device);
}}
