cmake_minimum_required(VERSION 3.28)
PROJECT (LC)

message("***** LibreCAD Qt user interface *****")

set (CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Find includes in corresponding build directories
set(CMAKE_INCLUDE_CURRENT_DIR ON)
# to allow Qt qrc files
set(CMAKE_AUTORCC ON)

# Instruct CMake to run moc automatically when needed.
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)

# OpenGLWidgets is asked for explicitly: Qt6 split QOpenGLWidget out of
# QtWidgets into its own module, and lcadviewer.h derives from it. It has been
# resolving through another component's transitive link, which is luck rather
# than a dependency.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Svg UiTools Widgets)
if(WITH_LEGACY_OPENGL_RENDERER)
    find_package(Qt6 REQUIRED COMPONENTS OpenGL OpenGLWidgets)
    find_package(OpenGL REQUIRED)
endif()
if(APPLE AND WITH_RHI_RENDERER)
    # Imported Qt targets are directory scoped, so adapt this host's target too.
    include("${CMAKE_SOURCE_DIR}/lcrenderer/rhi/spike/cmake/LegacyQtMacSdk.cmake")
    lc_spike_sdk_has_agl("${Qt6_VERSION}" _ui_agl)
    lc_spike_legacy_qt_agl("${Qt6_VERSION}" "${_ui_agl}" _ui_agl_omitted)
endif()

# HEADERS
set(UI_hdrs
cadmdichild.h
const.h
luainterface.h
lcadviewer.h
interactiveviewer.h
rendererselection.h
renderersmoke.h
glewsupport.h
lcadviewerproxy.h
lcadmodelviewerimpl.h
lcadpaperviewerimpl.h
lcadmodelviewer.h
lcadpaperviewer.h
mainwindow.h
windowmanager.h
operationloader.h
propertyeditor.h
widgets/clicommand.h
widgets/scriptdock.h
widgets/toolbar.h
widgets/guiAPI/toolbartab.h
widgets/layers.h
widgets/layermodel.h
widgets/linepatternselect.h
widgets/linepatternpainter.h
widgets/linepatternpathpart.h
widgets/linepatternmodel.h
widgets/linewidthselect.h
widgets/colorselect.h
widgets/widgettitlebar.h
widgets/guiAPI/menu.h
widgets/guiAPI/menuitem.h
widgets/guiAPI/toolbarbutton.h
widgets/guiAPI/toolbargroup.h
widgets/guiAPI/inputguicontainer.h
widgets/guiAPI/dialogwidget.h
widgets/guiAPI/inputgui.h
widgets/guiAPI/textgui.h
widgets/guiAPI/buttongui.h
widgets/guiAPI/checkboxgui.h
widgets/guiAPI/horizontalgroupgui.h
widgets/guiAPI/lwvertexgroup.h
widgets/guiAPI/radiobuttongui.h
widgets/guiAPI/radiogroupgui.h
widgets/guiAPI/coordinategui.h
widgets/guiAPI/anglegui.h
widgets/guiAPI/slidergui.h
widgets/guiAPI/comboboxgui.h
widgets/guiAPI/numbergui.h
widgets/guiAPI/colorgui.h
widgets/guiAPI/entitygui.h
widgets/guiAPI/listgui.h
widgets/guiAPI/entitynamevisitor.h
widgets/guiAPI/lineselectgui.h
widgets/customizeToolbar/operationdragmodel.h
widgets/customizeToolbar/operationdropmodel.h
widgets/customizeToolbar/iconlist.h
widgets/customizeToolbar/deleteiconarea.h
widgets/customizeToolbar/customizetoolbar.h
widgets/customizeToolbar/customizeparenttab.h
widgets/customizeToolbar/customizegrouptab.h
lua/guibridge.h
dialogs/addlayerdialog.h
dialogs/addlinepatterndialog.h
dialogs/linepatternmanager.h
dialogs/aboutdialog.h
dialogs/textdialog.h
managers/uisettings.h
managers/hookmanager.h
managers/contextmenumanager.h
managers/copymanager.h
managers/metainfomanager.h)

set(UI_BINDING_srcs
lua/guibridge.cpp
managers/copymanager.cpp
)

