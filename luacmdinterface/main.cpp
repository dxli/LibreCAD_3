#include <lclua.h>

#include <cad/storage/documentimpl.h>
#include <fstream>
#include <memory>

#include <cad/storage/storagemanagerimpl.h>
#include <documentcanvas.h>
#include <drawables/gradientbackground.h>
#include <curl/curl.h>
#include <boost/program_options.hpp>
#include <boost/filesystem.hpp>
#include <managers/pluginmanager.h>
#include <managers/luacustomentitymanager.h>
#include <painters/createpainter.h>
#include <painters/rendererchoice.h>
#ifdef LC_WITH_LEGACY_RENDERER
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include "glreadback.h"
#include <painters/opengl/checkedfactory_p.h>
#endif
#ifdef LC_WITH_RHI_RENDERER
#include <QGuiApplication>
#include <documentpainter.h>
#include <renderer.h>
#include <buildidentity.h>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cad/primitive/line.h>
#endif

#include "dispatch.h"
#include "curlwrite.h"
#include "lifetime.h"
#include "moduleinventory.h"
#include "loadedwidgets.h"
#include "tga.h"

#if defined(LC_WITH_LEGACY_RENDERER) && (defined(__linux__) || defined(__APPLE__))
#include "resourcepaths.h"
#include <viewersettings.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <cstdint>
#endif
#endif

#ifdef LC_WITH_PYTHONSCRIPT
#include <lcpython.h>
#endif


namespace po = boost::program_options;

using LcPainter = lc::viewer::LcPainter;

static char const* const DEFAULT_OUT_FILENAME = "out.tga";
static const int DEFAULT_IMAGE_WIDTH = 400;
static const int DEFAULT_IMAGE_HEIGHT = 400;

static size_t WriteCallback(char* contents, size_t size, size_t nmemb, void* context) noexcept {
    if (!context) return 0;
    return lc::cli::appendCurlBytes(contents,size,nmemb,[&](const char* bytes, std::size_t count) {
        static_cast<std::string*>(context)->append(bytes,count);
    });
}

bool loadFile(const std::string& url, std::string& buffer) {
    std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> curl(curl_easy_init(),&curl_easy_cleanup);
    if (!curl) return false;
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &buffer);
    const auto result=curl_easy_perform(curl.get());
    if (result!=CURLE_OK) {
        std::cerr << "curl_easy_perform() failed: " << curl_easy_strerror(result) << std::endl;
        return false;
    }
    return true;
}

static FILE* openFileDialog(bool isOpening, const char* description, const char* mode) {
    std::string path;

    if(isOpening) {
        std::cout << "Enter path to open " << description << ": ";
    }
    else {
        std::cout << "Enter path to save " << description << ": ";
    }

    std::cin >> path;

    return fopen(path.c_str(), mode);
}

