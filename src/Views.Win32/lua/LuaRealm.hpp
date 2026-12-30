/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <expected>

#include <sol/sol.hpp>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <Core/API.hpp>

#include <lua/LuaTypes.hpp>
#include <lua/LuaRenderer.hpp>
#include <lua/LuaWindow.hpp>

class LuaRealm;

using LuaStoppingFn = std::function<void(const LuaRealm *env)>;
using LuaPrintFn = std::function<void(const LuaRealm *env, const std::string &text)>;

/**
 * \brief Describes a Lua instance.
 */
class LuaRealm : public std::enable_shared_from_this<LuaRealm>
{
  private:
    friend class LuaRealmManager;
    std::filesystem::path m_path;
    bool m_started{};
    std::unordered_map<std::string, std::string> m_hints;

    LuaRealm(const std::filesystem::path &path, LuaStoppingFn stopping, LuaPrintFn print);

  public:
    static std::shared_ptr<LuaRealm> create(
        const std::filesystem::path &path, LuaStoppingFn stopping, LuaPrintFn print);
    ~LuaRealm();

    LuaRealm(const LuaRealm &) = delete;
    LuaRealm &operator=(const LuaRealm &) = delete;
    LuaRealm(LuaRealm &&) = delete;
    LuaRealm &operator=(LuaRealm &&) = delete;

    /**
     * \brief Starts the Lua realm.
     * \param trusted Whether the realm is exempt from the Lua sandbox.
     * \return An error message if the realm could not be started, otherwise nothing.
     */
    std::expected<void, std::string> start(bool trusted);

    /**
     * \brief Stops the Lua realm.
     */
    void stop();

    void register_or_unregister_function(uint8_t key, sol::main_protected_function fn, bool remove);

    std::string query_hint(const std::string &name);
    std::expected<void, std::string> try_set_hint(const std::string &name, const std::string &value);

    lua_State *l() const { return m_l.lua_state(); }
    std::filesystem::path path() const { return m_path; }

    bool is_stopping{};
    LuaRenderer renderer;
    LuaRenderer *active_renderer{};
    LuaRenderer &current_renderer() { return active_renderer ? *active_renderer : renderer; }
    std::unique_ptr<LuaWindow> main_window;
    std::vector<std::unique_ptr<LuaWindow>> windows;

  private:
    // Closing the state runs the script's finalizers, which can still access the windows and renderer above.
    // All references into the state must be declared below it so that they are released before it is closed.
    sol::state m_l;
    std::unordered_map<uint8_t, std::vector<std::shared_ptr<sol::main_protected_function>>> m_handlers;

  public:
    using Callback = std::shared_ptr<sol::main_protected_function>;
    struct ActionRegistration
    {
        std::string original;
        std::vector<Callback> callbacks;
    };
    std::unordered_map<ActionManager::action_path, ActionRegistration> registered_actions;
    std::unordered_map<Core::CoreBreakpointId, Callback> active_breakpoints;
    std::unordered_set<Callback> pending_callbacks;
    LuaStoppingFn stopping;
    LuaPrintFn print;
};
