/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/LuaRealm.hpp>

#include <memory>
#include <utility>

#include <Common.Views/Config.hpp>
#include <Common.Views/IDialogService.hpp>
#include <Common.Views/Messages.hpp>
#include <Common.Views/Messenger.hpp>
#include <Common.Views/Lua/Action.hpp>
#include <Common.Views/Lua/Debugger.hpp>
#include <Common.Views/Lua/Dialogs.hpp>
#include <Common.Views/Lua/Joypad.hpp>
#include <Common.Views/Lua/Memory.hpp>
#include <Common.Views/Lua/Movie.hpp>
#include <Common.Views/Lua/Savestate.hpp>

#include "Main.hpp"
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua/modules/Win32Avi.hpp>
#include <lua/modules/Win32Clipboard.hpp>
#include <lua/modules/Win32Emu.hpp>
#include <lua/modules/Win32Global.hpp>
#include <lua/modules/Win32Hotkey.hpp>
#include <lua/modules/Win32IOHelper.hpp>
#include <lua/modules/Win32Input.hpp>
#include <lua/modules/Win32Painter.hpp>
#include <lua/modules/Win32Wgui.hpp>
#include <lua/modules/Win32Window.hpp>

template <typename T, typename... Args> T &LuaRealm::add_module(Args &&...args)
{
    auto module = std::make_unique<T>(std::forward<Args>(args)...);
    auto &result = *module;
    m_modules.push_back(std::move(module));
    return result;
}

void LuaRealm::create_modules()
{
    auto &core = *g_main_ctx.core_ctx;
    auto &scheduler = LuaThread::scheduler();
    auto &controllers = LuaRealmManager::instance().controllers;

    add_module<Win32Global>(*this);
    add_module<Win32Emu>(core, g_config.core, *this, scheduler, controllers, DialogService::show_notification);
    // Adds its functions to the emu table, so it has to come after Emu.
    add_module<Win32Window>(*this);
    painter = &add_module<Win32Painter>(*this);
    add_module<Win32Wgui>(*this);
    add_module<LuaCore::Memory>(core);
    add_module<LuaCore::Debugger>(core, *this, scheduler);
    add_module<Win32Input>();
    add_module<LuaCore::Joypad>(controllers);
    add_module<LuaCore::Movie>(core, g_config.core, scheduler,
        [](bool value) { Messenger::broadcast<Messenger::Message::ReadonlyChanged>(value); });
    add_module<LuaCore::Savestate>(core, *this, scheduler, get_st_with_slot_path);
    add_module<Win32IOHelper>();
    add_module<Win32Avi>();
    auto &hotkey = add_module<Win32Hotkey>();
    add_module<LuaCore::Action>(*this, scheduler, hotkey);
    add_module<Win32Clipboard>();
    add_module<LuaCore::Dialogs>(scheduler, DialogService::show_notification);
}
