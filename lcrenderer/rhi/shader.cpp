#include "shader_p.h"
#include <QFile>
#include <QResource>
#include <rhi/qshaderdescription.h>
#include <algorithm>
#include <stdexcept>

// Keep the initializer at global scope (Q_INIT_RESOURCE's namespace contract).
static void initializeRhiResourceObject() { Q_INIT_RESOURCE(lc_rhi_shaders); }

namespace lc { namespace rhi { namespace detail {
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

void initializeResources() {
    static const bool initialized = [] { initializeRhiResourceObject(); return true; }();
    (void)initialized;
}

QShader checkedShader(const QByteArray& bytes, QShader::Stage stage, ShaderLayout layout) {
    const auto shader = QShader::fromSerialized(bytes);
    require(shader.isValid() && shader.stage() == stage,
            "Missing, corrupt or wrong-stage RHI shader package");
    require(!shader.shader(QShaderKey(QShader::SpirvShader, QShaderVersion(100))).shader().isEmpty() &&
            !shader.shader(QShaderKey(QShader::MslShader, QShaderVersion(12))).shader().isEmpty(),
            "RHI shader lacks required SPIR-V/MSL variants");
    for (const auto& key : shader.availableShaders())
        require(key.sourceVariant() == QShader::StandardShader &&
                ((key.source() == QShader::SpirvShader && key.sourceVersion() == QShaderVersion(100)) ||
                 (key.source() == QShader::MslShader && key.sourceVersion() == QShaderVersion(12))),
                "Unexpected RHI shader language/version/variant");

    const auto description = shader.description();
    const bool image = layout == ShaderLayout::Image;
    require(description.isValid() && (image && stage == QShader::FragmentStage ?
            description.combinedImageSamplers().size() == 1 : description.combinedImageSamplers().isEmpty()) &&
            description.storageBlocks().isEmpty() && description.pushConstantBlocks().isEmpty() &&
            description.storageImages().isEmpty() && description.separateImages().isEmpty() &&
            description.separateSamplers().isEmpty(), "Unexpected RHI shader bindings");
    const auto variables = [](const auto& actual, std::initializer_list<QShaderDescription::VariableType> types) {
        if (actual.size() != int(types.size())) return false;
        int location = 0;
        for (auto type : types) {
            const auto it = std::find_if(actual.cbegin(), actual.cend(),
                [&](const auto& variable) { return variable.location == location; });
            if (it == actual.cend() || it->type != type || !it->arrayDims.isEmpty()) return false;
            ++location;
        }
        return true;
    };
    using D = QShaderDescription;
    const auto line = layout == ShaderLayout::AnalyticLine;
    const auto boundary = layout == ShaderLayout::CoverageBoundary;
    const std::initializer_list<D::VariableType> boundaryVaryings{
        D::Vec4,D::Vec2,D::Vec2,D::Vec2,D::Vec2,D::Vec2,D::Vec2,D::Uint,D::Vec4,D::Vec4};
    require(variables(description.outputVariables(), image && stage == QShader::VertexStage ?
            std::initializer_list<D::VariableType>{D::Vec2} : (stage == QShader::VertexStage && line ?
            std::initializer_list<D::VariableType>{D::Vec4,D::Vec2,D::Vec2,D::Float,D::Uint} :
            (stage == QShader::VertexStage && boundary ? boundaryVaryings :
             std::initializer_list<D::VariableType>{D::Vec4}))), "RHI shader output layout mismatch");
    if (stage == QShader::VertexStage) {
        require(variables(description.inputVariables(), image ? std::initializer_list<D::VariableType>{D::Vec2,D::Vec2} : (line ?
                std::initializer_list<D::VariableType>{D::Vec2,D::Vec2,D::Float,D::Uint,D::Vec4} :
                (boundary ? std::initializer_list<D::VariableType>{D::Uint,D::Vec2,D::Vec2,D::Vec2,D::Vec2,
                    D::Vec2,D::Vec2,D::Vec4,D::Vec4,D::Vec4} : std::initializer_list<D::VariableType>{D::Vec2,D::Vec4}))) &&
                description.uniformBlocks().size() == 1, "RHI vertex input/uniform layout mismatch");
        const auto uniform = description.uniformBlocks().first();
        require(uniform.binding == 0 && uniform.descriptorSet == 0 && uniform.size == 64 &&
                uniform.members.size() == 1 && uniform.members.first().type == D::Mat4 &&
                uniform.members.first().offset == 0 && uniform.members.first().size == 64 &&
                uniform.members.first().matrixStride == 16 && !uniform.members.first().matrixIsRowMajor &&
                uniform.members.first().arrayDims.isEmpty() && uniform.members.first().structMembers.isEmpty(),
                "RHI uniform packing mismatch");
    } else {
        if (image) {
            const auto sampler = description.combinedImageSamplers().first();
            require(sampler.binding == 1 && sampler.descriptorSet == 0 && sampler.type == D::Sampler2D,
                    "RHI image sampler layout mismatch");
        }
        require(stage == QShader::FragmentStage && variables(description.inputVariables(), image ?
                std::initializer_list<D::VariableType>{D::Vec2} : (line ?
                std::initializer_list<D::VariableType>{D::Vec4,D::Vec2,D::Vec2,D::Float,D::Uint} :
                (boundary ? boundaryVaryings : std::initializer_list<D::VariableType>{D::Vec4}))) &&
                description.uniformBlocks().isEmpty(), "RHI fragment input layout mismatch");
    }
    return shader;
}

QShader resourceShader(const char* resource, QShader::Stage stage, ShaderLayout layout) {
    initializeResources();
    QFile file(QString::fromUtf8(resource));
    require(file.open(QIODevice::ReadOnly), "Missing embedded RHI shader resource");
    return checkedShader(file.readAll(), stage, layout);
}
}}}
