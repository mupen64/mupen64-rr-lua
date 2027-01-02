/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaRealm.hpp"
#include "EmuContext.hpp"
#include "LuaActionRegistry.hpp"
#include "LuaInternal.hpp"
#include "Painter/LuaPainter.hpp"
#include "Painter/LuaPainterImage.hpp"
#include "Painter/LuaWindow.hpp"
#include "Resources.hpp"

#include <Common.Views/LuaHints.hpp>

#include <algorithm>
#include <utility>

#include <QMetaObject>

LuaRealm::LuaRealm(EmuDisplay *mainDisplay, QObject *parent) : QObject(parent), m_mainDisplay(mainDisplay)
{
}

LuaRealm::~LuaRealm()
{
    stop();
}

LuaRealm *LuaRealm::fromState(lua_State *L)
{
    return LuaInternal::getRealm(L);
}

// Lifecycle
// ============================================

std::expected<void, QString> LuaRealm::start(const QString &path, bool trusted, LuaActionRegistry *actions)
{
    Q_ASSERT(!m_started);
    m_started = true;
    m_actions = actions;

    const auto *ctx = EmuContext::instance();
    m_inputCountBase = ctx ? ctx->inputPollCount() : 0;

    auto result = runScript(path, trusted);
    // a top-level stop() isn't an error: the script starts, then the queued stop ends it
    if (!result && !m_stopRequested) return result;

    m_running = true;
    return {};
}

std::expected<void, QString> LuaRealm::runScript(const QString &path, bool trusted)
{
    sol::state &lua = m_lua.emplace();
    lua.open_libraries();
    m_messageHandler = sol::main_protected_function::get_default_handler(lua);

    // store a pointer to the realm on the registry
    lua.registry()[LuaInternal::REALM_KEY] = sol::lightuserdata_value(this);

    const auto check = [](const sol::protected_function_result &result) -> std::expected<void, QString> {
        if (result.valid()) return {};
        const sol::error err = result.get<sol::error>();
        return std::unexpected(QString::fromUtf8(err.what()));
    };

    // Mirrors LuaRealm::start() on Windows. Each step must succeed before the next one runs: in particular, the user
    // script must never run if a prelude failed, as that could compromise the sandbox.

    // import API definitions, stubs, and shims; the native functions registered below replace them.
    if (auto result = check(lua.safe_script(LuaResources::api(), sol::script_pass_on_error, "=api.lua")); !result)
        return result;

    // register implemented APIs
    LuaInternal::registerGlobalAPIs(lua);
    LuaInternal::registerEmuAPIs(lua);
    LuaInternal::registerMemoryAPIs(lua);
    LuaInternal::registerJoypadAPIs(lua);
    LuaInternal::registerDebuggerAPIs(lua);
    LuaInternal::registerMovieAPIs(lua);
    LuaInternal::registerSavestateAPIs(lua);
    LuaInternal::registerClipboardAPIs(lua);
    LuaInternal::registerPainterAPIs(lua);
    LuaInternal::registerInputAPIs(lua);
    LuaInternal::registerActionAPIs(lua);
    LuaInternal::registerHotkeyAPIs(lua);
    LuaWindow::registerType(lua);
    LuaPainter::registerType(lua);
    LuaPainterImage::registerType(lua);

    // import inspect.lua
    if (auto result = check(lua.safe_script(LuaResources::inspect(), sol::script_pass_on_error, "=inspect.lua"));
        !result)
        return result;

    // apply compatibility shims defined in API
    sol::optional<sol::protected_function> applyShims = lua["__mupen_apply_shims"];
    if (!applyShims) return std::unexpected(QStringLiteral("__mupen_apply_shims is not defined"));
    if (auto result = check((*applyShims)()); !result) return result;

    // we don't want to expose the shim function to the script
    lua.set("__mupen_apply_shims", sol::lua_nil);

    // apply sandbox.lua if not trusted
    if (!trusted)
    {
        if (auto result = check(lua.safe_script(LuaResources::sandbox(), sol::script_pass_on_error, "=sandbox.lua"));
            !result)
            return result;
    }

    return check(lua.safe_script_file(path.toStdString(), sol::script_pass_on_error));
}

void LuaRealm::stop()
{
    if (!m_lua || m_stopping) return;

    m_stopping = true;
    invokeHandlers(LuaEvent::Stop);

    // close script-owned windows, free window-owned handlers
    for (const auto &window : m_windows)
    {
        window->close();
        window->releaseLua();
    }
    if (m_mainWindow) m_mainWindow->releaseLua();

    // after the last handlers have run, as they can still add actions
    if (m_actions) m_actions->removeOwnedBy(this);

    // free handlers and callbacks
    for (size_t i = 0; i < static_cast<size_t>(LuaEvent::NumKeys); ++i)
    {
        const auto key = static_cast<LuaEvent>(i);
        if (const auto n = m_handlers[key].size(); n > 0) handlerCountChanged(key, -static_cast<int>(n));
    }
    m_handlers.clear();
    m_pendingCallbacks.clear();
    m_messageHandler.reset();

    // free the Lua state; m_lua is emptied first so finalizers can't add handlers on the closing state
    auto closing = std::exchange(m_lua, std::nullopt);
    closing.reset();

    // free window objects
    m_activeWindow = nullptr;
    m_mainWindow.reset();
    m_windows.clear();

    m_running = false;
    m_stopping = false;
    stopped();
}

