/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua/LuaRenderer.hpp>

#include <mutex>
#include <vector>

/**
 * \brief Owns the Lua renderer subsystem and coordinates per-environment renderer lifecycles.
 */
class LuaRendererManager
{
  public:
    LuaRendererManager(const LuaRendererManager &) = delete;
    LuaRendererManager &operator=(const LuaRendererManager &) = delete;
    LuaRendererManager(LuaRendererManager &&) = delete;
    LuaRendererManager &operator=(LuaRendererManager &&) = delete;

    static LuaRendererManager &instance();

    void init();
    void stop();
    void draw(bool force = false);
    /** \brief Gets the main window's published layers which belong to the device, in drawing order. */
    std::vector<LuaLayer> main_layers(const ID3D11Device *device);

    std::vector<LuaLayer> schedule(std::chrono::steady_clock::time_point now);

  private:
    LuaRendererManager() = default;
    friend class LuaRenderer;

    std::mutex m_mutex;
    std::vector<LuaRenderer *> m_renderers;
    bool m_pending{};
    bool m_stopped{};

    static LRESULT CALLBACK main_window_subclass_proc(
        HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR data);
    void resize_main_window();
};
