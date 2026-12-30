#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]



add_executable(Mupen64RR_Views_Win32 WIN32
    # headers
    "Common.hpp"
    "PCH.hpp"
    "ThreadPool.hpp"
    "HotkeyUtils.hpp"
    "CaptureManager.hpp"
    "components/CoreUtils.hpp"
    "components/Validators.hpp"
    "components/PianoRoll.hpp"
    "components/RecentItems.hpp"
    "components/UpdateChecker.hpp"
    "Loggers.hpp"
    "components/Cheats.hpp"
    "components/ConfigDialog.hpp"
    "components/CrashManager.hpp"
    "components/Dispatcher.hpp"
    "components/MGECompositor.hpp"
    "components/MovieDialog.hpp"
    "components/RomBrowser.hpp"
    "components/Seeker.hpp"
    "components/Statusbar.hpp"
    "components/StatusbarOld.hpp"
    "components/FilePicker.hpp"
    "components/CLI.hpp"
    "components/HotkeyTracker.hpp"
    "components/CommandPalette.hpp"
    "components/ParameterPalette.hpp"
    "components/TextEditDialog.hpp"
    "components/Toasts.hpp"
    "components/ReorderableListView.hpp"
    "action/ActionMenu.hpp"
    "action/AppActions.hpp"
    "Main.hpp"
    "Locales.hpp"
    "lua/LuaTypes.hpp"
    "lua/LuaRealm.hpp"
    "lua/LuaThread.hpp"
    "lua/LuaWindow.hpp"
    "lua/LuaRealmManager.hpp"

    "lua/LuaRenderer.hpp"
    "lua/LuaRendererManager.hpp"
    "lua/LuaDialog.hpp"
    "lua/modules/Win32Avi.hpp"
    "lua/modules/Win32Clipboard.hpp"
    "lua/modules/Win32Emu.hpp"
    "lua/modules/Win32Global.hpp"
    "lua/modules/Win32Hotkey.hpp"
    "lua/modules/Win32IOHelper.hpp"
    "lua/modules/Win32Input.hpp"
    "lua/modules/Win32Painter.hpp"
    "lua/modules/Win32Wgui.hpp"
    "lua/modules/Win32Window.hpp"
    "plugin/Plugin.hpp"
    "plugin/BuiltinTAS.hpp"
    "plugin/ZEPlugin.hpp"
    "plugin/M64RRPlugin.hpp"
    "plugin/Windowing.hpp"
    "resource.h"
    "../Plugins.TASAudio/Resource.rc"
    "../Plugins.TASVideo/Resource.rc"
    "../Plugins.TASRSP/Graphics/Resource.rc"
    "../Plugins.Win32.TASInput/Resource.rc"

    # sources
    "ThreadPool.cpp"
    "CaptureManager.cpp"
    "HotkeyUtils.cpp"
    "OptionItem_Win32.cpp"
    "WinDialogService.cpp"
    "components/CoreUtils.cpp"
    "components/Validators.cpp"
    "components/Cheats.cpp"
    "components/ConfigDialog.cpp"
    "components/CrashManager.cpp"
    "components/Dispatcher.cpp"
    "components/MGECompositor.cpp"
    "components/MovieDialog.cpp"
    "components/PianoRoll.cpp"
    "components/RecentItems.cpp"
    "components/RomBrowser.cpp"
    "components/Seeker.cpp"
    "components/Statusbar.cpp"
    "components/StatusbarOld.cpp"
    "components/UpdateChecker.cpp"
    "components/FilePicker.cpp"
    "components/CLI.cpp"
    "components/HotkeyTracker.cpp"
    "components/CommandPalette.cpp"
    "components/ParameterPalette.cpp"
    "components/TextEditDialog.cpp"
    "components/Toasts.cpp"
    "components/ReorderableListView.cpp"
    "Loggers.cpp"
    "Locales.cpp"
    "action/ActionMenu.cpp"
    "action/AppActions.cpp"
    "Main.cpp"
    "lua/LuaRealm.cpp"
    "lua/LuaRealm_Modules.cpp"
    "lua/LuaThread.cpp"
    "lua/LuaRealmManager_Callbacks.cpp"
    "lua/LuaRealmManager_Storage.cpp"
    "lua/LuaRenderer.cpp"
    "lua/LuaWindow.cpp"
    "lua/LuaDialog.cpp"
    "lua/modules/Win32Avi.cpp"
    "lua/modules/Win32Clipboard.cpp"
    "lua/modules/Win32Emu.cpp"
    "lua/modules/Win32Global.cpp"
    "lua/modules/Win32Hotkey.cpp"
    "lua/modules/Win32IOHelper.cpp"
    "lua/modules/Win32Input.cpp"
    "lua/modules/Win32Painter.cpp"
    "lua/modules/Win32Wgui.cpp"
    "lua/modules/Win32Window.cpp"
    "plugin/Plugin.cpp"
    "plugin/ZEPlugin.cpp"
    "plugin/M64RRPlugin.cpp"
    "plugin/Windowing.cpp"

    # Resource script
    "Resource.rc"
)
target_precompile_headers(Mupen64RR_Views_Win32 PRIVATE "PCH.hpp")
target_compile_features(Mupen64RR_Views_Win32 PRIVATE cxx_std_26)
set_target_properties(Mupen64RR_Views_Win32 PROPERTIES
    # output location
    OUTPUT_NAME "mupen64"
    RUNTIME_OUTPUT_DIRECTORY "${MUPEN64RR_OUT_DIR}"
    PDB_OUTPUT_DIRECTORY "${MUPEN64RR_OUT_DIR}"
)
if (MUPEN64RR_BUILD_QT6)
    qt6_disable_unicode_defines(Mupen64RR_Views_Win32)
