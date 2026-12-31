/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <utility>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Module.hpp>
#include <Common.Views/Lua/Notify.hpp>
#include <Common.Views/Lua/Scheduler.hpp>

namespace LuaCore
{
/**
 * \brief The `dialogs` table.
 */
class Dialogs : public Module
{
  public:
    Dialogs(Scheduler &scheduler, NotifyFn notify) : m_scheduler(scheduler), m_notify(std::move(notify)) {}

    void register_functions(sol::state_view lua) override;

    virtual void show_notification(sol::stack_object value, const sol::object &title, const sol::object &type);

  private:
    Scheduler &m_scheduler;
    NotifyFn m_notify;
};
} // namespace LuaCore