#if defined(LC_WITH_LEGACY_RENDERER) && (defined(__linux__) || defined(__APPLE__))
// Keep build-tree defaults and caller overrides, but never fall back to the
// original checkout when an installed executable is missing its own assets.
static bool configureInstalledResources() {
    namespace fs = boost::filesystem;
    try {
#ifdef __APPLE__
        std::uint32_t size = 1024;
        std::vector<char> buffer(size);
        if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
            buffer.resize(size);
            if (_NSGetExecutablePath(buffer.data(), &size) != 0)
                throw std::runtime_error("Unable to obtain executable path");
        }
        const fs::path executable = fs::canonical(buffer.data());
#else
        const fs::path executable = fs::canonical("/proc/self/exe");
#endif
        try {
            if (executable.parent_path() == fs::canonical(LC_CLI_BUILD_DIR)) return true;
        } catch (const fs::filesystem_error&) {
            // The build directory normally does not exist on an installed host.
        }
        const fs::path root = executable.parent_path() / LC_CLI_INSTALL_DATA_RELATIVE;
        auto& settings = lc::viewer::viewerModuleSettings();
        const auto useInstalled = [&](const char* key, const char* source, const char* dir) {
            const std::string current = settings.get(key)->getString();
            std::string path = current == source ? (root / dir).string() : current;
            // The legacy renderer concatenates resource names directly.
            if (!path.empty() && path.back() != '/') path += '/';
            if (path != current) {
                lc::storage::settings::StringSettingValue value(path);
                settings.set(key, value);
            }
        };
        useInstalled(SETTINGS_GL_SHADER_PATH, LC_CLI_SOURCE_SHADER_DIR, "shaders");
        useInstalled(SETTINGS_GL_FONT_PATH, LC_CLI_SOURCE_FONT_DIR, "fonts");
        const auto check = [&](const char* key, const char* name) {
            const fs::path path = fs::path(settings.get(key)->getString()) / name;
            std::ifstream input(path.string(), std::ios::binary);
            if (!fs::is_regular_file(path) || !input) {
                std::cerr << "Missing or unreadable OpenGL resource: " << path.string() << std::endl;
                return false;
            }
            return true;
        };
        return check(SETTINGS_GL_SHADER_PATH, "basic_shader.shader") &&
               check(SETTINGS_GL_SHADER_PATH, "color_vertex_shader.shader") &&
               check(SETTINGS_GL_SHADER_PATH, "thickline_shader.shader") &&
               check(SETTINGS_GL_SHADER_PATH, "dash_pattern_shader.shader") &&
               check(SETTINGS_GL_SHADER_PATH, "text_shader.shader") &&
               check(SETTINGS_GL_FONT_PATH, "ABeeZee-Regular.otf");
    } catch (const std::exception& error) {
        std::cerr << "Could not resolve OpenGL resources: " << error.what() << std::endl;
        return false;
    }
}
#endif

