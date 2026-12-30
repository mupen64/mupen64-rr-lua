/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string_view>
#include <unordered_set>
#include <utility>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Core/Types.hpp>
#include <Common.Views/Lua/Callback.hpp>
#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/Scheduler.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

namespace LuaCore
{
/**
 * \brief The `savestate` table.
 */
class Savestate : public Module
{
  public:
    using SlotPathFn = std::function<std::filesystem::path(size_t)>;

    /**
     * \param slot_path Gets the path of the savestate in a zero-based slot. Called on the UI thread.
     */
    Savestate(Core::CoreCtx &core, ScriptHost &host, Scheduler &scheduler, SlotPathFn slot_path)
        : m_core(core), m_host(host), m_scheduler(scheduler), m_slot_path(std::move(slot_path))
    {
    }

    void register_functions(sol::state_view lua) override;
    void stop() override;

    virtual void do_file(sol::stack_object filename, std::string_view operation, sol::main_protected_function handler,
        sol::object warnings);
    virtual void do_slot(
        lua_Integer slot, std::string_view operation, sol::main_protected_function handler, sol::object warnings);
    virtual void do_memory(sol::optional<std::string_view> data, std::string_view operation,
        sol::main_protected_function handler, sol::object warnings);

  private:
    Core::CoreSTCallback make_callback(sol::main_protected_function handler);
    void submit_file(const std::filesystem::path &path, std::string_view operation,
        sol::main_protected_function handler, const sol::object &warnings);

    Core::CoreCtx &m_core;
    ScriptHost &m_host;
    Scheduler &m_scheduler;
    SlotPathFn m_slot_path;
    std::unordered_set<Callback::Function> m_pending_callbacks;
    bool m_stopped{};
};
} // namespace LuaCore