set(UI_srcs
# Schedule template-heavy dialogs/settings before the small widget sources.
dialogs/textdialog.cpp
managers/uisettings.cpp
managers/contextmenumanager.cpp
cadmdichild.cpp
main.cpp
rendererselection.cpp
renderersmoke.cpp
luainterface.cpp
lcadviewer.cpp
interactiveviewer.cpp
glewsupport.cpp
lcadviewerproxy.cpp
lcadmodelviewerimpl.cpp
lcadpaperviewerimpl.cpp
lcadmodelviewer.cpp
lcadpaperviewer.cpp
mainwindow.cpp
windowmanager.cpp
operationloader.cpp
propertyeditor.cpp
ui/resource.qrc
widgets/clicommand.cpp
widgets/scriptdock.cpp
widgets/toolbar.cpp
widgets/guiAPI/toolbartab.cpp
widgets/layers.cpp
widgets/layermodel.cpp
widgets/linepatternselect.cpp
widgets/linepatternpainter.cpp
widgets/linepatternpathpart.cpp
widgets/linepatternmodel.cpp
widgets/linewidthselect.cpp
widgets/colorselect.cpp
widgets/widgettitlebar.cpp
widgets/guiAPI/lineselectgui.cpp
widgets/guiAPI/menu.cpp
widgets/guiAPI/menuitem.cpp
widgets/guiAPI/toolbarbutton.cpp
widgets/guiAPI/toolbargroup.cpp
widgets/guiAPI/inputguicontainer.cpp
widgets/guiAPI/dialogwidget.cpp
widgets/guiAPI/inputgui.cpp
widgets/guiAPI/textgui.cpp
widgets/guiAPI/buttongui.cpp
widgets/guiAPI/checkboxgui.cpp
widgets/guiAPI/horizontalgroupgui.cpp
widgets/guiAPI/lwvertexgroup.cpp
widgets/guiAPI/radiobuttongui.cpp
widgets/guiAPI/radiogroupgui.cpp
widgets/guiAPI/coordinategui.cpp
widgets/guiAPI/anglegui.cpp
widgets/guiAPI/slidergui.cpp
widgets/guiAPI/comboboxgui.cpp
widgets/guiAPI/numbergui.cpp
widgets/guiAPI/colorgui.cpp
widgets/guiAPI/entitygui.cpp
widgets/guiAPI/listgui.cpp
widgets/guiAPI/entitynamevisitor.cpp
widgets/customizeToolbar/operationdragmodel.cpp
widgets/customizeToolbar/operationdropmodel.cpp
widgets/customizeToolbar/iconlist.cpp
widgets/customizeToolbar/deleteiconarea.cpp
widgets/customizeToolbar/customizetoolbar.cpp
widgets/customizeToolbar/customizeparenttab.cpp
widgets/customizeToolbar/customizegrouptab.cpp
dialogs/aboutdialog.cpp
dialogs/addlayerdialog.cpp
dialogs/addlinepatterndialog.cpp
dialogs/linepatternmanager.cpp
managers/hookmanager.cpp
managers/metainfomanager.cpp
)

# Phase 3 PR-3.2 — lcgui embedded Python module.  Compiled into lcui
# only when WITH_PYTHONSCRIPT=ON (the file itself is #ifdef-guarded, so
# an unconditional add here would still build cleanly on OFF, but
# adding conditionally avoids any pybind11 include-path requirement
# leaking into the OFF-build).
if(WITH_PYTHONSCRIPT)
    list(APPEND UI_BINDING_srcs python/pyguibridge.cpp)
    list(INSERT UI_srcs 3 python/pyeventhooks.cpp python/pypluginloader.cpp python/pyruntimesmoke.cpp)
    list(APPEND UI_hdrs python/pyguibridge.h)
    # Phase 5 PR-5.1 — hook installer for lc.event.register/deregister.
    list(APPEND UI_hdrs python/pyeventhooks.h)
    # Phase 5 PR-5.5 — Python plugin loader.
    list(APPEND UI_hdrs python/pypluginloader.h)
    # Actual installed-artifact import/plugin/document smoke used by CI.
    list(APPEND UI_hdrs python/pyruntimesmoke.h)
endif()

