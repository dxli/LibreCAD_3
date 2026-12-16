#include "viewersettings.h"
#include "fontdirectory.h"
#include <painters/opengl/resources/res.h>
using namespace lc::storage::settings;

auto shaderpath = StringSettingValue(lc::viewer::opengl::SHADER_PATH);
auto fontpath = StringSettingValue(lc::viewer::opengl::FONT_PATH);


ModuleSettings lc::viewer::viewerSettings({
    {SETTINGS_GL_SHADER_PATH, &shaderpath},
    {SETTINGS_GL_FONT_PATH, &fontpath}
});

std::string lc::viewer::configuredFontDirectory() {
    return viewerModuleSettings().get(SETTINGS_GL_FONT_PATH)->getString();
}

std::string lc::viewer::defaultFontDirectory() { return lc::viewer::opengl::FONT_PATH; }

ModuleSettings& lc::viewer::viewerModuleSettings() { return viewerSettings; }

