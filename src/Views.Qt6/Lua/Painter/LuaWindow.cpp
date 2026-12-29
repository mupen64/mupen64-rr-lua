/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/LuaWindow.hpp"
#include "LuaInternal.hpp"
#include "LuaRealm.hpp"
#include "Painter/LuaPainter.hpp"
#include "Painter/LuaWindowHost.hpp"

#include <QPoint>
#include <QSize>
#include <QString>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <ActionScope.hpp>
#include <EmuDisplay.hpp>
#include <Painter/PaintSurface.hpp>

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

constexpr std::array<std::string_view, 8> ANCHORS{
    "left", "right", "top", "bottom", "left_full", "right_full", "top_full", "bottom_full"};

/** @brief Reads `table[key]` as a `T`; `name` names the option in errors. */
template <class T, class Table> T requiredOption(const Table &table, const char *key, std::string_view name)
{
    auto value = table.template get<sol::optional<T>>(key);
    if (!value) throw std::runtime_error(std::format("window option '{}' is missing or has the wrong type", name));
    return *std::move(value);
}

/** @brief Like requiredOption, but returns `fallback` when the option is nil. */
template <class T, class Table> T optionalOption(const Table &table, const char *key, T fallback)
{
    if (!table[key].valid()) return fallback;
    return requiredOption<T>(table, key, key);
}

int clampSize(int64_t size)
{
    return static_cast<int>(std::clamp<int64_t>(size, 1, 32767));
}

LuaWindow &checkOpen(LuaWindow &self)
{
    if (self.isClosed()) throw std::runtime_error("window is closed");
    return self;
}

PaintSurface &checkSurface(LuaWindow &self)
{
    if (!checkOpen(self).hasDisplay()) throw std::runtime_error("window has no display");
    return *self.surface();
}

template <LuaWindowEvent Key>
void subscribe(LuaWindow &self, const sol::main_object &func, const sol::object &unregister)
{
    const bool remove = unregister.valid() && unregister.as<bool>();
    // a closed window can still drop its `closed` handlers
    if (Key != LuaWindowEvent::Closed || !remove) checkOpen(self);
    if (func.get_type() != sol::type::function) throw std::runtime_error("handler must be a function");

    if (!remove)
        self.addHandler(Key, func);
    else if (!self.removeHandler(Key, func))
        throw std::runtime_error("handler is not registered on this window");
}

sol::table luaSize(LuaWindow &self, sol::this_state L)
{
    const QSize size = checkSurface(self).size();
    return sol::state_view(L).create_table_with("x", size.width(), "y", size.height());
}

void luaResize(LuaWindow &self, int64_t width, int64_t height)
{
    checkSurface(self);
    self.resize(QSize(clampSize(width), clampSize(height)));
}

sol::table luaMousePosition(LuaWindow &self, sol::this_state L)
{
    const QPoint position = checkSurface(self).mousePosition().toPoint();
    return sol::state_view(L).create_table_with("x", position.x(), "y", position.y());
}

} // namespace

LuaWindow::LuaWindow(LuaRealm *owner, EmuDisplay *display) : m_owner(owner), m_display(display)
{
    if (!m_display) return;
    m_surface = m_display->paintSurface();

    // queued with copies of the arguments if scripts run on another thread
    connect(m_display, &EmuDisplay::keyInput, this, &LuaWindow::onKeyInput);
    connect(m_display, &EmuDisplay::mouseInput, this, &LuaWindow::onMouseInput);
}

LuaWindow::LuaWindow(LuaRealm *owner, std::string id, LuaWindowHost *host) : LuaWindow(owner, host->display())
{
    m_id = std::move(id);
    m_host.reset(host);
    connect(m_host.get(), &LuaWindowHost::closeRequested, this, &LuaWindow::close);
}

LuaWindow::~LuaWindow() = default;

void LuaWindow::DeleteLater::operator()(LuaWindowHost *host) const
{
    host->deleteLater();
}

bool LuaWindow::hasDisplay() const
{
    return m_surface && !m_surface->isClosed();
}