static int runCli(int argc, char** argv) {
    int width = DEFAULT_IMAGE_WIDTH;
    int height = DEFAULT_IMAGE_HEIGHT;
    std::string fIn;
    std::string fOut = DEFAULT_OUT_FILENAME;
    std::string fType;
    std::string renderer;
    std::string reportPath;

    // Read CMD options
    po::options_description desc("Allowed options");
    desc.add_options()
    ("renderer", po::value<std::string>(&renderer)->default_value("auto"), "Renderer: auto, legacy-opengl, vulkan or metal")
    ("renderer-report", po::value<std::string>(&reportPath), "Write RHI rendering evidence to this file")
    ("help", "produce help message")
    ("width,w", po::value<int>(&width), "(optional) Set output image width, example -w 350")
    ("height,h", po::value<int>(&height), "(optional) Set output image height, example -h 200")
    ("ifile,i", po::value<std::string>(&fIn), "(required) Set LUA input file name, example: -i file:myFile.lua")
    ("ofile,o", po::value<std::string>(&fOut), "(optional) Set output filename, default out.tga")
    ("otype,t", po::value<std::string>(&fType), "(optional) output file type (tga only)");

    po::variables_map vm;
    po::store(po::parse_command_line(argc, argv, desc), vm);
    po::notify(vm);

    if (vm.count("help") != 0u) {
#ifdef _WIN32
        if (!writeRendererModuleInventory()) {
            std::cerr << "Could not record loaded renderer modules\n";
            return 2;
        }
#endif
        std::cout << desc << "\n";
        return 1;
    }

    const auto extension=fType.empty() ? boost::filesystem::path(fOut).extension().string() : std::string{};
    if (!lc::cli::acceptsTga(fType,extension)) {
        std::cerr << "Unsupported output format: only TGA is supported" << std::endl;
        return 1;
    }

    std::size_t pixelBytes=0;
    if (!lc::cli::tgaByteCount(width,height,pixelBytes)) {
        std::cerr << "Invalid TGA image dimensions" << std::endl;
        return 1;
    }

    if (fIn.empty()) {
        std::cerr << "Input filename cannot be empty" << std::endl;
        std::cout << desc << "\n";
        return 1;
    }

    const auto runtime = lc::cli::chooseScriptRuntime(fIn);
    if (runtime == lc::cli::ScriptRuntime::Unknown) {
        std::cerr << "Unrecognized script suffix (expected .lua or .py) in: " << fIn << std::endl;
        return 1;
    }
#ifndef LC_WITH_PYTHONSCRIPT
    if (runtime == lc::cli::ScriptRuntime::Python) {
        std::cerr << "Python scripting was not compiled in (rebuild with WITH_PYTHONSCRIPT=ON): " << fIn << std::endl;
        return 1;
    }
#endif
    std::string code;
    if (!loadFile(fIn, code)) {
        std::cerr << "No script code was loaded" << std::endl;
        return 1;
    }


    // Create Librecad document
    auto _storageManager = std::make_shared<lc::storage::StorageManagerImpl>();
    auto _document = std::make_shared<lc::storage::DocumentImpl>(_storageManager);
    auto _canvas = std::make_shared<lc::viewer::DocumentCanvas>(_document);

    // Add background
    auto _gradientBackground = std::make_shared<lc::viewer::drawable::GradientBackground>(lc::Color(0x90, 0x90, 0x90),
                               lc::Color(0x00, 0x00, 0x00));
    _canvas->background().connect<lc::viewer::drawable::GradientBackground, &lc::viewer::drawable::GradientBackground::draw>(_gradientBackground.get());

    // The host owns the device; the canvas borrows the painter only while rendering.
    using namespace lc::viewer::render;
    const auto choice=selectRenderer(renderer,compiledRendererOptions());
    const bool useRhi=choice != RendererChoice::Legacy;
    if (!reportPath.empty() && !useRhi) {
        std::cerr << "Renderer reports require an explicit RHI renderer" << std::endl;
        return 1;
    }
#ifdef LC_WITH_LEGACY_RENDERER
    GLFWwindow* window=nullptr;
    bool glfwStarted=false;
    auto closeGl=lc::cli::onScopeExit([&] {
        if (window) glfwDestroyWindow(window);
        if (glfwStarted) glfwTerminate();
    });
#endif
#ifdef LC_WITH_RHI_RENDERER
    int qtArgc=1;
    char* qtArgv[]={argv[0],nullptr};
    std::unique_ptr<QGuiApplication> app;
    std::unique_ptr<lc::rhi::OffscreenRenderer> rhi;
    lc::viewer::render::RecordingAdapter* rhiPainter=nullptr;
#endif
    std::unique_ptr<LcPainter> lcPainter;
    auto detachPainter=lc::cli::onScopeExit([&] { _canvas->setPainter(nullptr); });
    if (!useRhi) {
#ifdef LC_WITH_LEGACY_RENDERER
#if defined(__linux__) || defined(__APPLE__)
        if (!configureInstalledResources()) return 1;
#endif
        if(!glfwInit()) {
            LOG_ERROR << "Failed to initialize GLFW";
            return -1;
        }


        glfwStarted=true;
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
#ifdef __APPLE__
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#else
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif
        glfwWindowHint(GLFW_DOUBLEBUFFER, GLFW_TRUE);
        glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, true);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);

        window = glfwCreateWindow(width, height, "LibreCAD", nullptr, nullptr);
        if(window == nullptr) {
            const char* description;
            glfwGetError(&description);
            LOG_ERROR << "Failed opening GLFW: " << description << std::endl;
            return -1;
        }


        glfwMakeContextCurrent(window);

        glewExperimental = GL_TRUE;
        GLenum err = glewInit();

        if (err != GLEW_OK) {
            LOG_ERROR << "GLEW Error: " << glewGetErrorString(err) << std::endl;
            return 1;
        }
        // GLEW may leave GL_INVALID_ENUM after probing extensions in a core
        // context. Clear that known probe error here, before painter work; do not
        // discard unrelated initialization or later rendering errors.
        if (!lc::cli::clearGlewProbeError()) {
            LOG_ERROR << "Unexpected OpenGL error after GLEW initialization";
            return 1;
        }
        if (!GLEW_VERSION_2_1) {
            LOG_ERROR << "OpenGL version 2.1 is not available" << std::endl;
            return 1;
        }

        GLboolean doubleBuffered=GL_FALSE;
        glGetBooleanv(GL_DOUBLEBUFFER, &doubleBuffered);
        if (glGetError()!=GL_NO_ERROR || doubleBuffered!=GL_TRUE) {
            std::cerr << "A double-buffered OpenGL context is required" << std::endl;
            return 1;
        }

        GLint viewportLimit[2]={0,0};
        glGetIntegerv(GL_MAX_VIEWPORT_DIMS, viewportLimit);
        if (glGetError()!=GL_NO_ERROR ||
                !lc::cli::framebufferFits(width,height,viewportLimit[0],viewportLimit[1])) {
            std::cerr << "Requested image exceeds OpenGL viewport limits" << std::endl;
            return 1;
        }

        LOG_INFO << (char*) glGetString(GL_VERSION) << std::endl;

        try {
            lcPainter.reset(lc::viewer::createCheckedOpenGLPainter(width, height));
            lcPainter->create_resources();
        } catch (const std::exception& error) {
            std::cerr << "Could not initialize OpenGL painter: " << error.what() << std::endl;
            return 1;
        }