qt_wrap_ui(UI_HEADERS
mainwindow.ui
widgets/clicommand.ui
widgets/scriptdock.ui
widgets/toolbar.ui
widgets/guiAPI/toolbartab.ui
widgets/guiAPI/dialogwidget.ui
widgets/guiAPI/textgui.ui
widgets/guiAPI/coordinategui.ui
widgets/guiAPI/anglegui.ui
widgets/guiAPI/slidergui.ui
widgets/guiAPI/comboboxgui.ui
widgets/guiAPI/numbergui.ui
widgets/guiAPI/colorgui.ui
widgets/guiAPI/entitygui.ui
widgets/guiAPI/listgui.ui
widgets/customizeToolbar/customizetoolbar.ui
widgets/layers.ui
widgets/linepatternpathpart.ui
dialogs/textdialog.ui
dialogs/addlayerdialog.ui
dialogs/addlinepatterndialog.ui
dialogs/linepatternmanager.ui)

qt_add_resources(UI_RESOURCES
ui/resource.qrc)

# cadmdichild.h, luainterface.h and several widgets/guiAPI headers include
# <lcscripting/...> unconditionally (lcscripting is a Lua/Python-neutral
# layer, so this isn't behind WITH_PYTHONSCRIPT). This directory only ever
# got the repo root on its include path incidentally, through
# lcpythonscript's target_include_directories(... PUBLIC ...) when
# WITH_PYTHONSCRIPT links it in -- so it silently broke the moment a build
# turns Python scripting off, which is exactly what the Windows/Conan build
# does. Same fix, same reason, as lcadluascript's identical line.
include_directories("${CMAKE_SOURCE_DIR}")  # for <lcscripting/…>

# Eigen 3
find_package(Eigen3 REQUIRED)
if(CMAKE_COMPILER_IS_GNUCXX)
    include_directories(SYSTEM ${EIGEN3_INCLUDE_DIR})
else()
    include_directories(${EIGEN3_INCLUDE_DIR})
endif()

# Boost logging
find_package(Boost 1.54.0 REQUIRED COMPONENTS log)
FIND_PACKAGE (Threads)
if (NOT MSVC)
include_directories(${Boost_INCLUDE_DIRS})
link_directories(${Boost_LIBRARY_DIRS})
endif()

#Lua
# Lua 5.3 or newer.  Was EXACT 5.3, which made the build unusable on any
# distribution shipping a newer Lua (Homebrew now defaults to 5.5).
# kaguya supports 5.4+ as of the submodule bump in this commit.
find_package(Lua 5.3 REQUIRED)
include_directories(${LUA_INCLUDE_DIR})
link_directories(${LUA_LIBRARY_DIRS})

#RapidJSON
find_package(RapidJSON)
include_directories(${RAPIDJSON_INCLUDE_DIRS})

# BUILDING CONFIG
# SEPARATE BUILDING FLAG
set(SEPARATE_BUILD OFF)

# GLEW library-------------------------

#cmake_policy(SET CMP0074 OLD)
if(WITH_LEGACY_OPENGL_RENDERER)
    find_package(GLEW REQUIRED)
else()
    list(REMOVE_ITEM UI_srcs glewsupport.cpp)
endif()

include_directories(
    ${GLEW_INCLUDE_DIR})
#--------------------------------------------------



if (SEPARATE_BUILD STREQUAL "ON")
    include_directories("${CMAKE_SOURCE_DIR}/../lckernel")
    include_directories("${CMAKE_SOURCE_DIR}/../third_party")
    include_directories("${CMAKE_SOURCE_DIR}/../persistence")
    include_directories("${CMAKE_SOURCE_DIR}/../lcviewernoqt")
    include_directories("${CMAKE_SOURCE_DIR}/../lcviewerqt")
    include_directories("${CMAKE_SOURCE_DIR}/../lcadluascript")
    include_directories("${CMAKE_SOURCE_DIR}/../lcUI")
    include_directories("${CMAKE_SOURCE_DIR}/../third_party/kaguya/include")
else() 
    include_directories("${CMAKE_SOURCE_DIR}/lckernel")
    include_directories("${CMAKE_SOURCE_DIR}/third_party")
    include_directories("${CMAKE_SOURCE_DIR}/persistence")
    include_directories("${CMAKE_SOURCE_DIR}/lcviewernoqt")
    include_directories("${CMAKE_SOURCE_DIR}/lcviewerqt")
    include_directories("${CMAKE_SOURCE_DIR}/lcadluascript")
    include_directories("${CMAKE_SOURCE_DIR}/lcUI")
    include_directories("${CMAKE_SOURCE_DIR}/third_party/kaguya/include")
endif()

link_directories(${PANGO_LIBRARY_DIRS})