endif()
mupen64rr_copy_vcpkg_deps(Mupen64RR_Views_Win32)
mupen64rr_copy_mingw_runtime(Mupen64RR_Views_Win32)
mupen64rr_copy_msvc_runtime(Mupen64RR_Views_Win32)
add_custom_command(TARGET Mupen64RR_Views_Win32 POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
        -D "MUPEN64RR_OUT_DIR=${MUPEN64RR_OUT_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/RenameSpeexDsp.cmake"
    VERBATIM
)
# Dependencies of the resource file. These are specified manually,
# but it wouldn't be impossible to write a scanner to gather this info automagically.
set_source_files_properties(Resource.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/app.manifest;${PROJECT_BINARY_DIR}/generated/Common/VersionNameHelpers.hpp;${CMAKE_CURRENT_SOURCE_DIR}/../Lua/api.lua;${CMAKE_CURRENT_SOURCE_DIR}/../Lua/sandbox.lua;${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/lua-modules/inspect.lua"
)
target_include_directories(Mupen64RR_Views_Win32 PRIVATE ".")
target_link_libraries(Mupen64RR_Views_Win32 PRIVATE
    Mupen64RR_Common
    Mupen64RR_Common_Views
    Mupen64RR_Common_Views_Lua
    Mupen64RR_Common_Win32
    Mupen64RR_Core
    Mupen64RR_Views_Win32_Headers
    spdlog::spdlog
    SDL3::SDL3
    nlohmann_json::nlohmann_json
    PkgConfig::speexdsp
    PkgConfig::libav
    vendor::argh
    vendor::bs-thread-pool
    vendor::windarkmode
    vendor::mini
    Mupen64RR_Plugins_DummyAudio
    Mupen64RR_Plugins_DummyInput
    Mupen64RR_Plugins_DummyVideo
    Mupen64RR_Plugins_TASAudio
    Mupen64RR_Plugins_TASRSP
    Mupen64RR_Plugins_TASVideo
    Mupen64RR_Plugins_Win32_TASInput
)
# Windows library linkages
target_link_libraries(Mupen64RR_Views_Win32 PRIVATE
    shlwapi
    vfw32
    winmm
    propsys
    comctl32
    uxtheme
    msimg32
    gdiplus
    d2d1
    dwrite
    dbghelp
    d3d11
    dxgi
    dxguid
    dwmapi
    d3dcompiler
    winhttp
)

target_compile_definitions(Mupen64RR_Views_Win32 PRIVATE
    "MINI_CASE_SENSITIVE"
    "$<$<BOOL:${MUPEN64RR_NIGHTLY}>:NIGHTLY>"
)

if(MSVC)
    target_link_options(Mupen64RR_Views_Win32 PRIVATE "/MANIFEST:NO")
endif()