void LuaWindow::resize(QSize size)
{
    LuaInternal::onGui([this, size] {
        if (m_host)
        {
            m_host->setClientSize(size);
            return;
        }
        // without a ROM, this would only constrain the ROM browser; the video plugin sets the size on launch anyway
        if (!m_display || !m_display->context() || !m_display->context()->isLaunched()) return;
        m_display->resizeArea(static_cast<uint32_t>(size.width()), static_cast<uint32_t>(size.height()));
    });
}

void LuaWindow::push(lua_State *L)
{
    if (!m_userdata.valid()) m_userdata = sol::make_reference(L, this);
    m_userdata.push(L);
}

void LuaWindow::addHandler(LuaWindowEvent key, const sol::main_reference &func)
{
    m_handlers[key].add(m_owner->state(), func, m_owner->messageHandler());
}

bool LuaWindow::removeHandler(LuaWindowEvent key, const sol::main_reference &func)
{
    return m_handlers[key].remove(func);
}

bool LuaWindow::close()
{
    if (m_closed) return true;
    m_closed = true;
    disconnectSignals();
    removePaintLayer();
    // runs directly on the GUI thread; from others it is queued, so that stopping never waits or fails
    if (m_host) QMetaObject::invokeMethod(m_host.get(), &QWindow::hide);
    return invokeHandlers(LuaWindowEvent::Closed, 0);
}

void LuaWindow::releaseLua()
{
    disconnectSignals();
    removePaintLayer();
    m_handlers.clear();
    m_userdata.reset();
}

bool LuaWindow::paint(std::chrono::steady_clock::time_point now, std::chrono::steady_clock::duration slack, bool force)
{
    if (m_closed) return false;

    // check if we can wait for a repaint; this also paces the main window's atupdatescreen, so it comes first
    if (m_targetFps)
    {
        const bool due = now + slack >= m_nextPaint;
        if (!due && !force) return false;
        if (due)
        {
            const std::chrono::duration<double> period(1.0 / *m_targetFps);
            // restart the schedule if it is a whole period behind
            if (now - m_nextPaint >= period) m_nextPaint = now;
            m_nextPaint += period;
        }
    }

    if (!hasDisplay()) return true;
    if (m_handlers[LuaWindowEvent::Paint].empty())
    {
        // the drawing goes away with the last handler
        removePaintLayer();
        return true;
    }

    // acquire a paint layer
    if (!m_paintLayer) m_paintLayer = m_surface->addLayer();
    const PaintLayerId layer = *m_paintLayer;
    PaintCommandBuffer &buffer = m_surface->beginPaint(layer);

    // like on Windows, every handler gets a painter and buffer scope of its own; an error discards the scope
    lua_State *state = m_owner->state();
    m_painting = true;
    invokeHandlers(
        LuaWindowEvent::Paint, 0,
        [&buffer, state, surface = m_surface.get()](std23::function_ref<void()> call) {
            buffer.newScope();
            const LuaPainter::Scope scope(state, buffer, surface);
            call();
        },
        [&buffer] { buffer.discardScope(); });
    m_painting = false;

    // free the paint layer if we're done with it
    if (std::exchange(m_paintLayerRemovalPending, false)) removePaintLayer();

    // complete painting
    else
        m_surface->endPaint(layer);
    return true;
}

void LuaWindow::setTargetFps(std::optional<double> fps)
{
    if (m_targetFps == fps || (fps && (!std::isfinite(*fps) || *fps <= 0))) return;
    m_targetFps = fps;
    m_nextPaint = {};
}

void LuaWindow::removePaintLayer()
{
    if (m_painting)
    {
        m_paintLayerRemovalPending = true;
        return;
    }
    if (m_paintLayer) m_surface->removeLayer(*m_paintLayer);
    m_paintLayer.reset();
}

