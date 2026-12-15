#pragma once

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <dlfcn.h>
#endif
#include <cstring>

namespace lc { namespace cli {
// Observe the process without loading Qt Widgets as a side effect.
inline bool widgetsLoaded() {
#ifdef _WIN32
    return GetModuleHandleW(L"Qt6Widgets.dll") != nullptr || GetModuleHandleW(L"Qt6Widgetsd.dll") != nullptr;
#elif defined(__APPLE__)
    for (uint32_t i=0;i<_dyld_image_count();++i) {
        const char* name=_dyld_get_image_name(i);
        if (name && std::strstr(name,"/QtWidgets.framework/")) return true;
    }
    return false;
#else
    void* handle = dlopen("libQt6Widgets.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (handle) dlclose(handle);
    return handle != nullptr;
#endif
}
}}