#endif
    } else {
#ifdef LC_WITH_RHI_RENDERER
        // Qt receives only the program name; Boost owns the CLI arguments.
        app=std::make_unique<QGuiApplication>(qtArgc,qtArgv);
        const auto api=choice == lc::viewer::render::RendererChoice::Metal
            ? lc::rhi::Api::Metal : lc::rhi::Api::Vulkan;
        rhi=lc::rhi::createOffscreenRenderer(api);
        auto painter=lc::rhi::createDocumentPainter();
        rhiPainter=painter.get();
        lcPainter=std::move(painter);
#endif
    }
    _canvas->setPainter(lcPainter.get());

    // Set device width/height
    _canvas->newDeviceSize(width, height);
    lcPainter->new_device_size(width, height);

    // ---- Runtime dispatch by URL path suffix (phase 2 slice 2.1) -----------
    // .lua → existing LCLua path (verbatim; Lua behavior is a hard plan
    //        constraint — preserve exactly).
    // .py  → new LCPython path, gated on LC_WITH_PYTHONSCRIPT so
    //        WITH_PYTHONSCRIPT=OFF builds still work.
    // Query/fragment are stripped before matching (dispatch.h) so
    // `file:test.py?flavor=old` picks Python rather than Unknown.

    if (runtime == lc::cli::ScriptRuntime::Lua) {
        // Verbatim from the pre-slice-2.1 path — Lua behavior unchanged.
        kaguya::State luaState;

        lc::lua::PluginManager pluginManager(luaState.state(), "cli");
        pluginManager.loadPlugins();

        auto lcLua = lc::lua::LCLua(luaState.state());
        lcLua.setF_openFileDialog(&openFileDialog);
        lcLua.addLuaLibs();
        lcLua.importLCKernel();
        lcLua.setDocument(_document);

        std::string out = code.empty() ? std::string{} : lcLua.runString(code.c_str());
        if (!out.empty()) {
            std::cerr << out << std::endl;
            return 2;
        }
    }
#ifdef LC_WITH_PYTHONSCRIPT
    else if (runtime == lc::cli::ScriptRuntime::Python) {
        // Parity with the Lua path: PythonInit + fresh namespace +
        // setDocument. `document` is the ONLY name injected, matching
        // LCLua::setDocument's single-binding contract (plan sub-plan 2.2).
        // The CLI evaluates the requested script directly; GUI plugins and
        // operation discovery are initialized by LuaInterface.
        lc::python::PythonInit::configureForApplication();
        lc::python::LCPython lcpy;
        auto ns = lcpy.makeNamespace();
        lcpy.setDocument(ns, _document);

        const std::string out = code.empty() ? std::string{} : lcpy.runString(code.c_str(), ns);
        if (!out.empty()) {
            // Same exit code contract as the Lua path (:199-203): script
            // error → stderr + exit 2.
            std::cerr << out << std::endl;
            return 2;
        }
    }
