/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include <sol/sol.hpp>

#include <Common.Views/ActionManager.hpp>
#include <Common.Views/Lua/Callback.hpp>
#include <Common.Views/Lua/Hotkey.hpp>
#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/Scheduler.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

namespace LuaCore
{
/**
 * \brief The `action` table.
 */
class Action : public Module
{
  public:
    using Paths = sol::as_table_t<std::vector<ActionManager::action_path>>;

    Action(ScriptHost &host, Scheduler &scheduler, Hotkey &hotkey)
        : m_host(host), m_scheduler(scheduler), m_hotkey(hotkey)
    {
    }

    void register_functions(sol::state_view lua) override;
    void stop() override;

    virtual bool add(const sol::table &options);
    virtual Paths remove(const std::string &filter);
    virtual bool associate_hotkey(const std::string &path, const sol::table &options, sol::object overwrite);
    virtual void begin_batch_work();
    virtual void end_batch_work();
    virtual void notify_display_name_changed(const std::string &filter);
    virtual void notify_enabled_changed(const std::string &filter);
    virtual void notify_active_changed(const std::string &filter);
    virtual std::string get_display_name(const std::string &filter, sol::object ignore_override);
    virtual bool get_enabled(const std::string &path);
    virtual bool get_active(const std::string &path);
    virtual bool get_activatability(const std::string &path);
    virtual sol::table get_params(sol::this_state state, const std::string &path);
    virtual Paths get_actions_matching_filter(const std::string &filter);
    virtual void invoke(const std::string &path, sol::object up, sol::object release_on_repress, sol::object args);
    virtual void lock_hotkeys(bool lock, sol::object keys);
    virtual bool get_hotkeys_locked();
    virtual sol::object get_locked_hotkeys(sol::this_state state);

  private:
    struct ActionRegistration
    {
        std::string original;
        std::vector<Callback::Function> callbacks;
    };

    std::string check_action_id(
        const std::string &filter, bool allow_filter = false, ActionManager::ActionAddParams *registration = nullptr);

    // Calls an ActionManager function on the UI thread with a checked action ID or filter.
    template <typename F> auto query(const std::string &path, F operation, bool allow_filter = false);

    // Like `query`, for functions returning paths, which are converted back to the names the script used.
    template <typename F> Paths matching_actions(const std::string &filter, F operation);

    ScriptHost &m_host;
    Scheduler &m_scheduler;
    Hotkey &m_hotkey;
    std::unordered_map<ActionManager::action_path, ActionRegistration> m_registered_actions;
    bool m_stopped{};
};
} // namespace LuaCore
