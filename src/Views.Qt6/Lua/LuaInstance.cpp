/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"
#include "EmuContext.hpp"
#include "LuaInternal.hpp"
#include "Painter/LuaPainter.hpp"
#include "Painter/LuaPainterImage.hpp"
#include "Painter/LuaWindow.hpp"
#include "Resources.hpp"

#include <Common.Views/LuaHints.hpp>

#include <lua.hpp>

#include <QFile>
#include <QFileInfo>
#include <qobject.h>
#include <qtypes.h>
#include <algorithm>
#include <string>
#include <utility>

LuaInstance::LuaInstance(QObject *parent) : QObject(parent)
{
}

LuaInstance::LuaInstance(const QString &path, QObject *parent) : QObject(parent), m_path(path)
{
    m_name = QFileInfo(path).fileName();
}

LuaInstance::~LuaInstance()
{
    stop();
}

QString LuaInstance::name() const
{
    if (!m_name.isEmpty()) return m_name;
    if (!m_path.isEmpty()) return QFileInfo(m_path).fileName();
    //% "Untitled Script"
    return qtTrId("lua.no-script-title");
}

void LuaInstance::setPath(QStringView path)
{
    if (m_path == path) return;
    m_path = path.toString();
    m_name = QFileInfo(m_path).fileName();
    pathChanged();
    nameChanged();
}

void LuaInstance::setTrusted(bool trusted)
{
    if (m_trusted == trusted) return;
    m_trusted = trusted;
    trustedChanged();
}

void LuaInstance::setLastError(const QString &err)
{
    if (m_lastError == err) return;
    m_lastError = err;
    lastErrorChanged();
}

LuaInstance *LuaInstance::fromState(lua_State *L)
{
    return LuaInternal::getInstance(L);
}

void LuaInstance::clearLogs()
{
    m_logs.clear();
    logsChanged();
}

void LuaInstance::appendLog(QStringView text)
{
    constexpr qsizetype maxLogLength = 0x10000;
    m_logs.append(text);
    if (m_logs.size() > maxLogLength)
    {
        m_logs.remove(0, m_logs.size() - maxLogLength / 2);
    }
    logAdded(text);
    logsChanged();
}

std::string LuaInstance::queryHint(std::string_view key) const
{
    using namespace std::string_literals;
    if (auto it = m_hints.find(key); it != m_hints.end()) return it->second;
    if (auto it = LUA_HINTS.find(key); it != LUA_HINTS.end()) return it->second.first;
    return ""s;
}

void LuaInstance::setHint(std::string_view key, std::string_view value)
{
    auto it = m_hints.find(key);
    if (it != m_hints.end())
    {
        it->second = value;
        return;
    }
    m_hints.emplace(key, value);
}

void LuaInstance::paintWindows(std::chrono::steady_clock::time_point now, bool force)
{
    if (!m_lua || !m_running || m_stopRequested) return;

    // like Windows, atupdatescreen runs at the main window's paint rate, so the main window is needed even unused
    if (mainWindow()->paint(now, force)) invokeHandlers(LuaEvent::UpdateScreen);

    // by index, as a handler can create windows
    for (size_t i = 0; i < m_windows.size(); ++i) m_windows[i]->paint(now, force);
}

quint64 LuaInstance::inputCount() const
{
    const auto *ctx = EmuContext::instance();
    return ctx ? ctx->inputPollCount() - m_inputCountBase : 0;
}

void LuaInstance::addHandler(LuaEvent key, const sol::main_reference &func)
{
    if (!m_lua) return;
    m_handlers[key].add(state(), func, m_messageHandler);
    handlerCountChanged(key, 1);
}

bool LuaInstance::removeHandler(LuaEvent key, const sol::main_reference &func)
{
    if (!m_lua) return false;
    if (!m_handlers[key].remove(func)) return false;
    handlerCountChanged(key, -1);
    return true;
}

void LuaInstance::invokeHandlers(LuaEvent key, int nargs)
{
    // after stop(), only atstop still runs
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

void LuaInstance::requestStop()
{
    if (m_stopRequested) return;
    m_stopRequested = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            if (m_stopRequested) stop();
        },
        Qt::QueuedConnection);
}

uint64_t LuaInstance::addPendingCallback(const sol::main_reference &func)
{
    const auto id = m_nextPendingId++;
    m_pendingCallbacks.emplace(id, sol::main_protected_function(state(), func, m_messageHandler));
    return id;
}

void LuaInstance::invokePendingCallback(uint64_t id, int nargs)
{
    lua_State *L = state();
    auto node = m_pendingCallbacks.extract(id);
    if (!node.empty() && !m_stopRequested)
    {
        const sol::variadic_args args(L, lua_gettop(L) - nargs + 1);
        sol::protected_function_result result = node.mapped()(args);
        if (!result.valid()) logScriptError(result.get<sol::error>());
    }
    sol::stack::remove(L, -nargs, nargs);
}

