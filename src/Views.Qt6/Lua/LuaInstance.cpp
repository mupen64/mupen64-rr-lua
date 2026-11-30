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
#include <string>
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

std::string LuaInstance::queryHint(const std::string &key) const
{
    auto it = m_hints.find(key);
    return (it != m_hints.end()) ? it->second : "";
}

void LuaInstance::setHint(const std::string &key, const std::string &value)
{
    m_hints[key] = value;
}

void LuaInstance::registerCallback(LuaCallbackKey key, int luaFuncIndex)
{
    if (!m_l) return;

    // get a persistent reference to the function
    lua_pushvalue(m_l, luaFuncIndex);
    int ref = luaL_ref(m_l, LUA_REGISTRYINDEX);

    // insert into the callback registry
    m_callbacks[key].push_back(ref);
}

bool LuaInstance::unregisterCallback(LuaCallbackKey key, int luaFuncIndex)
{
    if (!m_l) return false;
    auto it = m_callbacks.find(key);
    if (it == m_callbacks.end()) return false;

    auto &refs = it->second;
    if (refs.empty()) return false;

    // find the callback by identicality
    auto matchIter = std::find_if(refs.begin(), refs.end(), [&](int ref) {
        lua_rawgeti(m_l, LUA_REGISTRYINDEX, ref);
        bool match = lua_rawequal(m_l, -1, luaFuncIndex);
        lua_pop(m_l, 1);
        return match;
    });
    if (matchIter == refs.end()) return false;

    // remove in O(1) by swap (this might break existing behaviour)
    std::swap(*matchIter, *(refs.end() - 1));
    refs.pop_back();

    return true;
}

void LuaInstance::invokeCallback(LuaCallbackKey key, int nargs)
{
    if (!m_l || !m_running) return;

    auto it = m_callbacks.find(key);
    if (it == m_callbacks.end() || it->second.empty())
    {
        // pop arguments off the stack
        if (nargs > 0) lua_pop(m_l, nargs);
        return;
    }

    auto &refs = it->second;
    for (int ref : refs)
    {
        // pull ref from registry
        lua_rawgeti(m_l, LUA_REGISTRYINDEX, ref);

        // skip any non-functions
        if (!lua_isfunction(m_l, -1))
        {
            lua_pop(m_l, 1);
            continue;
        }

        // copy arguments from underneath the function to on top of it
        for (int i = 0; i < nargs; ++i) lua_pushvalue(m_l, -(nargs + 1));

        // call the function
        if (lua_pcall(m_l, nargs, 0, 0) != LUA_OK)
        {
            const char *err = lua_tostring(m_l, -1);
            appendLog(QString("[Error callback] %1\n").arg(err ? err : ""));
            lua_pop(m_l, 1);
        }
    }
    // pop arguments off the stack
    if (nargs > 0) lua_pop(m_l, nargs);
}

void LuaInstance::dispatchVI()
{
    invokeCallback(LuaCallbackKey::VI);
}

void LuaInstance::dispatchUpdateScreen()
{
    invokeCallback(LuaCallbackKey::UpdateScreen);
}

void LuaInstance::dispatchPaint()
{
    invokeCallback(LuaCallbackKey::Paint);
}

void LuaInstance::dispatchInput(int controllerIndex)
{
    if (!m_l || !m_running) return;
    ++m_inputCount;
    // the official API passes a 0-based controller index (see emu.atinput)
    lua_pushinteger(m_l, controllerIndex);
    invokeCallback(LuaCallbackKey::Input, 1);
}

void LuaInstance::dispatchInterval()
{
    invokeCallback(LuaCallbackKey::Interval);
}

void LuaInstance::dispatchReset()
{
    invokeCallback(LuaCallbackKey::Reset);
}

void LuaInstance::dispatchSaveState()
{
    invokeCallback(LuaCallbackKey::SaveState);
}

void LuaInstance::dispatchLoadState()
{
    invokeCallback(LuaCallbackKey::LoadState);
}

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

    const QString &localPath = m_path;

    if (!QFile::exists(localPath))
    {
        //% "Script file does not exist: %1"
        QString err = qtTrId("lua.error.scriptDoesNotExist").arg(localPath);
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    m_l = luaL_newstate();
    if (!m_l)
    {
        //% "Failed to allocate Lua state"
        QString err = qtTrId("lua.error.allocStateFailed");
        appendLog(err + "\n");
        setLastError(err);
        return false;
    }

    luaL_openlibs(m_l);

    // store a pointer to the current instance on the registry
    lua_pushlightuserdata(m_l, this);
    lua_setfield(m_l, LUA_REGISTRYINDEX, LuaInternal::INSTANCE_KEY);

    // Mirrors LuaRealm::start() on Windows. Each step must succeed before the next one runs: in particular, the user
    // script must never run if a prelude failed, as that could compromise the sandbox.
    const bool ok = [&] {
        // API definitions and stubs; the native functions registered below replace them.
        if (LuaInternal::doStringView(m_l, LuaResources::api())) return false;

        LuaInternal::registerGlobalAPIs(m_l);
        LuaInternal::registerEmuAPIs(m_l);
        LuaInternal::registerMemoryAPIs(m_l);
        LuaInternal::registerJoypadAPIs(m_l);

        // import inspect.lua
        if (LuaInternal::doStringView(m_l, LuaResources::inspect())) return false;

        // apply compatibility shims defined in API
        lua_getglobal(m_l, "__mupen_apply_shims");
        if (!lua_isfunction(m_l, -1))
        {
            lua_pushstring(m_l, "__mupen_apply_shims is not defined");
            return false;
        }
        if (lua_pcall(m_l, 0, 0, 0)) return false;
        // we don't want to expose the shim function to the script
        lua_pushnil(m_l);
        lua_setglobal(m_l, "__mupen_apply_shims");

        // apply sandbox.lua if not trusted
        if (!m_trusted && LuaInternal::doStringView(m_l, LuaResources::sandbox())) return false;

        // QByteArray always has a trailing null, so this is OK
        return luaL_dofile(m_l, localPath.toUtf8().constData()) == LUA_OK;
    }();

    if (!ok)
    {
        // log the error
        const char *msg = lua_tostring(m_l, -1);
        QString err = QString::fromUtf8(msg ? msg : "Unknown Lua error");
        appendLog(QString("[Error] %1\n").arg(err));
        setLastError(err);

        // stop the engine completely
        errorOccurred(err);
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
    if (!m_running && !m_l) return;

    if (m_l)
    {
        invokeCallback(LuaCallbackKey::Stop);

        // free all ref'd callbacks
        for (auto &[key, refs] : m_callbacks)
        {
            for (int ref : refs) luaL_unref(m_l, LUA_REGISTRYINDEX, ref);
        }
        m_callbacks.clear();

        // free the Lua state
        lua_close(m_l);
        m_l = nullptr;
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
