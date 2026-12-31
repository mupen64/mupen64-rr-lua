/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Hotkey.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <variant>

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <sol/sol.hpp>

#include <Common.Views/Hotkey.hpp>
#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
static sol::table make_trigger(sol::state_view lua, const ::Hotkey::Trigger &trigger)
{
    if (std::holds_alternative<std::monostate>(trigger)) return lua.create_table_with("type", "none");
    if (const auto *keycode = std::get_if<::Hotkey::KeyCode>(&trigger))
        return lua.create_table_with("type", "keycode", "value", keycode->get());
    return lua.create_table_with("type", "mousebutton", "value", std::get<::Hotkey::MouseButton>(trigger).get());
}

static ::Hotkey::Trigger check_trigger(const sol::table &trigger)
{
    const std::string type = trigger["type"];
    if (type == "none") return std::monostate{};
    if (type != "keycode" && type != "mousebutton") throw sol::error("Unknown hotkey trigger type: " + type);

    const lua_Integer value = trigger["value"];
    if (type == "keycode") return ::Hotkey::KeyCode(static_cast<SDL_Keycode>(value));
    return ::Hotkey::MouseButton(static_cast<SDL_MouseButtonFlags>(value));
}

void Hotkey::register_functions(sol::state_view lua)
{
    auto hotkey = lua.create_named_table("hotkey");
    hotkey.set_function("prompt", &Hotkey::prompt, this);
}

sol::variadic_results Hotkey::prompt(sol::this_state, sol::stack_object)
{
    unsupported("hotkey.prompt");
}

::Hotkey Hotkey::check_hotkey(const sol::table &options)
{
    const sol::object trigger_value = options["trigger"];
    const sol::object key_value = options["key"];
    const bool has_trigger = trigger_value.get_type() != sol::type::lua_nil;
    const bool has_key = key_value.get_type() != sol::type::lua_nil;
    if (has_trigger == has_key) throw sol::error("Expected exactly one of 'trigger' or deprecated 'key'");

    ::Hotkey hotkey = ::Hotkey::make_empty();
    if (has_trigger)
    {
        hotkey.trigger = check_trigger(trigger_value.as<sol::table>());
    }
    else
    {
        const auto key = static_cast<uint32_t>(key_value.as<lua_Integer>());
        const auto trigger = vk_to_trigger(key);
        if (!trigger) throw sol::error("Unknown Windows virtual keycode: " + std::to_string(key));
        hotkey.trigger = *trigger;
    }

    hotkey.ctrl = truthy(options["ctrl"]);
    hotkey.shift = truthy(options["shift"]);
    hotkey.alt = truthy(options["alt"]);
    const sol::object context = options["context"];
    hotkey.context = context.valid() ? check_string(context) : "window.builtin.main";
    return hotkey;
}

sol::table Hotkey::make_hotkey(sol::state_view lua, const ::Hotkey &hotkey)
{
    return lua.create_table_with("trigger", make_trigger(lua, hotkey.trigger), "ctrl", hotkey.ctrl, "shift",
        hotkey.shift, "alt", hotkey.alt, "context", hotkey.context);
}

std::optional<::Hotkey::Trigger> Hotkey::vk_to_trigger(uint32_t)
{
    unsupported("The deprecated 'key' hotkey field");
}
} // namespace LuaCore