void LuaInstance::logScriptError(const sol::error &err)
{
    if (m_stopRequested) return;
    appendLog(QString("[Error handler] %1\n").arg(QString::fromUtf8(err.what())));
}

void LuaInstance::setMainDisplay(EmuDisplay *display)
{
    m_mainDisplay = display;
}

LuaWindow *LuaInstance::mainWindow()
{
    if (!m_lua) return nullptr;
    if (!m_mainWindow) m_mainWindow = std::make_unique<LuaWindow>(this, m_mainDisplay);
    return m_mainWindow.get();
}

LuaWindow *LuaInstance::activeWindow()
{
    if (!m_lua) return nullptr;
    return m_activeWindow ? m_activeWindow : mainWindow();
}

LuaWindow *LuaInstance::findWindow(std::string_view id) const
{
    auto it = std::ranges::find(m_windows, id, [](const auto &window) { return std::string_view(window->id()); });
    return it != m_windows.end() ? it->get() : nullptr;
}

LuaWindow *LuaInstance::addWindow(std::unique_ptr<LuaWindow> window)
{
    return m_windows.emplace_back(std::move(window)).get();
}

bool LuaInstance::start()
{
    if (m_running) return false;

    // remove any previously set error (it isn't applicable)
    setLastError(QString());

    // reset any local state; hints start from their defaults, as each Win32 run gets a fresh realm
    m_hints.clear();
    const auto *ctx = EmuContext::instance();
    m_inputCountBase = ctx ? ctx->inputPollCount() : 0;

    if (m_path.isEmpty())
    {
        //% "Script path is empty"
        QString err = qtTrId("lua.error.empty-script-path");
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    if (!QFile::exists(m_path))
    {
        //% "Script file does not exist: %1"
        QString err = qtTrId("lua.error.script-does-not-exist").arg(m_path);
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    sol::state &lua = m_lua.emplace();
    lua.open_libraries();
    m_messageHandler = sol::main_protected_function::get_default_handler(lua);

    // store a pointer to the current instance on the registry
    lua.registry()[LuaInternal::INSTANCE_KEY] = sol::lightuserdata_value(this);

    QString error;
    const auto check = [&error](sol::protected_function_result result) {
        if (result.valid()) return true;
        sol::error err = result;
        error = QString::fromUtf8(err.what());
        return false;
    };

    // Mirrors LuaRealm::start() on Windows. Each step must succeed before the next one runs: in particular, the user
    // script must never run if a prelude failed, as that could compromise the sandbox.
    const bool ok = [&] {
        // import API definitions, stubs, and shims; the native functions registered below replace them.
        if (!check(lua.safe_script(LuaResources::api(), sol::script_pass_on_error, "=api.lua"))) return false;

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
        LuaWindow::registerType(lua);
        LuaPainter::registerType(lua);
        LuaPainterImage::registerType(lua);

        // import inspect.lua
        if (!check(lua.safe_script(LuaResources::inspect(), sol::script_pass_on_error, "=inspect.lua"))) return false;

        // apply compatibility shims defined in API
        sol::optional<sol::protected_function> applyShims = lua["__mupen_apply_shims"];
        if (!applyShims)
        {
            error = QStringLiteral("__mupen_apply_shims is not defined");
            return false;
        }
        if (!check((*applyShims)())) return false;
        // we don't want to expose the shim function to the script
        lua.set("__mupen_apply_shims", sol::lua_nil);

        // apply sandbox.lua if not trusted
        if (!m_trusted && !check(lua.safe_script(LuaResources::sandbox(), sol::script_pass_on_error, "=sandbox.lua")))
            return false;

        return check(lua.safe_script_file(m_path.toStdString(), sol::script_pass_on_error));
    }();

    // a top-level stop() isn't an error: the script starts, then the queued stop ends it
    if (!ok && !m_stopRequested)
    {
        // log the error
        appendLog(QString("[Error] %1\n").arg(error));
        setLastError(error);

        // stop the engine completely
        errorOccurred(error);
        stop();
        return false;
    }

    // mark the script as running
    m_running = true;
    runningChanged();
    started();
    //% "Script started: %1"
    appendLog(qtTrId("lua.info.script-started").arg(name()) + u'\n');
    return true;
}

void LuaInstance::stop()
{
    if (!m_running && !m_lua) return;

    if (m_lua)
    {
        m_stopping = true;
        invokeHandlers(LuaEvent::Stop);

        // close script-owned windows, free window-owned handlers
        for (const auto &window : m_windows)
        {
            window->close();
            window->releaseLua();
        }
        if (m_mainWindow) m_mainWindow->releaseLua();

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
        m_stopping = false;
    }
    m_stopRequested = false;

    if (m_running)
    {
        // mark the script as stopped
        m_running = false;
        runningChanged();
        stopped();
        //% "Script stopped: %1"
        appendLog(qtTrId("lua.info.script-stopped").arg(name()) + u'\n');
    }
}

void LuaInstance::restart()
{
    stop();
    start();
}
