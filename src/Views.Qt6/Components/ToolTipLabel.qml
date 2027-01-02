/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtQuick
import QtQuick.Controls

Label {
    property string tooltip

    HoverHandler { id: hoverHandler }

    ToolTip.visible: tooltip && hoverHandler.hovered
    ToolTip.text: tooltip
}
