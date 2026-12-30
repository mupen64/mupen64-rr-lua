/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/Types.hpp>
#include <Common.Views/Lua/CallbackKey.hpp>
#include <Common.Views/Lua/ControllerState.hpp>
#include <array>
#include <atomic>
#include <lua/LuaRealm.hpp>

class LuaRealmManager
{
  private:
    LuaRealmManager() = default;

    std::vector<std::shared_ptr<LuaRealm>> m_realms;

    std::atomic<bool> m_has_realms{};

    void add_realm(std::shared_ptr<LuaRealm> env);
    void remove_realm(const LuaRealm *env);

    friend class LuaRealm;

  public:
    using callback_key = LuaCore::CallbackKey;
    using enum LuaCore::CallbackKey;

  private:
    std::array<std::atomic<size_t>, REG_COUNT> m_callback_counts{};

  public:
    LuaRealmManager(const LuaRealmManager &) = delete;
    LuaRealmManager &operator=(const LuaRealmManager &) = delete;
    LuaRealmManager(LuaRealmManager &&) = delete;
    LuaRealmManager &operator=(LuaRealmManager &&) = delete;

    static LuaRealmManager &instance();

    bool has_realms() const { return m_has_realms.load(); }

    LuaCore::ControllerState controllers;

    /**
     * \brief Prepares an existing Lua realm for use by the manager.
     * \param env The realm to prepare.
     */
    void add(const std::shared_ptr<LuaRealm> &env);

    /**
     * \return All active Lua realms.
     */
    const std::vector<std::shared_ptr<LuaRealm>> &realms() const;

    using Invoke = std::function<sol::protected_function_result(const sol::main_protected_function &)>;

    /**
     * \brief Calls the specified callback key on the given Lua realm.
     * \param env The Lua realm to call the callback on.
     * \param key The callback key to invoke.
     * \param function Invokes the Lua function supplying any event arguments.
     * \return True if the callback was successfully invoked, false otherwise.
     */
    bool call_by_key(LuaRealm *env, callback_key key, const Invoke &function = [](const auto &fn) { return fn(); });

    /**
     * \brief Calls the specified callback key on all active Lua realms.
     * \param key The callback key to invoke.
     * \param function Invokes the Lua function supplying any event arguments.
     */
    void call_by_key(callback_key key, const Invoke &function = [](const auto &fn) { return fn(); });

    void call_window_message(void *wnd, unsigned int msg, std::uintptr_t w, std::intptr_t l);
    void call_vi();
    void call_input(Core::CoreButtons *input, int index);
    void call_interval();
    void call_play_movie();
    void call_stop_movie();
    void call_save_state();
    void call_load_state();
    void call_reset();
    void call_seek_completed();
    void call_warp_modify_status_changed(int32_t status);
    void call_atkey(const LuaKeyEventArgs &args, HWND hwnd);
    void call_atmouse(const LuaMouseEventArgs &args, HWND hwnd);
};
