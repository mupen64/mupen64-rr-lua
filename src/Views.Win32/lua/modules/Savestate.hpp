/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Main.hpp>
#include <ThreadPool.hpp>
#include <lua/LuaCallback.hpp>
#include <lua/LuaRealmManager.hpp>
#include <lua/LuaThread.hpp>
#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <filesystem>
#include <string_view>
#include <vector>

namespace LuaCore::Savestate
{
static auto make_callback(sol::main_protected_function handler)
{
    // sol accepts nil for function parameters.
    if (!handler.valid()) throw sol::error("expected a function");

    auto *realm = LuaRealmManager::instance().get_by_state(handler.lua_state());
    auto fn = std::make_shared<sol::main_protected_function>(std::move(handler));
    realm->pending_callbacks.insert(fn);
    const LuaCallback callback{realm->weak_from_this(), fn};
    return [callback](const Core::CoreSTCallbackInfo &info, const std::vector<uint8_t> &buf) {
        callback.invoke([&](LuaRealm &owner, const auto &fn) {
            if (owner.is_stopping || !owner.pending_callbacks.erase(fn)) return;
            (*fn)(static_cast<lua_Integer>(info.result),
                std::string_view(reinterpret_cast<const char *>(buf.data()), buf.size()));
        });
    };
}

static void submit_file(const std::filesystem::path &path, std::string_view operation,
    sol::main_protected_function handler, sol::object warnings)
{
    const bool ignore_warnings = truthy(warnings);
    const auto job = operation == "save" ? Core::CoreSTJob::Save : Core::CoreSTJob::Load;
    const auto callback = make_callback(std::move(handler));
    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([=] {
        g_main_ctx.core_ctx->st_do_file(path, job, callback, ignore_warnings);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}

static void do_file(
    sol::stack_object filename, std::string_view operation, sol::main_protected_function handler, sol::object warnings)
{
    submit_file(check_string(filename), operation, std::move(handler), std::move(warnings));
}

static void do_slot(
    lua_Integer slot, std::string_view operation, sol::main_protected_function handler, sol::object warnings)
{
    const auto path = LuaThread::on_ui([&] { return get_st_with_slot_path(slot - 1); });
    submit_file(path, operation, std::move(handler), std::move(warnings));
}

static void do_memory(sol::optional<std::string_view> data, std::string_view operation,
    sol::main_protected_function handler, sol::object warnings)
{
    const bool ignore_warnings = truthy(warnings);
    const auto job = operation == "save" ? Core::CoreSTJob::Save : Core::CoreSTJob::Load;
    const auto callback = make_callback(std::move(handler));
    std::vector<uint8_t> buffer;
    if (data) buffer.assign(data->begin(), data->end());

    g_main_ctx.core_ctx->vr_wait_increment();
    ThreadPool::submit_task([buffer = std::move(buffer), job, callback, ignore_warnings] {
        g_main_ctx.core_ctx->st_do_memory(buffer, job, callback, ignore_warnings);
        g_main_ctx.core_ctx->vr_wait_decrement();
    });
}
} // namespace LuaCore::Savestate
