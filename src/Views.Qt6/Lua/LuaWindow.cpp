/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaWindow.hpp"
#include "LuaInstance.hpp"

#include <QPoint>
#include <QSize>

#include <algorithm>
#include <optional>
#include <stdexcept>

#include <EmuDisplay.hpp>

namespace
{

template <class T> void setOptional(sol::stack_table &table, const char *key, const std::optional<T> &value)
{
    if (value) table.raw_set(key, *value);
}

// Each leaves the table on the stack; it is built there to avoid a registry reference.

void pushEventArgs(lua_State *L, const LuaKeyEventArgs &args)
{
    // new table is pushed to the top of the stack
    sol::stack_table table(L, sol::new_table{0, 9});
    table.raw_set("ctrl", args.ctrl, "alt", args.alt, "shift", args.shift, "meta", args.meta, "repeat", args.repeat);
    setOptional(table, "keycode", args.keycode);
    setOptional(table, "keycode2", args.keycode2);
    setOptional(table, "pressed", args.pressed);
    setOptional(table, "text", args.text);
}

void pushEventArgs(lua_State *L, const LuaMouseEventArgs &args)
{
    // new table is pushed to the top of the stack
    sol::stack_table table(L, sol::new_table{0, 12});
    table.raw_set("x", args.x, "y", args.y, "ctrl", args.ctrl, "alt", args.alt, "shift", args.shift, "meta", args.meta);
    setOptional(table, "x_wheel", args.x_wheel);
    setOptional(table, "y_wheel", args.y_wheel);
    setOptional(table, "button", args.button);
    setOptional(table, "pressed", args.pressed);
    setOptional(table, "double_click", args.double_click);
    setOptional(table, "triple_click", args.triple_click);
}

LuaWindow &checkOpen(LuaWindow &self)
{
    if (self.isClosed()) throw std::runtime_error("window is closed");
    return self;
}

EmuDisplay &checkDisplay(LuaWindow &self)
{
    auto *display = checkOpen(self).display();
    if (!display) throw std::runtime_error("window has no display");
    return *display;
}

template <LuaWindowCallback Key>
void subscribe(LuaWindow &self, const sol::main_object &func, const sol::object &unregister)
{
    const bool remove = unregister.valid() && unregister.as<bool>();
    // a closed window can still drop its `closed` callbacks
    if (Key != LuaWindowCallback::Closed || !remove) checkOpen(self);
    if (func.get_type() != sol::type::function) throw std::runtime_error("callback must be a function");

    if (!remove)
        self.registerCallback(Key, func);
    else if (!self.unregisterCallback(Key, func))
        throw std::runtime_error("callback is not registered on this window");
}

sol::table getSize(LuaWindow &self, sol::this_state L)
{
    const QSize size = checkDisplay(self).areaSize();
    return sol::state_view(L).create_table_with("x", size.width(), "y", size.height());
}

void resize(LuaWindow &self, int64_t width, int64_t height)
{
    checkDisplay(self).resizeArea(static_cast<uint32_t>(std::clamp<int64_t>(width, 1, 32767)),
        static_cast<uint32_t>(std::clamp<int64_t>(height, 1, 32767)));
}

sol::table mousePosition(LuaWindow &self, sol::this_state L)
{
    const QPoint position = checkDisplay(self).mousePosition().toPoint();
    return sol::state_view(L).create_table_with("x", position.x(), "y", position.y());
}

} // namespace

LuaWindow::LuaWindow(LuaInstance *owner, EmuDisplay *display) : m_owner(owner), m_display(display)
{
    if (!m_display) return;

    // the arguments are only valid during emission, so these must be direct connections
    m_connections.push_back(QObject::connect(
        m_display, &EmuDisplay::keyInput, m_owner,
        [this](const LuaKeyEventArgs &args) {
            pushEventArgs(m_owner->state(), args);
            invokeCallback(LuaWindowCallback::Key, 1);
        },
        Qt::DirectConnection));
    m_connections.push_back(QObject::connect(
        m_display, &EmuDisplay::mouseInput, m_owner,
        [this](const LuaMouseEventArgs &args) {
            pushEventArgs(m_owner->state(), args);
            invokeCallback(LuaWindowCallback::Mouse, 1);
        },
        Qt::DirectConnection));
}

LuaWindow::~LuaWindow()
{
    disconnectInput();
}

void LuaWindow::push(lua_State *L)
{
    if (!m_userdata.valid()) m_userdata = sol::make_reference(L, this);
    m_userdata.push(L);
}

void LuaWindow::registerCallback(LuaWindowCallback key, const sol::main_reference &func)
{
    m_callbacks[key].add(m_owner->state(), func, m_owner->errorHandler());
}

bool LuaWindow::unregisterCallback(LuaWindowCallback key, const sol::main_reference &func)
{
    return m_callbacks[key].remove(func);
}

bool LuaWindow::close()
{
    if (m_closed) return true;
    m_closed = true;
    disconnectInput();
    return invokeCallback(LuaWindowCallback::Closed, 0);
}

void LuaWindow::releaseLua()
{
    disconnectInput();
    m_callbacks.clear();
    m_userdata.reset();
}

bool LuaWindow::invokeCallback(LuaWindowCallback key, int nargs)
{
    lua_State *state = m_owner->state();
    const bool success = m_callbacks[key].invoke(state, nargs, [this](const sol::error &err) {
        m_owner->logCallbackError(err);
        return false;
    });
    if (!success)
    {
        // stopping now would destroy this window while it is still in use, so wait until control returns to Qt
        QMetaObject::invokeMethod(
            m_owner,
            [owner = m_owner, state] {
                if (owner->state() == state) owner->stop();
            },
            Qt::QueuedConnection);
    }
    return success;
}

void LuaWindow::disconnectInput()
{
    for (const auto &connection : m_connections) QObject::disconnect(connection);
    m_connections.clear();
}

void LuaWindow::registerType(sol::state_view &lua)
{
    // clang-format off
    lua.new_usertype<LuaWindow>("Window",
        sol::no_constructor,
        "atpaint", subscribe<LuaWindowCallback::Paint>,
        "atkey", subscribe<LuaWindowCallback::Key>,
        "atmouse", subscribe<LuaWindowCallback::Mouse>,
        "closed", subscribe<LuaWindowCallback::Closed>,
        "size", getSize,
        "resize", resize,
        "mouse_position", mousePosition
    );
    // clang-format on

    // the metatable stays in the registry; scripts shouldn't see the type as a global
    lua["Window"] = sol::lua_nil;
}
