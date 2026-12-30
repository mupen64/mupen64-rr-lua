/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaRealm.hpp"
#include "LuaInternal.hpp"
#include "LuaSavestateReply.hpp"
#include "LuaUtils.hpp"
#include "EmuContext.hpp"
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <QObject>

#include <Common.Views/SavestateSlots.hpp>

#include <lua.hpp>
#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

Core::CoreSTJob toJob(std::string_view job)
{
    if (job == "save") return Core::CoreSTJob::Save;
    if (job == "load") return Core::CoreSTJob::Load;
    throw std::invalid_argument(R"(job must be "save" or "load")");
}

/** @brief Wraps a Lua callback so it receives the job's result and buffer, unless the script has stopped since. */
EmuContext::SavestateCallback toSavestateCallback(sol::this_state L, const sol::main_protected_function &callback)
{
    auto *realm = getRealm(L);
    const auto id = realm->addPendingCallback(callback);

    // as on Windows, the thread finishing the job waits for the callback
    auto reply = std::make_shared<LuaSavestateReply>();
    QObject::connect(
        reply.get(), &LuaSavestateReply::finished, realm,
        [realm, id](Core::CoreResult result, const std::vector<uint8_t> &buffer) {
            lua_State *state = realm->state();
            if (!state) return;

            lua_pushinteger(state, static_cast<lua_Integer>(result));
            lua_pushlstring(state, reinterpret_cast<const char *>(buffer.data()), buffer.size());
            realm->invokePendingCallback(id, 2);
        },
        Qt::BlockingQueuedConnection);
    return [reply](Core::CoreResult result, const std::vector<uint8_t> &buffer) { reply->finished(result, buffer); };
}

void doFile(sol::this_state L, const std::string &path, std::string_view job,
    const sol::main_protected_function &callback, sol::optional<bool> ignoreWarnings)
{
    EmuContext::instance()->doSavestateFile(
        std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t *>(path.data()), path.size())),
        toJob(job), toSavestateCallback(L, callback), ignoreWarnings.value_or(false));
}

void doSlot(sol::this_state L, lua_Integer slot, std::string_view job, const sol::main_protected_function &callback,
    sol::optional<bool> ignoreWarnings)
{
    // slots are numbered from 1 in Lua
    if (slot < 1 || slot > SavestateSlots::slot_count)
        throw std::invalid_argument(std::format("slot must be between 1 and {}", SavestateSlots::slot_count));

    const auto coreJob = toJob(job);
    onGui([slot = static_cast<size_t>(slot - 1), coreJob, callback = toSavestateCallback(L, callback),
              ignoreWarnings = ignoreWarnings.value_or(false)] {
        EmuContext::instance()->doSavestateSlot(slot, coreJob, callback, ignoreWarnings);
    });
}

void doMemory(sol::this_state L, std::string_view buffer, std::string_view job,
    const sol::main_protected_function &callback, sol::optional<bool> ignoreWarnings)
{
    // allocate a new buffer to save the savestate in C++
    EmuContext::instance()->doSavestateMemory(std::vector<uint8_t>(buffer.begin(), buffer.end()), toJob(job),
        toSavestateCallback(L, callback), ignoreWarnings.value_or(false));
}

} // namespace

void registerSavestateAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "savestate", {
        reg<"do_file", doFile>,
        reg<"do_slot", doSlot>,
        reg<"do_memory", doMemory>,
    });
    // clang-format on
}

} // namespace LuaInternal
