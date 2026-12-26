--
-- Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

--
-- Demonstrates the usage of the action API.
-- Start the script, and ensure that:
-- 1. There is a top-level menu popup titled "action-api-demo"
-- 2. The menu hierarchy matches the action hierarchy
-- 3. Pressing "Print 'Hello World!'" prints "Hello World!" to the console
-- 4. Pressing "Change Name of This Action..." prompts for a new name and changes the name of that action.
-- 5. The hotkey for "Change Name of This Action..." works (default Ctrl+U)
-- 6. Pressing "Change Hotkey..." prompts for a new hotkey and changes the hotkey of "Change Name of This Action..."
-- 7. Pressing "click-child-to-remove-it > Item X" removes that action
-- 8. Pressing "Parameterized Action..." prompts for a parameter with a prefilled value and a few hints, and prints it to the console.
-- 9. Stopping the script removes the "action-api-demo" menu.

dofile(assert(debug.getinfo(1).source:sub(2):gsub("\\", "/"):match("^(.-)manual/[^/]+$")) .. "test_prelude.lua")

local display_name = "Change Name of This Action..."

local SAY_HELLO_WORLD_ACTION = "action-api-demo.print-hello-world"
local CHANGE_NAME_ACTION = "action-api-demo.change-name"
local CHANGE_HOTKEY_ACTION = "action-api-demo.change-hotkey"
local PARAMETERIZED_ACTION = "action-api-demo.parameterized-action"
local TOGGLE_HOTKEY_LOCK_ACTION = "action-api-demo.toggle-hotkey-lock"
local RANDOM_ITEM_ACTION = "action-api-demo.click-child-to-remove-it.item-%d"

assert(action.add({
    path = SAY_HELLO_WORLD_ACTION,
    get_display_name = function() return "Print 'Hello World!'" end,
    on_press = function()
        print("Hello World!")
    end
}))

assert(action.add({
    path = CHANGE_NAME_ACTION,
    on_press = function()
        local str = input.prompt("Action display name",
            action.get_display_name(CHANGE_NAME_ACTION))
        if str then
            display_name = str
            action.notify_display_name_changed(CHANGE_NAME_ACTION)
        end
    end,
    get_display_name = function()
        return display_name
    end,
}))

assert(action.add({
    path = CHANGE_HOTKEY_ACTION,
    get_display_name = function() return "Change Hotkey..." end,
    on_press = function()
        local _, selected_hotkey = hotkey.prompt("Change the hotkey of that other action")
        if selected_hotkey then
            assert(action.associate_hotkey(CHANGE_NAME_ACTION, selected_hotkey, true))
        end
    end
}))

assert(action.add({
    path = PARAMETERIZED_ACTION,
    get_display_name = function() return "Parameterized Action..." end,
    on_press = function(params)
        print(params)
    end,
    params = {
        {
            key = 'param1',
            name = "First Parameter",
            validator = function(str)
                if #str > 1 then
                    return nil
                else
                    return "Parameter must be at least 2 characters long"
                end
            end,
            get_initial_value = function()
                return tostring(os.clock())
            end,
            get_hints = function(value)
                return {
                    "Current time is " .. tostring(os.clock()),
                    "You entered: " .. tostring(value)
                }
            end
        }
    }
}))

assert(action.add({
    path = TOGGLE_HOTKEY_LOCK_ACTION,
    get_display_name = function() return "Lock/Unlock Hotkeys" end,
    has_separator = true,
    on_press = function()
        action.lock_hotkeys(not action.get_hotkeys_locked())
        print("Hotkeys are now " .. (action.get_hotkeys_locked() and "locked" or "unlocked"))
    end
}))

for i = 1, 10, 1 do
    local path = string.format(RANDOM_ITEM_ACTION, i)
    assert(action.add({
        path = path,
        get_display_name = function() return string.format("Item %d", i) end,
        on_press = function()
            local removed_items = action.remove(path)
            print("removed items", removed_items)
        end
    }))
end

assert(action.associate_hotkey(CHANGE_NAME_ACTION, {
    trigger = {
        type = "keycode",
        value = Mupen.keycode.SDLK_U,
    },
    ctrl = true,
}, false))
