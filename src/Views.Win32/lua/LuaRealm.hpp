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
#include <vector>

#include <Common.Views/Lua/CallbackKey.hpp>
#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/ScriptHost.hpp>

#include <lua/LuaTypes.hpp>
#include <lua/LuaRenderer.hpp>
#include <lua/LuaWindow.hpp>

class LuaRealm;
class Win32Painter;

using LuaStoppingFn = std::function<void(const LuaRealm *env)>;
using LuaPrintFn = std::function<void(const LuaRealm *env, const std::string &text)>;

/**
 * \brief Describes a Lua instance.
 */
class LuaRealm final : public LuaCore::ScriptHost, public std::enable_shared_from_this<LuaRealm>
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
    ~LuaRealm() override;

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

    std::weak_ptr<LuaCore::ScriptHost> weak_host() override { return weak_from_this(); }
    bool stopping() const override { return is_stopping; }
    void print(const std::string &text) override { m_print(this, text); }
    void print_line(const std::string &text) override { print(text + "\r\n"); }
    std::string query_hint(const std::string &name) override;
    std::expected<void, std::string> try_set_hint(const std::string &name, const std::string &value) override;
    void subscribe(LuaCore::CallbackKey key, sol::main_protected_function function, bool unregister) override;

    lua_State *l() const { return m_l.lua_state(); }
    std::filesystem::path path() const { return m_path; }

    bool is_stopping{};
    LuaRenderer renderer;
    LuaRenderer *active_renderer{};
    LuaRenderer &current_renderer() { return active_renderer ? *active_renderer : renderer; }
    std::unique_ptr<LuaWindow> main_window;
    std::vector<std::unique_ptr<LuaWindow>> windows;
    Win32Painter *painter{};

  private:
    LuaStoppingFn m_on_stopping;
    LuaPrintFn m_print;
    bool m_stopped{};
    std::vector<std::unique_ptr<LuaCore::Module>> m_modules;

    // Closing the state runs the script's finalizers, which can still access the modules, windows and renderer above.
    // All references into the state must be declared below it so that they are released before it is closed.
    sol::state m_l;
    std::unordered_map<uint8_t, std::vector<std::shared_ptr<sol::main_protected_function>>> m_handlers;

    void create_modules();
    template <typename T, typename... Args> T &add_module(Args &&...args);
};
