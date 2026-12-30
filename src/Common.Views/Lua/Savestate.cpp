/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Savestate.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include <sol/sol.hpp>

#include <Core/API.hpp>
#include <Core/Types.hpp>

#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
void Savestate::register_functions(sol::state_view lua)
{
    auto savestate = lua.create_named_table("savestate");
    savestate.set_function("do_file", &Savestate::do_file, this);
    savestate.set_function("do_slot", &Savestate::do_slot, this);
    savestate.set_function("do_memory", &Savestate::do_memory, this);
}

void Savestate::stop()
{
    m_stopped = true;
    m_pending_callbacks.clear();
}

void Savestate::do_file(
    sol::stack_object filename, std::string_view operation, sol::main_protected_function handler, sol::object warnings)
{
    submit_file(check_string(filename), operation, std::move(handler), warnings);
}

void Savestate::do_slot(
    lua_Integer slot, std::string_view operation, sol::main_protected_function handler, sol::object warnings)
{
    const auto path = m_scheduler.on_ui([&] { return m_slot_path(slot - 1); });
    submit_file(path, operation, std::move(handler), warnings);
}

void Savestate::do_memory(sol::optional<std::string_view> data, std::string_view operation,
    sol::main_protected_function handler, sol::object warnings)
{
    const bool ignore_warnings = truthy(warnings);
    const auto job = operation == "save" ? Core::CoreSTJob::Save : Core::CoreSTJob::Load;
    const auto callback = make_callback(std::move(handler));
    std::vector<uint8_t> buffer;
    if (data) buffer.assign(data->begin(), data->end());

    m_core.vr_wait_increment();
    m_scheduler.submit_task([&core = m_core, buffer = std::move(buffer), job, callback, ignore_warnings] {
        core.st_do_memory(buffer, job, callback, ignore_warnings);
        core.vr_wait_decrement();
    });
}

Core::CoreSTCallback Savestate::make_callback(sol::main_protected_function handler)
{
    // sol accepts nil for function parameters.
    if (!handler.valid()) throw sol::error("expected a function");
    if (m_stopped) throw sol::error("the script has stopped");

    auto fn = std::make_shared<sol::main_protected_function>(std::move(handler));
    m_pending_callbacks.insert(fn);
    const Callback callback{&m_scheduler, m_host.weak_host(), fn};
    return [this, callback](const Core::CoreSTCallbackInfo &info, const std::vector<uint8_t> &buf) {
        callback.invoke([&](ScriptHost &host, const auto &fn) {
            if (host.stopping() || !m_pending_callbacks.erase(fn)) return;
            (*fn)(static_cast<lua_Integer>(info.result),
                std::string_view(reinterpret_cast<const char *>(buf.data()), buf.size()));
        });
    };
}

void Savestate::submit_file(const std::filesystem::path &path, std::string_view operation,
    sol::main_protected_function handler, const sol::object &warnings)
{
    const bool ignore_warnings = truthy(warnings);
    const auto job = operation == "save" ? Core::CoreSTJob::Save : Core::CoreSTJob::Load;
    const auto callback = make_callback(std::move(handler));
    m_core.vr_wait_increment();
    m_scheduler.submit_task([&core = m_core, path, job, callback, ignore_warnings] {
        core.st_do_file(path, job, callback, ignore_warnings);
        core.vr_wait_decrement();
    });
}
} // namespace LuaCore
