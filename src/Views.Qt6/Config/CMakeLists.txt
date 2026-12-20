#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

qt_add_library(Mupen64RR_Views_Qt6_Config STATIC)
qt_add_qml_module(Mupen64RR_Views_Qt6_Config
    URI "Mupen64.Config"
    IMPORTS
        TARGET Mupen64RR_Views_Qt6_Utils
        TARGET Mupen64RR_Views_Qt6_Actions
        TARGET Mupen64RR_Views_Qt6_Components
    QML_FILES
        "Hotkey.qml"
        "HotkeyDialog.qml"
        "ListPage.qml"
        "ListPageItem.qml"
        "Page.qml"
        "PathBox.qml"
        "Row.qml"
        "SectionHeader.qml"
)
target_link_libraries(Mupen64RR_Views_Qt6_Config PUBLIC
    Qt6::Quick Qt6::QuickControls2
)