#endif

    _canvas->autoScale(*lcPainter);
    lcPainter->clear(0,0,0);

    _canvas->render(*lcPainter, lc::viewer::VIEWER_BACKGROUND);
    _canvas->render(*lcPainter, lc::viewer::VIEWER_DOCUMENT);
    _canvas->render(*lcPainter, lc::viewer::VIEWER_FOREGROUND);

    int result=0;
    try {
        std::vector<std::uint8_t> pixels(pixelBytes);
        if (useRhi) {
#ifdef LC_WITH_RHI_RENDERER
            auto completed=rhi->render(rhiPainter->prepareFrame());
            if (!completed.targetReady || completed.width!=width || completed.height!=height ||
                    completed.rgba.size()!=std::size_t(width)*height*4)
                throw std::runtime_error("Invalid RHI readback");
            rhiPainter->acceptSnapshot(std::move(completed));
            const auto& image=*rhiPainter->completedSnapshot();
            for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
                const auto src=(std::size_t(height-1-y)*width+x)*4;
                const auto dst=(std::size_t(y)*width+x)*3;
                pixels[dst]=image.rgba[src+2]; pixels[dst+1]=image.rgba[src+1]; pixels[dst+2]=image.rgba[src];
            }
#endif
        } else {
#ifdef LC_WITH_LEGACY_RENDERER
            int framebufferWidth=0, framebufferHeight=0;
            glfwGetFramebufferSize(window,&framebufferWidth,&framebufferHeight);
            if (!lc::cli::framebufferFits(width,height,framebufferWidth,framebufferHeight) ||
                    !lc::cli::readTightBgr(width,height,pixels.data(),GL_BACK))
                throw std::runtime_error("Could not read the OpenGL framebuffer");
#endif
        }
        std::ofstream out(fOut,std::ios::binary);
        if (!out || !lc::cli::writeTga(out,width,height,pixels)) result=1;
        if (out.is_open()) { out.close(); if (!out) result=1; }
        if (result) std::cerr << "Could not write TGA output: " << fOut << std::endl;
#ifdef LC_WITH_RHI_RENDERER
        if (!result && !reportPath.empty()) {
            const auto device=rhi->deviceInfo();
            QJsonObject model{{"entityCount",int(_document->entityContainer().asVector().size())}};
            for (const auto& entity : _document->entityContainer().asVector()) {
                if (const auto line=std::dynamic_pointer_cast<const lc::entity::Line>(entity)) {
                    const auto end=line->end();
                    model.insert("lineEndpoint",QJsonArray{end.x(),end.y()});
                }
            }
            const auto json=QJsonDocument(QJsonObject{{"schema",1},{"kind","cli-smoke"},
                {"width",width},{"height",height},{"device",lc::rhi::deviceIdentity(device)},
                {"model",model},{"widgetsLoaded",lc::cli::widgetsLoaded()},
                {"build",lc::rhi::buildIdentity()}}).toJson();
            QFile report(QString::fromStdString(reportPath));
            if (!report.open(QIODevice::WriteOnly) || report.write(json)!=json.size() || !report.flush()) {
                std::cerr << "Could not write renderer report: " << reportPath << std::endl;
                result=1;
            }
        }
#endif
    } catch (const std::exception& error) {
        std::cerr << "Could not produce TGA output: " << error.what() << std::endl;
        result=1;
    }
#ifdef LC_WITH_LEGACY_RENDERER
    if (!useRhi) glfwSwapBuffers(window);
#endif

    // Phase 6 PR-6.1 — was `LuaCustomEntityManager::getInstance().removePlugins()`.
    // In luacmdinterface this call happened at process exit (single-shot
    // CLI tool), so the behavior wasn't harmful the way the ~LuaInterface
    // call in lcUI was.  Kept the removal for consistency: the manager's
    // own static destructor clears its map at process exit, so this call
    // is redundant here and misleading (implies per-window cleanup which
    // was the source of the multi-window bug).
    return result;
}

// Unwind the renderer and context before reporting startup or rendering errors.
int main(int argc, char** argv) {
    try { return runCli(argc, argv); }
    catch (const std::exception& error) {
        std::cerr << "LibreCAD CLI failed: " << error.what() << std::endl;
    }
    catch (...) {
        std::cerr << "LibreCAD CLI failed with an unknown exception" << std::endl;
    }
    return 1;
}
