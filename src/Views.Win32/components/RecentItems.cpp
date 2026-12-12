/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common/MiscHelpers.hpp"
#include "Main.hpp"
#include <cassert>
#include <components/RecentItems.hpp>
#include <Common.Views/ActionManager.hpp>
#include <Common.Views/Config.hpp>
#include <components/RomBrowser.hpp>
#include <format>
#include <string>
#include <vector>

void RecentMenu::add(const ActionManager::action_filter &menu_path, std::vector<std::filesystem::path> &vec,
    const std::filesystem::path &val, const bool frozen)
{
    assert(is_on_gui_thread());

    if (frozen)
    {
        return;
    }
    if (vec.size() > 5)
    {
        vec.pop_back();
    }
    const auto text = val.string();
    std::erase_if(vec, [&](const auto &path) { return path == val || MiscHelpers::iequals(path.string(), text); });
    vec.insert(vec.begin(), val);
    AppConfig::save();

    ActionManager::notify_display_name_changed(std::format("{} > *", menu_path));
    RomBrowser::build();
}