bool LuaWindow::invokeHandlers(
    LuaWindowEvent key, int nargs, const LuaHandlerList::AroundEach &aroundEach, const std::function<void()> &onError)
{
    lua_State *state = m_owner->state();
    // like on Windows, painter functions that aren't per painter apply to the window whose handlers are running
    LuaWindow *const previousActive = m_owner->setActiveWindow(this);
    const bool success = m_handlers[key].invoke(
        state, nargs,
        [this, &onError](const sol::error &err) {
            if (onError) onError();
            m_owner->logScriptError(err);
            return false;
        },
        aroundEach);
    m_owner->setActiveWindow(previousActive);
    if (!success)
    {
        // Stopping now would destroy this window while it is still in use, so wait until control returns to Qt. This
        // isn't queued on the window itself, as the stop destroys it while it would be handling the call.
        QMetaObject::invokeMethod(m_owner, &LuaRealm::stop, Qt::QueuedConnection);
        m_stopQueued = true;
    }
    return success;
}

void LuaWindow::onKeyInput(const LuaKeyEventArgs &args)
{
    if (!acceptsInput()) return;
    pushEventArgs(m_owner->state(), args);
    invokeHandlers(LuaWindowEvent::Key, 1);
}

void LuaWindow::onMouseInput(const LuaMouseEventArgs &args)
{
    if (!acceptsInput()) return;
    pushEventArgs(m_owner->state(), args);
    invokeHandlers(LuaWindowEvent::Mouse, 1);
}

void LuaWindow::disconnectSignals()
{
    if (m_display) disconnect(m_display, nullptr, this, nullptr);
    if (m_host) disconnect(m_host.get(), nullptr, this, nullptr);
}

sol::stack_object LuaWindow::luaCreate(sol::this_state L, const sol::stack_table &options)
{
    auto *realm = LuaRealm::fromState(L);
    if (!realm) throw std::runtime_error("script is not running");
    if (realm->isStopping()) throw std::runtime_error("cannot create windows while the script is stopping");

    auto id = requiredOption<std::string>(options, "id", "id");
    if (id.empty() || id.contains('\0'))
        throw std::runtime_error("window option 'id' must be nonempty and contain no NUL bytes");
    if (realm->findWindow(id)) throw std::runtime_error(std::format("window id already exists: {}", id));

    const auto sizeTable = requiredOption<sol::table>(options, "size", "size");
    const QSize size(clampSize(requiredOption<int64_t>(sizeTable, "x", "size.x")),
        clampSize(requiredOption<int64_t>(sizeTable, "y", "size.y")));

    auto anchor = optionalOption<std::string>(options, "anchor", {});
    if (!anchor.empty() && !std::ranges::contains(ANCHORS, anchor))
        throw std::runtime_error(std::format("invalid window anchor: {}", anchor));

    const bool minimizable = optionalOption(options, "minimizable", true);
    const bool maximizable = optionalOption(options, "maximizable", false);
    const bool closable = optionalOption(options, "closable", true);

    std::string_view side = anchor;
    if (side.ends_with("_full")) side.remove_suffix(5);

    // set up and show the window
    auto *host = LuaInternal::onGui([realm, title = QString::fromStdString(id), size, side = std::string(side),
                                        minimizable, maximizable, closable] {
        EmuDisplay *mainDisplay = realm->mainDisplay();
        auto *host = new LuaWindowHost(mainDisplay ? mainDisplay->window() : nullptr, minimizable, maximizable);
        host->setClosable(closable);
        host->setTitle(title);
        ActionScope::setScope(host, "window.lua." + title);
        host->setClientSize(size);
        if (!side.empty()) host->placeBeside(side);
        host->show();
        return host;
    });

    auto *window = realm->addWindow(std::make_unique<LuaWindow>(realm, std::move(id), host));
    window->m_anchor = std::move(anchor);

    window->push(L);
    return sol::stack_object(L, -1);
}

void LuaWindow::registerType(sol::state_view &lua)
{
    // clang-format off
    lua.new_usertype<LuaWindow>("Window",
        sol::no_constructor,
        "atpaint", subscribe<LuaWindowEvent::Paint>,
        "atkey", subscribe<LuaWindowEvent::Key>,
        "atmouse", subscribe<LuaWindowEvent::Mouse>,
        "closed", subscribe<LuaWindowEvent::Closed>,
        "size", luaSize,
        "resize", luaResize,
        "mouse_position", luaMousePosition
    );
    // clang-format on

    // the metatable stays in the registry; scripts shouldn't see the type as a global
    lua.set("Window", sol::lua_nil);
}