set(EXTRA_LIBS
        lcluascript
        lcviewernoqt
        persistence
        lckernel
        ${LUA_LIBRARIES}
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::UiTools
		Qt6::Svg
        ${APR_LIBRARIES})

if(WITH_LEGACY_OPENGL_RENDERER)
    list(APPEND EXTRA_LIBS lcviewer_opengl OpenGL::GL GLEW::GLEW Qt6::OpenGL Qt6::OpenGLWidgets)
endif()

if(WITH_RHI_RENDERER)
    list(APPEND UI_srcs rhisurface.cpp)
    list(APPEND UI_hdrs rhisurface.h)
    # Qt 6.8 can export this target from Qt6Gui without a GuiPrivate package.
    if(NOT TARGET Qt6::GuiPrivate)
        find_package(Qt6 ${Qt6_VERSION} EXACT REQUIRED COMPONENTS GuiPrivate)
    endif()
    list(APPEND EXTRA_LIBS lcrenderer_rhi Qt6::GuiPrivate)
endif()

# Phase 3 PR-3.1 — ScriptDock's Python leg needs lcpythonscript +
# pybind11::embed on WITH_PYTHONSCRIPT=ON builds. The lcpythonscript target
# propagates LC_WITH_PYTHONSCRIPT to its consumers, so linking it enables the
# #ifdef in scriptdock.{h,cpp} and supplies the required libraries. When
# WITH_PYTHONSCRIPT=OFF, the Python code paths compile out and no link is needed.
if(WITH_PYTHONSCRIPT)
    set(EXTRA_LIBS "${EXTRA_LIBS}" lcpythonscript pybind11::embed)
    if(APPLE)
        include_directories("${CMAKE_SOURCE_DIR}/lcadpythonscript")
    else()
        include_directories("${CMAKE_SOURCE_DIR}/lcadpythonscript")
    endif()
endif()

if (MSVC)
    set(EXTRA_LIBS "${EXTRA_LIBS}" Boost::log)
    find_package(RapidJSON REQUIRED)
    include_directories("${RapidJSON_INCLUDE_DIR}")
endif()

