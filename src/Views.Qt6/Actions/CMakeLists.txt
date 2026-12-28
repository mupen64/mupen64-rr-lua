#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

qt_add_library(Mupen64RR_Views_Qt6_Actions STATIC)
qt_add_qml_module(Mupen64RR_Views_Qt6_Actions
    URI "Mupen64.Actions"
    IMPORTS
        TARGET Mupen64RR_Views_Qt6_Components
    SOURCES
        "ActionHelpers.hpp"
        "ActionScope.hpp"
        "Models/EmuAction.hpp"
        "Models/EmuActionManager.hpp"
        "Models/EmuActionParam.hpp"
        "Models/EmuActionRepeater.hpp"
        "Models/EmuMenu.hpp"
        "EmuMenuModel.hpp"
        "Models/EmuShortcut.hpp"
        "EmuShortcutModel.hpp"
        "EmuShortcutRecorder.hpp"
        "EmuShortcutTracker.hpp"
        "KeyMapping.hpp"
        "ActionHelpers.cpp"
        "ActionScope.cpp"
        "Models/EmuAction.cpp"
        "Models/EmuActionManager.cpp"
        "Models/EmuActionParam.cpp"
        "Models/EmuActionRepeater.cpp"
        "Models/EmuMenu.cpp"
        "EmuMenuModel.cpp"
        "Models/EmuShortcut.cpp"
        "EmuShortcutModel.cpp"
        "EmuShortcutRecorder.cpp"
        "EmuShortcutTracker.cpp"
        "KeyMapping.cpp"
    QML_FILES
        "ActionMenu.qml"
        "ActionMenuBar.qml"
        "ActionMenuItem.qml"
        "HotkeyDialog.qml"
)
target_compile_features(Mupen64RR_Views_Qt6_Actions PUBLIC cxx_std_23)
target_include_directories(Mupen64RR_Views_Qt6_Actions PUBLIC ".")
# qmltyperegistrar includes QML-registered headers by bare file name
target_include_directories(Mupen64RR_Views_Qt6_Actions PRIVATE "Models")
target_link_libraries(Mupen64RR_Views_Qt6_Actions PUBLIC
    Qt6::Quick Qt6::QuickControls2
)
target_link_libraries(Mupen64RR_Views_Qt6_Actions PRIVATE Mupen64RR_Views_Qt6_Utils)
# KeyMapping uses QKeyMapper::possibleKeys
target_link_libraries(Mupen64RR_Views_Qt6_Actions PRIVATE Qt6::GuiPrivate)