void LuaRealm::requestStop()
{
    if (m_stopRequested) return;
    m_stopRequested = true;
    QMetaObject::invokeMethod(this, &LuaRealm::stop, Qt::QueuedConnection);
}

// Lua state
// ============================================

void LuaRealm::print(const QString &text)
{
    printed(text);
    limitQueuedOutput(text.size());
}

void LuaRealm::limitQueuedOutput(qsizetype size)
{
    constexpr qsizetype maxQueued = 0x10000;
    m_queuedOutput += size;
    if (m_queuedOutput < maxQueued) return;

    // the GUI handles this after everything printed so far
    m_queuedOutput = 0;
    if (auto *context = EmuContext::instance()) context->invokeOnGuiBlocking([] {});
}

void LuaRealm::logScriptError(const sol::error &err)
{
    if (m_stopRequested) return;
    print(QString("[Error handler] %1\n").arg(QString::fromUtf8(err.what())));
}

std::string LuaRealm::queryHint(std::string_view key) const
{
    if (auto it = m_hints.find(key); it != m_hints.end()) return it->second;
    if (auto it = LUA_HINTS.find(key); it != LUA_HINTS.end()) return it->second.first;
    return {};
}

void LuaRealm::setHint(std::string_view key, std::string_view value)
{
    auto it = m_hints.find(key);
    if (it != m_hints.end())
    {
        it->second = value;
        return;
    }
    m_hints.emplace(key, value);
}

uint64_t LuaRealm::inputCount() const
{
    const auto *ctx = EmuContext::instance();
    return ctx ? ctx->inputPollCount() - m_inputCountBase : 0;
}

// Handlers and callbacks
// ============================================

void LuaRealm::addHandler(LuaEvent key, const sol::main_reference &func)
{
    if (!m_lua) return;
    m_handlers[key].add(state(), func, m_messageHandler);
    handlerCountChanged(key, 1);
}

bool LuaRealm::removeHandler(LuaEvent key, const sol::main_reference &func)
{
    if (!m_lua) return false;
    if (!m_handlers[key].remove(func)) return false;
    handlerCountChanged(key, -1);
    return true;
}

void LuaRealm::invokeHandlers(LuaEvent key, int nargs)
{
    // after a stop request, only atstop still runs
    if (m_stopRequested && key != LuaEvent::Stop)
    {
        lua_pop(state(), nargs);
        return;
    }

    // as on Win32, an error stops the script and skips its remaining handlers for this event
    m_handlers[key].invoke(state(), nargs, [this](const sol::error &err) {
        logScriptError(err);
        if (!m_stopping) requestStop();
        return false;
    });
}

uint64_t LuaRealm::addPendingCallback(const sol::main_reference &func)
{
    const auto id = m_nextPendingId++;
    m_pendingCallbacks.emplace(id, sol::main_protected_function(state(), func, m_messageHandler));
    return id;
}

void LuaRealm::invokePendingCallback(uint64_t id, int nargs)
{
    lua_State *L = state();
    auto node = m_pendingCallbacks.extract(id);
    if (!node.empty() && !m_stopRequested)
    {
        const sol::variadic_args args(L, lua_gettop(L) - nargs + 1);
        const sol::protected_function_result result = node.mapped()(args);
        if (!result.valid()) logScriptError(result.get<sol::error>());
    }
    sol::stack::remove(L, -nargs, nargs);
}

// Windows
// ============================================

LuaWindow *LuaRealm::mainWindow()
{
    if (!m_lua) return nullptr;
    if (!m_mainWindow) m_mainWindow = std::make_unique<LuaWindow>(this, m_mainDisplay);
    return m_mainWindow.get();
}

LuaWindow *LuaRealm::activeWindow()
{
    if (!m_lua) return nullptr;
    return m_activeWindow ? m_activeWindow : mainWindow();
}

LuaWindow *LuaRealm::setActiveWindow(LuaWindow *window)
{
    return std::exchange(m_activeWindow, window);
}

LuaWindow *LuaRealm::findWindow(std::string_view id) const
{
    auto it = std::ranges::find(m_windows, id, [](const auto &window) { return std::string_view(window->id()); });
    return it != m_windows.end() ? it->get() : nullptr;
}

LuaWindow *LuaRealm::addWindow(std::unique_ptr<LuaWindow> window)
{
    return m_windows.emplace_back(std::move(window)).get();
}

void LuaRealm::paintWindows(
    std::chrono::steady_clock::time_point now, std::chrono::steady_clock::duration slack, bool force)
{
    if (!m_lua || !m_running || m_stopRequested) return;

    // like Windows, atupdatescreen runs at the main window's paint rate, so the main window is needed even unused
    if (mainWindow()->paint(now, slack, force)) invokeHandlers(LuaEvent::UpdateScreen);

    // by index, as a handler can create windows
    for (size_t i = 0; i < m_windows.size(); ++i) m_windows[i]->paint(now, slack, force);
}