# Keep template-heavy bindings/serialization separately schedulable, without
# recompiling any group for the application and optional test library. Split
# plain widgets out so each cold build command fits its existing bound. The
# root group alone owns all Qt-generated code and headers.
set(UI_WIDGET_srcs ${UI_srcs})
list(FILTER UI_WIDGET_srcs INCLUDE REGEX "^widgets/.*\\.cpp$")
list(REMOVE_ITEM UI_srcs ${UI_WIDGET_srcs})
add_library(lcui_objects OBJECT ${UI_srcs} ${UI_hdrs} ${UI_HEADERS} ${UI_RESOURCES})
add_library(lcui_bindings_objects OBJECT ${UI_BINDING_srcs})
add_library(lcui_widgets_objects OBJECT ${UI_WIDGET_srcs})
set_target_properties(lcui_bindings_objects lcui_widgets_objects PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
add_dependencies(lcui_widgets_objects lcui_objects) # UIC headers exist before widget compilation.
foreach(ui_objects lcui_objects lcui_bindings_objects lcui_widgets_objects)
    if(WITH_LEGACY_OPENGL_RENDERER)
        target_compile_definitions(${ui_objects} PRIVATE LC_WITH_LEGACY_RENDERER)
    endif()
    if(WITH_RHI_RENDERER)
        target_compile_definitions(${ui_objects} PRIVATE LC_WITH_RHI_RENDERER)
    endif()
    set_target_properties(${ui_objects} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    # These objects are lcui's own (and librecad's), so they compile as the
    # exporting side of lcui_api.h; lcui's consumers see only LC_UI_SHARED.
    target_compile_definitions(${ui_objects} PRIVATE LC_UI_SHARED lcui_EXPORTS)
    # kaguya's headers use uint8_t without including <cstdint>; see the top-level
    # CMakeLists.txt. Applied here rather than project-wide so it cannot reach a C
    # compilation, where forcing a C++ header is a hard error.
    target_compile_options(${ui_objects} PRIVATE ${LIBDXFRW_KAGUYA_CSTDINT})
    lc_parallel_msvc_compile(${ui_objects})
    target_link_libraries(${ui_objects} PRIVATE ${EXTRA_LIBS})
    if(WITH_PYTHONSCRIPT)
        add_dependencies(${ui_objects} lcuipy_build_tree)
    endif()
endforeach()
if(LC_RENDERER_SOURCE_PCH AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND
        CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    # Private caches reduce cold source-profile compilation of the shared UI
    # objects. Keep Qt and Python headers out of the cache to preserve include order.
    foreach(ui_objects lcui_objects lcui_widgets_objects)
        target_precompile_headers(${ui_objects} PRIVATE <Eigen/Dense> <memory> <string> <vector>)
    endforeach()
endif()
set(UI_OBJECTS $<TARGET_OBJECTS:lcui_objects> $<TARGET_OBJECTS:lcui_bindings_objects> $<TARGET_OBJECTS:lcui_widgets_objects>)

# Create library for unit tests without recompiling the application sources.
if(WITH_UNITTESTS)
    add_library(lcui SHARED ${UI_OBJECTS})
    set_target_properties(lcui PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    target_compile_definitions(lcui PUBLIC LC_UI_SHARED)
    target_link_libraries(lcui ${EXTRA_LIBS})
endif(WITH_UNITTESTS)

if (MSVC)
    add_executable(librecad ${UI_OBJECTS})
else()
    set(UI_icon "${CMAKE_SOURCE_DIR}/res/librecad.rc")
    add_executable(librecad ${UI_icon} ${UI_OBJECTS})
endif()

set_target_properties(librecad PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_link_libraries(librecad ${EXTRA_LIBS} ${Boost_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT}
${GLEW_LIBRARY})

if(WITH_PYTHONSCRIPT AND WITH_PERSISTENCE)
    set_source_files_properties(python/pyruntimesmoke.cpp PROPERTIES
        COMPILE_DEFINITIONS LC_PYTHON_SMOKE_WITH_PERSISTENCE)
endif()

# Boost.System has been header-only since Boost 1.69, and 1.92 ships no
# libboost_system at all -- a literal -lboost_system here failed the final link
# with "library 'boost_system' not found".  Link the imported target when Boost
# defines one, which covers both the old real library and the modern stub, and
# nothing otherwise.
if(TARGET Boost::system)
    target_link_libraries(librecad Boost::system)
endif()

if (MSVC)
    target_link_libraries(librecad Boost::log)
    if(WITH_LEGACY_OPENGL_RENDERER)
        target_link_libraries(librecad GLEW::GLEW)
    endif()
    message(CMAKE_INSTALL_BINDIR="${CMAKE_INSTALL_BINDIR}")
endif()

# INSTALLATION
install(TARGETS librecad
    ${LC_INSTALL_RUNTIME_DEPENDENCY_SET_ARGS}
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if (NOT MSVC)
	install(DIRECTORY "${CMAKE_SOURCE_DIR}/lcUI/ui" DESTINATION "${CMAKE_INSTALL_DATADIR}/librecad/lcUI")
	install(FILES default_ui_settings.json settings_schema.json
		DESTINATION "${CMAKE_INSTALL_DATADIR}/librecad/lcUI")
else()
	install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/ui"
		DESTINATION "${CMAKE_INSTALL_BINDIR}/lcUI")
	install(FILES default_ui_settings.json settings_schema.json
		DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
# SETTINGS_PATH is the runtime lookup path baked into the binary and is
# intentionally empty for portable mode, so it can't be used as a build-time
# copy destination (file(COPY) rejects an empty DESTINATION).  Copy next to
# the executable instead, which is where portable mode expects them.
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/default_ui_settings.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/settings_schema.json" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

# WinDeployQt runs after the build and before CPack. Include its Qt DLL/plugin
# tree in the normal install so the NSIS package is self-contained; target DLLs
# installed above may be copied again with identical contents. CPack stages
# beneath this same bin directory: never traverse its current or stale payload.
if(MSVC)
    # A clean staged UI must find the native QPA plugin beside the executable.
    # Qt searches the application directory's platforms subdirectory by default.
    if(WITH_RHI_RENDERER)
        if(NOT TARGET Qt6::QWindowsIntegrationPlugin)
            message(FATAL_ERROR "The selected Qt SDK lacks the Windows platform plugin")
        endif()
        install(FILES "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
            DESTINATION "${CMAKE_INSTALL_BINDIR}/platforms")
    endif()
    install(DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/"
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
        FILES_MATCHING PATTERN "*.dll"
        PATTERN "_CPack_Packages" EXCLUDE)
    install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/qt.conf"
        DESTINATION "${CMAKE_INSTALL_BINDIR}" OPTIONAL)
endif()
