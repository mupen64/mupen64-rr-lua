/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"
#include "LuaInternal.hpp"
#include "Resources.hpp"

#include <lua.hpp>

#include <QFile>
#include <QFileInfo>
#include <qobject.h>
#include <qtypes.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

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
    return qtTrId("lua.noScriptTitle");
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
    constexpr qsizetype MAX_LOG_LENGTH = 0x10000;
    m_logs.append(text);
    if (m_logs.size() > MAX_LOG_LENGTH)
    {
        m_logs.remove(0, m_logs.size() - MAX_LOG_LENGTH / 2);
    }
    logAdded(text);
    logsChanged();
}

std::string LuaInstance::queryHint(std::string_view key) const
{
    using namespace std::string_literals;
    auto it = m_hints.find(key);
    return (it != m_hints.end()) ? it->second : ""s;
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

void LuaInstance::registerCallback(LuaCallbackKey key, const sol::main_reference &func)
{
    if (!m_lua) return;
    m_callbacks[key].emplace_back(state(), func, m_errorHandler);
}

bool LuaInstance::unregisterCallback(LuaCallbackKey key, const sol::main_reference &func)
{
    if (!m_lua) return false;

    auto it = m_callbacks.find(key);
    if (it == m_callbacks.end()) return false;

    // find the callback by identicality
    auto &callbacks = it->second;
    auto match = std::ranges::find_if(callbacks, [&](const auto &callback) { return callback == func; });
    if (match == callbacks.end()) return false;

    callbacks.erase(match);
    return true;
}

void LuaInstance::invokeCallback(LuaCallbackKey key, int nargs)
{
    // if (!m_lua || !m_running) return;
    lua_State *L = state();

    auto it = m_callbacks.find(key);
    if (it == m_callbacks.end() || it->second.empty())
    {
        // pop arguments off the stack
        sol::stack::remove(L, -nargs, nargs);
        return;
    }

    // refers to the arguments on the stack; each call pushes its own copy of them
    const sol::variadic_args args(L, lua_gettop(L) - nargs + 1);

    // iterate over a copy, because callbacks can register or unregister callbacks while they run
    const auto callbacks = it->second;
    for (const auto &callback : callbacks)
    {
        sol::protected_function_result result = callback(args);
        if (!result.valid())
        {
            sol::error err = result;
            appendLog(QString("[Error callback] %1\n").arg(QString::fromUtf8(err.what())));
        }
    }
    // pop arguments off the stack
    sol::stack::remove(L, -nargs, nargs);
}

// void LuaInstance::dispatchVI()
// {
//     invokeCallback(LuaCallbackKey::VI);
// }
//
// void LuaInstance::dispatchUpdateScreen()
// {
//     invokeCallback(LuaCallbackKey::UpdateScreen);
// }
//
// void LuaInstance::dispatchInput(int controllerIndex)
// {
//     if (!m_lua || !m_running) return;
//     ++m_inputCount;
//     // the official API passes a 0-based controller index (see emu.atinput)
//     sol::stack::push(state(), controllerIndex);
//     invokeCallback(LuaCallbackKey::Input, 1);
// }
//
// void LuaInstance::dispatchInterval()
// {
//     invokeCallback(LuaCallbackKey::Interval);
// }
//
// void LuaInstance::dispatchReset()
// {
//     invokeCallback(LuaCallbackKey::Reset);
// }
//
// void LuaInstance::dispatchSaveState()
// {
//     invokeCallback(LuaCallbackKey::SaveState);
// }
//
// void LuaInstance::dispatchLoadState()
// {
//     invokeCallback(LuaCallbackKey::LoadState);
// }

bool LuaInstance::start()
{
    if (m_running) return false;

    // remove any previously set error (it isn't applicable)
    setLastError(QString());

    // reset any local state
    m_inputCount = 0;

    if (m_path.isEmpty())
    {
        //% "Script path is empty"
        QString err = qtTrId("lua.error.emptyScriptPath");
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    if (!QFile::exists(m_path))
    {
        //% "Script file does not exist: %1"
        QString err = qtTrId("lua.error.scriptDoesNotExist").arg(m_path);
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    sol::state &lua = m_lua.emplace();
    lua.open_libraries();
    m_errorHandler = sol::main_protected_function::get_default_handler(lua);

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
        // API definitions and stubs; the native functions registered below replace them.
        if (!check(lua.safe_script(LuaResources::api(), sol::script_pass_on_error, "=api.lua"))) return false;

        LuaInternal::registerGlobalAPIs(lua);
        LuaInternal::registerEmuAPIs(lua);
        LuaInternal::registerMemoryAPIs(lua);
        LuaInternal::registerJoypadAPIs(lua);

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
        lua["__mupen_apply_shims"] = sol::lua_nil;

        // apply sandbox.lua if not trusted
        if (!m_trusted && !check(lua.safe_script(LuaResources::sandbox(), sol::script_pass_on_error, "=sandbox.lua")))
            return false;

        return check(lua.safe_script_file(m_path.toStdString(), sol::script_pass_on_error));
    }();

    if (!ok)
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
    appendLog(qtTrId("lua.info.scriptStarted").arg(name()) + u'\n');
    return true;
}

void LuaInstance::stop()
{
    if (!m_running && !m_lua) return;

    if (m_lua)
    {
        invokeCallback(LuaCallbackKey::Stop);

        // references must be released before their state closes
        m_callbacks.clear();
        m_errorHandler.reset();

        // free the Lua state; m_lua is emptied first so finalizers can't register callbacks on the closing state
        auto closing = std::exchange(m_lua, std::nullopt);
    }

    if (m_running)
    {
        // mark the script as stopped
        m_running = false;
        runningChanged();
        stopped();
        //% "Script stopped: %1"
        appendLog(qtTrId("lua.info.scriptStopped").arg(name()) + u'\n');
    }
}

void LuaInstance::restart()
{
    stop();
    start();
}
