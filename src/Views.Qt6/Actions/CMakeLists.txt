#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

qt_add_library(Mupen64RR_Views_Qt6_Actions STATIC)
qt_add_qml_module(Mupen64RR_Views_Qt6_Actions
    URI "Mupen64.Actions"
    SOURCES
        "ActionHelpers.hpp"
        "ActionScope.hpp"
        "EmuAction.hpp"
        "EmuActionManager.hpp"
        "EmuActionParam.hpp"
        "EmuActionRepeater.hpp"
        "EmuMenu.hpp"
        "EmuMenuModel.hpp"
        "EmuShortcut.hpp"
        "EmuShortcutModel.hpp"
        "EmuShortcutRecorder.hpp"
        "EmuShortcutTracker.hpp"
        "KeyMapping.hpp"
        "ActionHelpers.cpp"
        "ActionScope.cpp"
        "EmuAction.cpp"
        "EmuActionManager.cpp"
        "EmuActionParam.cpp"
        "EmuActionRepeater.cpp"
        "EmuMenu.cpp"
        "EmuMenuModel.cpp"
        "EmuShortcut.cpp"
        "EmuShortcutModel.cpp"
        "EmuShortcutRecorder.cpp"
        "EmuShortcutTracker.cpp"
        "KeyMapping.cpp"
    QML_FILES
        "ActionMenu.qml"
        "ActionMenuBar.qml"
        "ActionMenuItem.qml"
)
target_compile_features(Mupen64RR_Views_Qt6_Actions PUBLIC cxx_std_23)
target_link_libraries(Mupen64RR_Views_Qt6_Actions PUBLIC
    Qt6::Quick Qt6::QuickControls2
)
# KeyMapping uses QKeyMapper::possibleKeys
target_link_libraries(Mupen64RR_Views_Qt6_Actions PRIVATE Qt6::GuiPrivate)
