--
-- Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

---@meta

emu = {}
memory = {}
debugger = {}
wgui = {}
painter = {}
input = {}
joypad = {}
movie = {}
savestate = {}
iohelper = {}
avi = {}
hotkey = {}
action = {}
clipboard = {}
dialogs = {}

Mupen = {
    _VERSION = '1.6.0',
    _URL = 'https://github.com/mupen64/mupen64-rr-lua',
    _DESCRIPTION = 'Mupen64 Lua Scripting API',
    _LICENSE = 'GPL-2',

    ---@enum Keycode
    ---SDL keycodes used by hotkeys and keyboard events.
    keycode = {
        SDLK_UNKNOWN = 0x00000000,
        SDLK_RETURN = 0x0000000D,
        SDLK_ESCAPE = 0x0000001B,
        SDLK_BACKSPACE = 0x00000008,
        SDLK_TAB = 0x00000009,
        SDLK_SPACE = 0x00000020,
        SDLK_DELETE = 0x0000007F,

        SDLK_0 = 0x00000030,
        SDLK_1 = 0x00000031,
        SDLK_2 = 0x00000032,
        SDLK_3 = 0x00000033,
        SDLK_4 = 0x00000034,
        SDLK_5 = 0x00000035,
        SDLK_6 = 0x00000036,
        SDLK_7 = 0x00000037,
        SDLK_8 = 0x00000038,
        SDLK_9 = 0x00000039,
        SDLK_A = 0x00000061,
        SDLK_B = 0x00000062,
        SDLK_C = 0x00000063,
        SDLK_D = 0x00000064,
        SDLK_E = 0x00000065,
        SDLK_F = 0x00000066,
        SDLK_G = 0x00000067,
        SDLK_H = 0x00000068,
        SDLK_I = 0x00000069,
        SDLK_J = 0x0000006A,
        SDLK_K = 0x0000006B,
        SDLK_L = 0x0000006C,
        SDLK_M = 0x0000006D,
        SDLK_N = 0x0000006E,
        SDLK_O = 0x0000006F,
        SDLK_P = 0x00000070,
        SDLK_Q = 0x00000071,
        SDLK_R = 0x00000072,
        SDLK_S = 0x00000073,
        SDLK_T = 0x00000074,
        SDLK_U = 0x00000075,
        SDLK_V = 0x00000076,
        SDLK_W = 0x00000077,
        SDLK_X = 0x00000078,
        SDLK_Y = 0x00000079,
        SDLK_Z = 0x0000007A,

        SDLK_PLUS = 0x0000002B,
        SDLK_COMMA = 0x0000002C,
        SDLK_MINUS = 0x0000002D,
        SDLK_PERIOD = 0x0000002E,
        SDLK_SLASH = 0x0000002F,
        SDLK_SEMICOLON = 0x0000003B,
        SDLK_EQUALS = 0x0000003D,
        SDLK_LEFTBRACKET = 0x0000005B,
        SDLK_BACKSLASH = 0x0000005C,
        SDLK_RIGHTBRACKET = 0x0000005D,
        SDLK_GRAVE = 0x00000060,
        SDLK_APOSTROPHE = 0x00000027,

        SDLK_CAPSLOCK = 0x40000039,
        SDLK_F1 = 0x4000003A,
        SDLK_F2 = 0x4000003B,
        SDLK_F3 = 0x4000003C,
        SDLK_F4 = 0x4000003D,
        SDLK_F5 = 0x4000003E,
        SDLK_F6 = 0x4000003F,
        SDLK_F7 = 0x40000040,
        SDLK_F8 = 0x40000041,
        SDLK_F9 = 0x40000042,
        SDLK_F10 = 0x40000043,
        SDLK_F11 = 0x40000044,
        SDLK_F12 = 0x40000045,
        SDLK_F13 = 0x40000068,
        SDLK_F14 = 0x40000069,
        SDLK_F15 = 0x4000006A,
        SDLK_F16 = 0x4000006B,
        SDLK_F17 = 0x4000006C,
        SDLK_F18 = 0x4000006D,
        SDLK_F19 = 0x4000006E,
        SDLK_F20 = 0x4000006F,
        SDLK_F21 = 0x40000070,
        SDLK_F22 = 0x40000071,
        SDLK_F23 = 0x40000072,
        SDLK_F24 = 0x40000073,
        SDLK_PRINTSCREEN = 0x40000046,
        SDLK_SCROLLLOCK = 0x40000047,
        SDLK_PAUSE = 0x40000048,
        SDLK_INSERT = 0x40000049,
        SDLK_HOME = 0x4000004A,
        SDLK_PAGEUP = 0x4000004B,
        SDLK_END = 0x4000004D,
        SDLK_PAGEDOWN = 0x4000004E,
        SDLK_RIGHT = 0x4000004F,
        SDLK_LEFT = 0x40000050,
        SDLK_DOWN = 0x40000051,
        SDLK_UP = 0x40000052,

        SDLK_NUMLOCKCLEAR = 0x40000053,
        SDLK_KP_DIVIDE = 0x40000054,
        SDLK_KP_MULTIPLY = 0x40000055,
        SDLK_KP_MINUS = 0x40000056,
        SDLK_KP_PLUS = 0x40000057,
        SDLK_KP_ENTER = 0x40000058,
        SDLK_KP_1 = 0x40000059,
        SDLK_KP_2 = 0x4000005A,
        SDLK_KP_3 = 0x4000005B,
        SDLK_KP_4 = 0x4000005C,
        SDLK_KP_5 = 0x4000005D,
        SDLK_KP_6 = 0x4000005E,
        SDLK_KP_7 = 0x4000005F,
        SDLK_KP_8 = 0x40000060,
        SDLK_KP_9 = 0x40000061,
        SDLK_KP_0 = 0x40000062,
        SDLK_KP_PERIOD = 0x40000063,
        SDLK_APPLICATION = 0x40000065,
        SDLK_KP_EQUALS = 0x40000067,

        SDLK_LCTRL = 0x400000E0,
        SDLK_LSHIFT = 0x400000E1,
        SDLK_LALT = 0x400000E2,
        SDLK_LGUI = 0x400000E3,
        SDLK_RCTRL = 0x400000E4,
        SDLK_RSHIFT = 0x400000E5,
        SDLK_RALT = 0x400000E6,
        SDLK_RGUI = 0x400000E7,
        SDLK_SLEEP = 0x40000102,
        SDLK_HELP = 0x40000075,
        SDLK_MENU = 0x40000076,
        SDLK_SELECT = 0x40000077,
        SDLK_EXECUTE = 0x40000074,
        SDLK_CLEAR = 0x4000009C,
        SDLK_PRIOR = 0x4000009D,
        SDLK_SEPARATOR = 0x4000009F,
        SDLK_MUTE = 0x4000007F,
        SDLK_VOLUMEUP = 0x40000080,
        SDLK_VOLUMEDOWN = 0x40000081,

        SDLK_EXCLAIM = 0x00000021,
        SDLK_DBLAPOSTROPHE = 0x00000022,
        SDLK_HASH = 0x00000023,
        SDLK_DOLLAR = 0x00000024,
        SDLK_PERCENT = 0x00000025,
        SDLK_AMPERSAND = 0x00000026,
        SDLK_LEFTPAREN = 0x00000028,
        SDLK_RIGHTPAREN = 0x00000029,
        SDLK_ASTERISK = 0x0000002A,
        SDLK_COLON = 0x0000003A,
        SDLK_LESS = 0x0000003C,
        SDLK_GREATER = 0x0000003E,
        SDLK_QUESTION = 0x0000003F,
        SDLK_AT = 0x00000040,
        SDLK_CARET = 0x0000005E,
        SDLK_UNDERSCORE = 0x0000005F,
        SDLK_LEFTBRACE = 0x0000007B,
        SDLK_PIPE = 0x0000007C,
        SDLK_RIGHTBRACE = 0x0000007D,
        SDLK_TILDE = 0x0000007E,
        SDLK_PLUSMINUS = 0x000000B1,
        SDLK_POWER = 0x40000066,
        SDLK_STOP = 0x40000078,
        SDLK_AGAIN = 0x40000079,
        SDLK_UNDO = 0x4000007A,
        SDLK_CUT = 0x4000007B,
        SDLK_COPY = 0x4000007C,
        SDLK_PASTE = 0x4000007D,
        SDLK_FIND = 0x4000007E,
        SDLK_KP_COMMA = 0x40000085,
        SDLK_KP_EQUALSAS400 = 0x40000086,
        SDLK_ALTERASE = 0x40000099,
        SDLK_SYSREQ = 0x4000009A,
        SDLK_CANCEL = 0x4000009B,
        SDLK_RETURN2 = 0x4000009E,
        SDLK_OUT = 0x400000A0,
        SDLK_OPER = 0x400000A1,
        SDLK_CLEARAGAIN = 0x400000A2,
        SDLK_CRSEL = 0x400000A3,
        SDLK_EXSEL = 0x400000A4,
        SDLK_KP_00 = 0x400000B0,
        SDLK_KP_000 = 0x400000B1,
        SDLK_THOUSANDSSEPARATOR = 0x400000B2,
        SDLK_DECIMALSEPARATOR = 0x400000B3,
        SDLK_CURRENCYUNIT = 0x400000B4,
        SDLK_CURRENCYSUBUNIT = 0x400000B5,
        SDLK_KP_LEFTPAREN = 0x400000B6,
        SDLK_KP_RIGHTPAREN = 0x400000B7,
        SDLK_KP_LEFTBRACE = 0x400000B8,
        SDLK_KP_RIGHTBRACE = 0x400000B9,
        SDLK_KP_TAB = 0x400000BA,
        SDLK_KP_BACKSPACE = 0x400000BB,
        SDLK_KP_A = 0x400000BC,
        SDLK_KP_B = 0x400000BD,
        SDLK_KP_C = 0x400000BE,
        SDLK_KP_D = 0x400000BF,
        SDLK_KP_E = 0x400000C0,
        SDLK_KP_F = 0x400000C1,
        SDLK_KP_XOR = 0x400000C2,
        SDLK_KP_POWER = 0x400000C3,
        SDLK_KP_PERCENT = 0x400000C4,
        SDLK_KP_LESS = 0x400000C5,
        SDLK_KP_GREATER = 0x400000C6,
        SDLK_KP_AMPERSAND = 0x400000C7,
        SDLK_KP_DBLAMPERSAND = 0x400000C8,
        SDLK_KP_VERTICALBAR = 0x400000C9,
        SDLK_KP_DBLVERTICALBAR = 0x400000CA,
        SDLK_KP_COLON = 0x400000CB,
        SDLK_KP_HASH = 0x400000CC,
        SDLK_KP_SPACE = 0x400000CD,
        SDLK_KP_AT = 0x400000CE,
        SDLK_KP_EXCLAM = 0x400000CF,
        SDLK_KP_MEMSTORE = 0x400000D0,
        SDLK_KP_MEMRECALL = 0x400000D1,
        SDLK_KP_MEMCLEAR = 0x400000D2,
        SDLK_KP_MEMADD = 0x400000D3,
        SDLK_KP_MEMSUBTRACT = 0x400000D4,
        SDLK_KP_MEMMULTIPLY = 0x400000D5,
        SDLK_KP_MEMDIVIDE = 0x400000D6,
        SDLK_KP_PLUSMINUS = 0x400000D7,
        SDLK_KP_CLEAR = 0x400000D8,
        SDLK_KP_CLEARENTRY = 0x400000D9,
        SDLK_KP_BINARY = 0x400000DA,
        SDLK_KP_OCTAL = 0x400000DB,
        SDLK_KP_DECIMAL = 0x400000DC,
        SDLK_KP_HEXADECIMAL = 0x400000DD,
        SDLK_MODE = 0x40000101,
        SDLK_WAKE = 0x40000103,
        SDLK_CHANNEL_INCREMENT = 0x40000104,
        SDLK_CHANNEL_DECREMENT = 0x40000105,
        SDLK_MEDIA_PLAY = 0x40000106,
        SDLK_MEDIA_PAUSE = 0x40000107,
        SDLK_MEDIA_RECORD = 0x40000108,
        SDLK_MEDIA_FAST_FORWARD = 0x40000109,
        SDLK_MEDIA_REWIND = 0x4000010A,
        SDLK_MEDIA_NEXT_TRACK = 0x4000010B,
        SDLK_MEDIA_PREVIOUS_TRACK = 0x4000010C,
        SDLK_MEDIA_STOP = 0x4000010D,
        SDLK_MEDIA_EJECT = 0x4000010E,
        SDLK_MEDIA_PLAY_PAUSE = 0x4000010F,
        SDLK_MEDIA_SELECT = 0x40000110,
        SDLK_AC_NEW = 0x40000111,
        SDLK_AC_OPEN = 0x40000112,
        SDLK_AC_CLOSE = 0x40000113,
        SDLK_AC_EXIT = 0x40000114,
        SDLK_AC_SAVE = 0x40000115,
        SDLK_AC_PRINT = 0x40000116,
        SDLK_AC_PROPERTIES = 0x40000117,
        SDLK_AC_SEARCH = 0x40000118,
        SDLK_AC_HOME = 0x40000119,
        SDLK_AC_BACK = 0x4000011A,
        SDLK_AC_FORWARD = 0x4000011B,
        SDLK_AC_STOP = 0x4000011C,
        SDLK_AC_REFRESH = 0x4000011D,
        SDLK_AC_BOOKMARKS = 0x4000011E,
        SDLK_SOFTLEFT = 0x4000011F,
        SDLK_SOFTRIGHT = 0x40000120,
        SDLK_CALL = 0x40000121,
        SDLK_ENDCALL = 0x40000122,
        SDLK_LEFT_TAB = 0x20000001,
        SDLK_LEVEL5_SHIFT = 0x20000002,
        SDLK_MULTI_KEY_COMPOSE = 0x20000003,
        SDLK_LMETA = 0x20000004,
        SDLK_RMETA = 0x20000005,
        SDLK_LHYPER = 0x20000006,
        SDLK_RHYPER = 0x20000007,
    },

    ---@enum MouseButtonFlags
    ---SDL mouse-button bitmasks.
    mousebutton = {
        SDL_BUTTON_LMASK = 0x01,
        SDL_BUTTON_MMASK = 0x02,
        SDL_BUTTON_RMASK = 0x04,
        SDL_BUTTON_X1MASK = 0x08,
        SDL_BUTTON_X2MASK = 0x10,
    },

    ---@enum Result
    ---An enum containing results that can be returned by the core.
    result = {
        -- Generic
        -- ==========================================

        -- The operation completed successfully
        res_ok = 0,

        -- The operation was cancelled by the user
        res_cancelled = 1,

        -- VCR
        -- ==========================================

        -- The provided data has an invalid format
        vcr_invalid_format = 2,

        -- The provided file is inaccessible or does not exist
        vcr_bad_file = 3,

        -- The cheat data couldn't be written to disk
        vcr_cheat_write_failed = 4,

        -- The controller configuration is invalid
        vcr_invalid_controllers = 5,

        -- The movie's savestate is missing or invalid
        vcr_invalid_savestate = 6,

        -- The resulting frame is outside the bounds of the movie
        vcr_invalid_frame = 7,

        -- There is no rom which matches this movie
        vcr_no_matching_rom = 8,

        -- The VCR engine is idle, but must be active to complete this operation
        vcr_idle = 9,

        -- The provided freeze buffer is not from the currently active movie
        vcr_not_from_this_movie = 10,

        -- The movie's version is invalid
        vcr_invalid_version = 11,

        -- The operation requires a playback or recording task
        vcr_needs_playback_or_recording = 12,

        -- The operation requires a playback task
        vcr_needs_playback = 13,

        -- The provided start type is invalid
        vcr_invalid_start_type = 14,

        -- Another warp modify operation is already running
        vcr_warp_modify_already_running = 15,

        -- Warp modifications can only be performed during recording
        vcr_warp_modify_needs_recording_task = 16,

        -- The provided input buffer is empty
        vcr_warp_modify_empty_input_buffer = 17,

        -- The seek operation could not be initiated due to a savestate not being loaded successfully
        vcr_seek_savestate_load_failed = 18,

        -- The seek operation can't be initiated because the seek savestate interval is 0
        vcr_seek_savestate_interval_zero = 19,

        -- The seek string is malformed
        vcr_seek_string_malformed = 20,

        -- VR
        -- ==========================================

        -- Couldn't find a rom matching the provided movie
        vr_no_matching_rom = 21,

        -- An error occured during plugin loading
        vr_plugin_error = 22,

        -- The ROM or alternative rom source is invalid
        vr_rom_invalid = 23,

        -- The emulator isn't running yet
        vr_not_running = 24,

        -- Failed to open core streams
        vr_file_open_failed = 25,

        -- Savestates
        -- ==========================================

        -- The core isn't launched
        st_core_not_launched = 26,

        -- The savestate file wasn't found
        st_not_found = 27,

        -- The savestate couldn't be written to disk
        st_file_write_error = 28,

        -- Couldn't decompress the savestate
        st_decompression_error = 29,

        -- The event queue was too long
        st_event_queue_too_long = 30,

        -- The CPU registers contained invalid values
        st_invalid_registers = 31,

        -- Plugins
        -- ==========================================

        -- The plugin library couldn't be loaded
        pl_load_library_failed = 32,

        -- The plugin doesn't export a GetDllInfo function
        pl_no_get_dll_info = 33,

        -- Init
        -- ==========================================

        -- The core params are missing a critical component.
        in_missing_component = 34,
    },



    ---@deprecated Use `Mupen.keycode` instead.
    ---@alias VKeycode integer
    ---A virtual keycode.

    ---@deprecated Use `Mupen.keycode` instead.
    ---@enum VKeycodes
    -- A complete enum of Windows Virtual-Key codes.
    VKeycodes = {
        -- Mouse Buttons
        VK_LBUTTON = 0x01,  -- Left mouse button
        VK_RBUTTON = 0x02,  -- Right mouse button
        VK_CANCEL = 0x03,   -- Control-break processing
        VK_MBUTTON = 0x04,  -- Middle mouse button
        VK_XBUTTON1 = 0x05, -- X1 mouse button
        VK_XBUTTON2 = 0x06, -- X2 mouse button
        -- 0x07 Reserved

        -- Editing/Navigation
        VK_BACK = 0x08,   -- Backspace key
        VK_TAB = 0x09,    -- Tab key
        -- 0x0A–0x0B Reserved
        VK_CLEAR = 0x0C,  -- Clear key
        VK_RETURN = 0x0D, -- Enter key
        -- 0x0E–0x0F Unassigned

        -- Modifier and Lock Keys
        VK_SHIFT = 0x10,   -- Shift key
        VK_CONTROL = 0x11, -- Ctrl key
        VK_MENU = 0x12,    -- Alt (Menu) key
        VK_PAUSE = 0x13,   -- Pause key
        VK_CAPITAL = 0x14, -- Caps Lock key

        -- IME and Language
        VK_KANA = 0x15,    -- IME Kana mode
        VK_HANGUL = 0x15,  -- IME Hangul mode (same value)
        VK_IME_ON = 0x16,  -- IME On
        VK_JUNJA = 0x17,   -- IME Junja mode
        VK_FINAL = 0x18,   -- IME final mode
        VK_HANJA = 0x19,   -- IME Hanja mode
        VK_KANJI = 0x19,   -- IME Kanji mode (same value)
        VK_IME_OFF = 0x1A, -- IME Off

        -- Navigation/System
        VK_ESCAPE = 0x1B,     -- Esc key
        VK_CONVERT = 0x1C,    -- IME Convert
        VK_NONCONVERT = 0x1D, -- IME Non-convert
        VK_ACCEPT = 0x1E,     -- IME Accept
        VK_MODECHANGE = 0x1F, -- IME Mode change request
        VK_SPACE = 0x20,      -- Spacebar
        VK_PRIOR = 0x21,      -- Page Up
        VK_NEXT = 0x22,       -- Page Down
        VK_END = 0x23,        -- End
        VK_HOME = 0x24,       -- Home
        VK_LEFT = 0x25,       -- Left arrow
        VK_UP = 0x26,         -- Up arrow
        VK_RIGHT = 0x27,      -- Right arrow
        VK_DOWN = 0x28,       -- Down arrow
        VK_SELECT = 0x29,     -- Select key
        VK_PRINT = 0x2A,      -- Print key
        VK_EXECUTE = 0x2B,    -- Execute key
        VK_SNAPSHOT = 0x2C,   -- Print Screen key
        VK_INSERT = 0x2D,     -- Insert key
        VK_DELETE = 0x2E,     -- Delete key
        VK_HELP = 0x2F,       -- Help key

        -- Number Keys (0–9)
        VK_0 = 0x30, -- '0' key
        VK_1 = 0x31, -- '1' key
        VK_2 = 0x32, -- '2' key
        VK_3 = 0x33, -- '3' key
        VK_4 = 0x34, -- '4' key
        VK_5 = 0x35, -- '5' key
        VK_6 = 0x36, -- '6' key
        VK_7 = 0x37, -- '7' key
        VK_8 = 0x38, -- '8' key
        VK_9 = 0x39, -- '9' key
        -- 0x3A–0x40 Undefined

        -- Letter Keys (A–Z)
        VK_A = 0x41, -- A key
        VK_B = 0x42, -- B key
        VK_C = 0x43, -- C key
        VK_D = 0x44, -- D key
        VK_E = 0x45, -- E key
        VK_F = 0x46, -- F key
        VK_G = 0x47, -- G key
        VK_H = 0x48, -- H key
        VK_I = 0x49, -- I key
        VK_J = 0x4A, -- J key
        VK_K = 0x4B, -- K key
        VK_L = 0x4C, -- L key
        VK_M = 0x4D, -- M key
        VK_N = 0x4E, -- N key
        VK_O = 0x4F, -- O key
        VK_P = 0x50, -- P key
        VK_Q = 0x51, -- Q key
        VK_R = 0x52, -- R key
        VK_S = 0x53, -- S key
        VK_T = 0x54, -- T key
        VK_U = 0x55, -- U key
        VK_V = 0x56, -- V key
        VK_W = 0x57, -- W key
        VK_X = 0x58, -- X key
        VK_Y = 0x59, -- Y key
        VK_Z = 0x5A, -- Z key

        -- Windows/Apps Keys
        VK_LWIN = 0x5B,  -- Left Windows key
        VK_RWIN = 0x5C,  -- Right Windows key
        VK_APPS = 0x5D,  -- Applications key
        -- 0x5E Reserved
        VK_SLEEP = 0x5F, -- Computer Sleep key

        -- Numeric Keypad
        VK_NUMPAD0 = 0x60,   -- Numpad 0
        VK_NUMPAD1 = 0x61,   -- Numpad 1
        VK_NUMPAD2 = 0x62,   -- Numpad 2
        VK_NUMPAD3 = 0x63,   -- Numpad 3
        VK_NUMPAD4 = 0x64,   -- Numpad 4
        VK_NUMPAD5 = 0x65,   -- Numpad 5
        VK_NUMPAD6 = 0x66,   -- Numpad 6
        VK_NUMPAD7 = 0x67,   -- Numpad 7
        VK_NUMPAD8 = 0x68,   -- Numpad 8
        VK_NUMPAD9 = 0x69,   -- Numpad 9
        VK_MULTIPLY = 0x6A,  -- Numpad *
        VK_ADD = 0x6B,       -- Numpad +
        VK_SEPARATOR = 0x6C, -- Separator key
        VK_SUBTRACT = 0x6D,  -- Numpad –
        VK_DECIMAL = 0x6E,   -- Numpad .
        VK_DIVIDE = 0x6F,    -- Numpad /

        -- Function Keys
        VK_F1 = 0x70,
        VK_F2 = 0x71,
        VK_F3 = 0x72,
        VK_F4 = 0x73,
        VK_F5 = 0x74,
        VK_F6 = 0x75,
        VK_F7 = 0x76,
        VK_F8 = 0x77,
        VK_F9 = 0x78,
        VK_F10 = 0x79,
        VK_F11 = 0x7A,
        VK_F12 = 0x7B,
        VK_F13 = 0x7C,
        VK_F14 = 0x7D,
        VK_F15 = 0x7E,
        VK_F16 = 0x7F,
        VK_F17 = 0x80,
        VK_F18 = 0x81,
        VK_F19 = 0x82,
        VK_F20 = 0x83,
        VK_F21 = 0x84,
        VK_F22 = 0x85,
        VK_F23 = 0x86,
        VK_F24 = 0x87,
        -- 0x88–0x8F Reserved

        -- Lock Keys & OEM
        VK_NUMLOCK = 0x90, -- Num Lock
        VK_SCROLL = 0x91,  -- Scroll Lock
        -- 0x92–0x96 OEM specific
        -- 0x97–0x9F Unassigned

        -- Extended Modifiers
        VK_LSHIFT = 0xA0,   -- Left Shift
        VK_RSHIFT = 0xA1,   -- Right Shift
        VK_LCONTROL = 0xA2, -- Left Ctrl
        VK_RCONTROL = 0xA3, -- Right Ctrl
        VK_LMENU = 0xA4,    -- Left Alt
        VK_RMENU = 0xA5,    -- Right Alt

        -- Multimedia & Browser Keys (extended range)
        VK_BROWSER_BACK = 0xA6,        -- Browser Back
        VK_BROWSER_FORWARD = 0xA7,     -- Browser Forward
        VK_BROWSER_REFRESH = 0xA8,     -- Browser Refresh
        VK_BROWSER_STOP = 0xA9,        -- Browser Stop
        VK_BROWSER_SEARCH = 0xAA,      -- Browser Search
        VK_BROWSER_FAVORITES = 0xAB,   -- Browser Favorites
        VK_BROWSER_HOME = 0xAC,        -- Browser Home
        VK_VOLUME_MUTE = 0xAD,         -- Volume Mute
        VK_VOLUME_DOWN = 0xAE,         -- Volume Down
        VK_VOLUME_UP = 0xAF,           -- Volume Up
        VK_MEDIA_NEXT_TRACK = 0xB0,    -- Media Next Track
        VK_MEDIA_PREV_TRACK = 0xB1,    -- Media Previous Track
        VK_MEDIA_STOP = 0xB2,          -- Media Stop
        VK_MEDIA_PLAY_PAUSE = 0xB3,    -- Media Play/Pause
        VK_LAUNCH_MAIL = 0xB4,         -- Launch Mail
        VK_LAUNCH_MEDIA_SELECT = 0xB5, -- Media Select
        VK_LAUNCH_APP1 = 0xB6,         -- Launch App1
        VK_LAUNCH_APP2 = 0xB7,         -- Launch App2
        -- 0xB8–0xB9 Reserved

        -- OEM Specific and Other
        VK_OEM_1 = 0xBA,      -- ';:' key
        VK_OEM_PLUS = 0xBB,   -- '+' key
        VK_OEM_COMMA = 0xBC,  -- ',' key
        VK_OEM_MINUS = 0xBD,  -- '-' key
        VK_OEM_PERIOD = 0xBE, -- '.' key
        VK_OEM_2 = 0xBF,      -- '/?' key
        VK_OEM_3 = 0xC0,      -- '`~' key
        -- 0xC1–0xD7 Reserved
        -- 0xD8–0xDA Unassigned
        VK_OEM_4 = 0xDB, -- '[{' key
        VK_OEM_5 = 0xDC, -- '\|' key
        VK_OEM_6 = 0xDD, -- ']}' key
        VK_OEM_7 = 0xDE, -- '\''/'"' key
        VK_OEM_8 = 0xDF, -- Miscellaneous
        -- 0xE0 Reserved
        -- 0xE1 OEM specific
        VK_OEM_102 = 0xE2,    -- Angle bracket or backslash (RT 102-key)
        VK_PROCESSKEY = 0xE5, -- IME Process key
        -- 0xE6 OEM specific
        VK_PACKET = 0xE7,     -- Unicode packet key
        -- 0xE8 Unassigned
        -- 0xE9–0xF5 OEM specific
        VK_ATTN = 0xF6,      -- Attn key
        VK_CRSEL = 0xF7,     -- CRSEL key
        VK_EXSEL = 0xF8,     -- EXSEL key
        VK_EREOF = 0xF9,     -- Erase EOF key
        VK_PLAY = 0xFA,      -- Play key
        VK_ZOOM = 0xFB,      -- Zoom key
        VK_NONAME = 0xFC,    -- Reserved
        VK_PA1 = 0xFD,       -- PA1 key
        VK_OEM_CLEAR = 0xFE, -- Clear key
    },

    ---The speed mode of the core.
    ---@enum CoreSpeedMode
    CoreSpeedMode = {
        -- Normal speed mode. The speed cap is affected by the FPS modifier.
        Normal = 0,

        -- Fast forward speed mode. The speed cap is not affected by the FPS modifier.
        FastForward = 1,

        -- Ultra fast forward speed mode. The speed cap is not affected by the FPS modifier.
        -- Achieves maximum performance by unconditionally skipping invalidation, RSP, and potentially other miscellaneous
        -- steps.
        -- May affect video or audio fidelity.
        UltraFastForward = 2,
    }
}

---The `lua_tostring` c function converts numbers to strings, so numbers are
---acceptable to pass into some functions that use that function.
---@alias tostringusable string|number

---@class KeyEventArgs
---@field keycode VKeycode? The deprecated Windows virtual keycode, if the event is a key event.
---@field keycode2 Keycode? The SDL keycode, if the event is a key event and the key has an SDL equivalent.
---@field ctrl boolean Whether the Ctrl key is held down.
---@field alt boolean Whether the Alt key is held down.
---@field shift boolean Whether the Shift key is held down.
---@field meta boolean Whether the Meta key is held down.
---@field pressed boolean? Whether the key was pressed or released, if the event is a key event.
---@field text string? The typed text as a UTF-8 string.
---@field repeat boolean Whether the event is a repeat event (i.e. the key is being held down and this event is firing multiple times).

---@alias MouseButton 0|1|2

---@class MouseEventArgs
---@field x integer The x-coordinate of the mouse relative to the main window.
---@field y integer The y-coordinate of the mouse relative to the main window.
---@field ctrl boolean Whether the Ctrl key is held down.
---@field alt boolean Whether the Alt key is held down.
---@field shift boolean Whether the Shift key is held down.
---@field meta boolean Whether the Meta key is held down.
---@field x_wheel integer? The horizontal scroll delta. If `nil`, the event is not related to horizontal scrolling. A positive value means scroll right, negative means scroll left. The magnitude is not specified.
---@field y_wheel integer? The vertical scroll delta. If `nil`, the event is not related to vertical scrolling. A positive value means scroll down, negative means scroll up. The magnitude is not specified.
---@field button MouseButton? The mouse button that was pressed or released. If `nil`, the event is not related to a mouse button.
---@field pressed boolean? Whether the mouse button was pressed or released. Only present if `button ~= nil`.
---@field double_click boolean? Whether the event is a double-click event. Only present if `button ~= nil`.
---@field triple_click boolean? Whether the event is a triple-click event. Only present if `button ~= nil`.

---@class CPUState
---@field opcode integer
---@field address integer

-- Global Functions
--#region

---Prints a value to the lua console.
---
---The data is formatted using the [inspect.lua library](https://github.com/kikito/inspect.lua).
---@param data any The data to print to the console.
---@return nil
function print(data) end

---Converts a value to a string using the [inspect.lua library](https://github.com/kikito/inspect.lua).
---@param value any
---@return string
function tostringex(value) end

---Stops script execution.
---@return nil
function stop() end

---Queues up the Mupen64 process to be stopped.
---
---**Script execution may continue after this function is called; make sure this behaviour is handled correctly.**
---@param code?  boolean|integer
---@param close? boolean
function os.exit(code, close) end

--#endregion


-- emu functions
--#region

---@alias MupenHint
---| "restart_with_emu" -- Whether the script is closed when emulation stops, and automatically restarted when emulation restarts. Defaults to `1`. Can be `0` or `1`.

---Gets the value of a hint.
---@param hint MupenHint
---@return string
function emu.get_hint(hint) end

---Sets a hint.
---@param hint MupenHint
---@param value string|number
function emu.set_hint(hint, value) end

---Gets the value of a user preference.
---@param pref "theme"
---@return "light"|"dark"
function emu.get_pref(pref) end

---Gets the value of a user preference.
---@param pref "accent_color"
---@return PainterColorTable
function emu.get_pref(pref) end

---Gets the value of a user preference.
---@param pref "lang"
---@return "en_US"|string
function emu.get_pref(pref) end

---Gets the value of a user preference.
---@param pref "reduced_motion"
---@return boolean
function emu.get_pref(pref) end

---Gets the value of a user preference.
---@param pref "high_contrast"
---@return boolean
function emu.get_pref(pref) end

---Gets the value of a user preference.
---@param pref "caret_blink_time"
---@return integer|false
function emu.get_pref(pref) end

---Displays the text `message` in the console, followed by a newline. Similar to `print`, but only accepts strings or numbers.
---@deprecated Use `print` instead.
---@param message tostringusable The string to print to the console.
---@return nil
function emu.console(message) end

---Displays the text `message` in the status bar on the bottom while replacing any other text.
---The message will only display until the next frame.
---@param message tostringusable The string to display on the status bar.
---@return nil
function emu.statusbar(message) end

---Calls the function `f` every VI frame.
---For example, in Super Mario 64, the function will be called twice when you advance by one frame, whereas it will be called once in Ocarina of Time.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called every VI frame.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atvi(f, unregister) end

---Similar to `emu.atvi`, but for `wgui` drawing commands.
---Only drawing functions from the `wgui` namespace work here; painter commands do not.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called after every VI frame.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atupdatescreen(f, unregister) end

---@alias WindowAnchor "left"|"right"|"top"|"bottom"|"left_full"|"right_full"|"top_full"|"bottom_full"

---@class WindowSize
---@field x integer Client width.
---@field y integer Client height.

---@class WindowOptions
---@field id string Unique identifier for the window.
---@field size WindowSize The window size.
---@field anchor? WindowAnchor Anchor position relative to the main window. `_full` also matches the main window's outer height (left/right) or width (top/bottom). Has no effect on Wayland, where the compositor places new windows.
---@field minimizable? boolean Whether the window can be minimized. Defaults to true.
---@field maximizable? boolean Whether the window can be maximized. Defaults to false.
---@field closable? boolean Whether the user can close the window. Defaults to true.

---@class Window
local Window = {}

---Creates a script-owned window.
---Windows are closed when the script stops.
---@param options WindowOptions
---@return Window
function emu.create_window(options) end

---Returns this script's window object for the emulator's main window.
---@return Window
function emu.main_window() end

---Resizes this window's client area. Dimensions are clamped to 1–32767 pixels.
---@param x integer Client width.
---@param y integer Client height.
---@return nil
function Window:resize(x, y) end

---Returns this window's client dimensions in pixels.
---@return {x: integer, y: integer}
function Window:size() end

---Returns the current mouse position in pixels relative to this window's client area.
---@return {x: integer, y: integer}
function Window:mouse_position() end

---Calls `f` when this window is painted. Use [painter.current](lua://painter.current) to get the painter for the callback's scope.
---The painter is only valid for the duration of the callback.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when the window is painted.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function Window:atpaint(f, unregister) end

---Calls `f` when this window closes.
---@param f fun(): nil The function to be called when the window closes.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function Window:closed(f, unregister) end

---Calls the function `f` every input frame.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(controller: integer): nil The function to be called every input frame. `controller` is the controller index (0-based!).
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atinput(f, unregister) end

---Calls the function `f` when the script is stopped.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when the script is stopped.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atstop(f, unregister) end

---Defines a handler function that is called when a window receives a message.
---The only message that can be received is WM_MOUSEWHEEL for compatibility.
---All other functionality as been deprecated.
---The message data is given to the function in 4 parameters.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(a: integer, b: integer, c: integer, d: integer): nil The function to be called when a window message is received. a: wnd, b: msg, c: wParam, d: lParam.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atwindowmessage(f, unregister) end

---Calls the function `f` constantly, even when the emulator is paused.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called constantly.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atinterval(f, unregister) end

---Calls the function `f` when a movie is played.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when a movie is played.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atplaymovie(f, unregister) end

---Calls the function `f` when a movie is stopped.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when a movie is stopped.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atstopmovie(f, unregister) end

---Calls the function `f` when a savestate is loaded.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when a savestate is loaded.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atloadstate(f, unregister) end

---Calls the function `f` when a savestate is saved.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when a savestate is saved.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atsavestate(f, unregister) end

---Calls the function `f` when the emulator is reset.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when the emulator is reset.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atreset(f, unregister) end

---Calls the function `f` when seek is completed.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called when the seek is completed.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atseekcompleted(f, unregister) end

---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(): nil The function to be called.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function emu.atwarpmodifystatuschanged(f, unregister) end

---Calls the function `f` when this window receives a keyboard event.
---On the main window, keyboard presses that trigger hotkeys take priority over this event.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(args: KeyEventArgs): nil The function to be called when a keyboard event happens.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function Window:atkey(f, unregister) end

---Calls the function `f` when this window receives a mouse event. Coordinates are relative to its client area.
---If `unregister` is set to true, the function `f` will no longer be called when this event occurs, but it will error if you never registered the function.
---@param f fun(args: MouseEventArgs): nil The function to be called when a mouse event happens.
---@param unregister boolean? If true, then unregister the function `f`.
---@return nil
function Window:atmouse(f, unregister) end

---Returns the number of VIs since the last movie was played.
---This should match the statusbar.
---If no movie has been played, it returns the number of VIs since the emulator was started, not reset.
---@nodiscard
---@return integer framecount The number of VIs since the last movie was played.
function emu.framecount() end

---Returns the number of input frames since the last movie was played.
---This should match the statusbar.
---If no movie is playing, it will return the last value when a movie was playing.
---If no movie has been played yet, it will return `-1`.
---@nodiscard
---@return integer samplecount The number of input frames since the last movie was played.
function emu.samplecount() end

---Returns the number of input frames that have happened since the emulator was
---started. It does not reset when a movie is started. Alias for `joypad.count`.
---@nodiscard
---@return integer inputcount The number of input frames that have happened since the emulator was started.
function emu.inputcount() end

---Returns the current mupen version.
---If `type` is 0, it will return the full version name (Mupen 64 0.0.0).
---If `type` is 1, it will return only the version number (0.0.0).
---@nodiscard
---@param type 0|1 Whether to get the full version (`0`) or the short version (`1`).
---@return string version The Mupen version.
function emu.getversion(type) end

---Pauses or unpauses the emulator. Note that the pause parameter is inverted for compatibility reasons.
---@param pause boolean False pauses the emulator and true resumes it.
---@return nil
function emu.pause(pause) end

---Returns `true` if the emulator is paused and `false` if it is not.
---@nodiscard
---@return boolean emu_paused `true` if the emulator is paused and `false` if it is not.
function emu.getpause() end

---Returns the current speed limit (not the current speed) of the emulator.
---@nodiscard
---@return integer speed_limit The current speed limit of the emulator.
function emu.getspeed() end

---Gets the speed mode.
---@return CoreSpeedMode
function emu.get_speed_mode() end

---Sets the speed mode.
---@param mode CoreSpeedMode The speed mode to set.
function emu.set_speed_mode(mode) end

---Sets the speed limit of the emulator.
---@param speed_limit integer The new speed limit of the emulator.
---@return nil
function emu.speed(speed_limit) end

---Sets the speed of the emulator to 100% for `"normal"`, or to the maximum speed otherwise. Use [emu.speed](lua://emu.speed) instead.
---@deprecated Use emu.speed instead.
---@param mode "normal"|"maximum"
---@return nil
function emu.speedmode(mode) end

---@alias addresses
---|"rdram"
---|"rdram_register"
---|"MI_register"
---|"pi_register"
---|"sp_register"
---|"rsp_register"
---|"si_register"
---|"vi_register"
---|"ri_register"
---|"ai_register"
---|"dpc_register"
---|"dps_register"
---|"SP_DMEM"
---|"PIF_RAM"

---Gets the address of an internal mupen variable.
---For example, "rdram" is the same as mupen's ram start.
---@nodiscard
---@param address addresses
---@return integer
function emu.getaddress(address) end

---Takes a screenshot and saves it to the directory `dir`.
---@param dir string The directory to save the screenshot to.
---@return nil
function emu.screenshot(dir) end

---Played the sound file at `file_path`.
---@param file_path string
---@return nil
function emu.play_sound(file_path) end

---Returns `true` if the main mupen window is focused and false if it is not.
---@nodiscard
---@return boolean focused
function emu.ismainwindowinforeground() end

--#endregion


-- memory functions
--#region

---A representation of an 8 byte integer (quad word) as two 4 byte integers.
---@alias qword [integer, integer]

---Reinterprets the bits of a 4 byte integer `n` as a float and returns it.
---@nodiscard
---@param n integer
---@return number
function memory.inttofloat(n) end

---Reinterprets the bits of an 8 byte integer `n` as a double and returns it.
---@nodiscard
---@param n qword
---@return number
function memory.inttodouble(n) end

---Reinterprets the bits of a float `n` as a 4 byte integer and returns it.
---@nodiscard
---@param n number
---@return integer
function memory.floattoint(n) end

---Reinterprets the bits of a double `n` as an 8 byte integer and returns it.
---@nodiscard
---@param n number
---@return qword
function memory.doubletoint(n) end

---Takes in an 8 byte integer as a table of two 4 bytes integers and returns it as a lua number.
---@nodiscard
---@param n qword
---@return number
function memory.qwordtonumber(n) end

---Reads a signed byte from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return integer
function memory.readbytesigned(address) end

---Reads an unsigned byte from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return integer
function memory.readbyte(address) end

---Reads a signed word (2 bytes) from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return integer
function memory.readwordsigned(address) end

---Reads an unsigned word (2 bytes) from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return integer
function memory.readword(address) end

---Reads a signed dword (4 bytes) from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return integer
function memory.readdwordsigned(address) end

---Reads an unsigned dword (4 bytes) from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return integer
function memory.readdword(address) end

---Reads a qword from the emulator's raw memory layout, returning the most significant word first.
---Errors if the address is out of bounds.
---@deprecated Use `memory.readqword2` for N64 byte order.
---@nodiscard
---@param address integer
---@return qword
function memory.readqwordsigned(address) end

---Reads a qword from the emulator's raw memory layout, returning the most significant word first.
---Errors if the address is out of bounds.
---@deprecated Use `memory.readqword2` for N64 byte order.
---@nodiscard
---@param address integer
---@return qword
function memory.readqword(address) end

---Reads eight consecutive bytes in N64 byte order, returning the most significant word first.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return qword
function memory.readqword2(address) end

---Reads a float (4 bytes) from memory at `address` and returns it.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return number
function memory.readfloat(address) end

---Reads a double from the emulator's raw memory layout.
---Errors if the address is out of bounds.
---@deprecated Use `memory.readdouble2` for N64 byte order.
---@nodiscard
---@param address integer
---@return number
function memory.readdouble(address) end

---Reads a double (8 bytes) from memory at `address` in N64 byte order.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@return number
function memory.readdouble2(address) end

---Reads `size` bytes from memory at `address`.
---Negative sizes select signed integers. Sizes 8 and -8 return a qword from the raw memory layout.
---Errors if the address is out of bounds.
---@nodiscard
---@param address integer
---@param size 1|2|4|8|-1|-2|-4|-8
---@return integer|qword
function memory.readsize(address, size) end

---Writes an unsigned byte to memory at `address`.
---Errors if the address is out of bounds.
---@param address integer
---@param data integer
---@return nil
function memory.writebyte(address, data) end

---Writes an unsigned word (2 bytes) to memory at `address`.
---Errors if the address is out of bounds.
---@param address integer
---@param data integer
---@return nil
function memory.writeword(address, data) end

---Writes an unsigned dword (4 bytes) to memory at `address`.
---Errors if the address is out of bounds.
---@param address integer
---@param data integer
---@return nil
function memory.writedword(address, data) end

---Writes a qword to the emulator's raw memory layout, with the most significant word first in `data`.
---Errors if the address is out of bounds.
---@deprecated Use `memory.writeqword2` for N64 byte order.
---@param address integer
---@param data qword
---@return nil
function memory.writeqword(address, data) end

---Writes eight consecutive bytes in N64 byte order, with the most significant word first in `data`.
---Errors if the address is out of bounds.
---@param address integer
---@param data qword
---@return nil
function memory.writeqword2(address, data) end

---Writes a float to memory at `address`.
---Errors if the address is out of bounds.
---@param address integer
---@param data number
---@return nil
function memory.writefloat(address, data) end

---Writes a double to the emulator's raw memory layout.
---Errors if the address is out of bounds.
---@deprecated Use `memory.writedouble2` for N64 byte order.
---@param address integer
---@param data number
---@return nil
function memory.writedouble(address, data) end

---Writes a double to memory at `address` in N64 byte order.
---Errors if the address is out of bounds.
---@param address integer
---@param data number
---@return nil
function memory.writedouble2(address, data) end

---Writes `size` bytes to memory at `address`.
---Sizes 8 and -8 take a qword and write to the raw memory layout.
---Errors if the address is out of bounds.
---@param address integer
---@param size 1|2|4|8|-1|-2|-4|-8
---@param data integer|qword
---@return nil
function memory.writesize(address, size, data) end

---Queues up a recompilation of the block at the specified address.
---@param addr integer
function memory.recompile(addr) end

---Queues up a recompilation of all blocks.
function memory.recompilenextall() end

--#endregion


-- debugger functions
--#region

---@alias BreakpointId integer

---@alias BreakpointCallback fun(state: CPUState): nil

---Places a breakpoint at the specified address.
---The emulated processor won't pause when it reaches this address.
---This function can only be called outside a breakpoint callback.
---@param address integer The address to place the breakpoint at.
---@param callback BreakpointCallback The callback function to call when the breakpoint is hit.
---@return BreakpointId
function debugger.add_breakpoint(address, callback) end

---Removes a breakpoint.
---@param id BreakpointId The ID of the breakpoint to remove.
function debugger.remove_breakpoint(id) end

---Disassembles an instruction based on a CPU state.
---@param state CPUState The CPU state to disassemble an instruction from.
---@return string The disassembled instruction.
function debugger.disassemble(state) end

--#endregion


-- wgui functions
--#region

---colors can be any of these or "#RGB", "#RGBA", "#RRGGBB", or "#RRGGBBA"
---@alias color
---| string
---| "white"
---| "black"
---| "clear"
---| "gray"
---| "red"
---| "orange"
---| "yellow"
---| "chartreuse"
---| "green"
---| "teal"
---| "cyan"
---| "blue"
---| "purple"

---@alias getrect {l: integer, t: integer, r: integer, b: integer}|{l: integer, t: integer, w: integer, h: integer}

---Sets the current GDI brush color to `color`.
---@param color color
function wgui.setbrush(color) end

---GDI: Sets the current GDI pen color to `color`.
---@param color color
---@param width number?
function wgui.setpen(color, width) end

---GDI: Sets the current GDI text color to `color`.
---@param color color
function wgui.setcolor(color) end

---GDI: Sets the current GDI background color to `color`.
---@param color color
function wgui.setbk(color) end

---GDI: Sets the font, font size, and font style.
---@param size integer? The size of the font. Defaults to 0 if not given
---@param font string? The name of the font from the operating system. Dafaults to "MS Gothic" if not given.
---@param style string? Each character in this string sets one style of the font, applied in chronological order. `b` sets bold, `i` sets italics, `u` sets underline, `s` sets strikethrough, and `a` sets antialiased. Defaults to "" if not given.
function wgui.setfont(size, font, style) end

---GDI: Displays text in one line with the current GDI background color and GDI text color.
---Use [`wgui.drawtext`](lua://wgui.drawtext) instead.
---@deprecated Use `wgui.drawtext` instead.
---@param x integer
---@param y integer
---@param text string
function wgui.text(x, y, text) end

---GDI: Draws text in the specified rectangle and with the specified format.
---@param text string The text to be drawn.
---@param rect getrect The rectangle in which to draw the text.
---@param format string? The format of the text. Applied in order stated. "l" aligns the text to the left (applied by default). "r" aligns the text to the right. "t" aligns text to the right (applied by default). "b" aligns text to the bottom. "c" horizontally aligns text. "v" vertically aligns the text. "e" adds ellipses if a line cannof fit all text. "s" forces text to be displayed on a single line.
function wgui.drawtext(text, rect, format) end

---Uses an alternate function for drawing text.
---Use [`wgui.drawtext`](lua://wgui.drawtext) instead.
---@deprecated Use `wgui.drawtext` unless you have a good reason.
---@param text string
---@param format integer
---@param left integer
---@param top integer
---@param right integer
---@param bottom integer
function wgui.drawtextalt(text, format, left, top, right, bottom) end

---Gets the width and height of the given text.
---@param text string
---@return {width: integer, height: integer}
function wgui.gettextextent(text) end

---GDI: Draws a rectangle at the specified coordinates with the current GDI background color and a border of the GDI pen color.
---Only use this function if you need rounded corners.
---Otherwise, use [`wgui.fillrecta`](lua://wgui.fillrecta).
---@param left integer
---@param top integer
---@param right integer
---@param bottom integer
---@param rounded_width integer? The width of the ellipse used to draw the rounded corners.
---@param rounded_height integer? The height of the ellipse used to draw the rounded corners.
function wgui.rect(left, top, right, bottom, rounded_width, rounded_height) end

---Draws a rectangle at the specified coordinates with the specified color.
---Use [`wgui.fillrecta`](lua://wgui.fillrecta) instead.
---@deprecated Use `wgui.fillrecta`.
---@param left integer
---@param top integer
---@param right integer
---@param bottom integer
---@param red integer
---@param green integer
---@param blue integer
function wgui.fillrect(left, top, right, bottom, red, green, blue) end

---GDIPlus: Draws a rectangle at the specified coordinates, size and color.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param color color|string Color names are currently broken
function wgui.fillrecta(x, y, w, h, color) end

---GDIPlus: Draws an ellipse at the specified coordinates, size, and color.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param color color|string Color names are currently broken
function wgui.fillellipsea(x, y, w, h, color) end

---Draws a filled in polygon using the points in `points`
---@param points [integer, integer][] Ex: `{{x1, y1}, {x2, y2}, {x3, y3}}`
---@param color color|string Color names are currently broken
function wgui.fillpolygona(points, color) end

---Loads an image file from `path` and returns the identifier of that image
---@param path string
---@return integer
function wgui.loadimage(path) end

---Deletes one or all images.
---@param idx integer The identifier of the image to clear. If it is 0, deletes all images.
function wgui.deleteimage(idx) end

---Saves an image to the specified path.
---@param idx integer The identifier of the image to save.
---@param path string The path to save the image to. The file extension determines the file format.
function wgui.saveimage(idx, path) end

---Draws the image at index `idx` at the specified coordinates.
---@param idx integer
---@param x integer
---@param y integer
function wgui.drawimage(idx, x, y) end

---Draws the image at index `idx` at the specified coordinates and scale.
---@param idx integer
---@param x integer
---@param y integer
---@param s number
function wgui.drawimage(idx, x, y, s) end

---Draws the image at index `idx` at the specified coordinates and size.
---@param idx integer
---@param x integer
---@param y integer
---@param w integer
---@param h integer
function wgui.drawimage(idx, x, y, w, h) end

---Draws the image at index `idx` at the specified coordinates, size, and rotation, using a part of the source image given by the `src` parameters.
---@param idx integer
---@param x integer
---@param y integer
---@param w integer
---@param h integer
---@param srcx integer
---@param srcy integer
---@param srcw integer
---@param srch integer
---@param rotate number
function wgui.drawimage(idx, x, y, w, h, srcx, srcy, srcw, srch, rotate) end

---Captures the current screen and saves it as an image.
---@return integer id The identifier of the saved image.
function wgui.loadscreen() end

---Re-initializes loadscreen.
function wgui.loadscreenreset() end

---Returns the width and height of the image at `idx`.
---@param idx integer
---@return {width: integer, height: integer}
function wgui.getimageinfo(idx) end

---Draws an ellipse at the specified coordinates and size.
---Uses the GDI brush color for the background and a border of the GDI pen color.
---@param left integer
---@param top integer
---@param right integer
---@param bottom integer
function wgui.ellipse(left, top, right, bottom) end

---Draws a polygon with the given points.
---Uses the GDI brush color for the background and a border of the GDI pen color.
---@param points integer[][]
function wgui.polygon(points) end

---Draws a line from `(x1, y1)` to `(x2, y2)`.
---@param x1 integer
---@param y1 integer
---@param x2 integer
---@param y2 integer
function wgui.line(x1, y1, x2, y2) end

---Sets a rectangle bounding box such that you cannot draw outside of it.
---@param x integer
---@param y integer
---@param w integer
---@param h integer
function wgui.setclip(x, y, w, h) end

---Resets the clip
function wgui.resetclip() end

--#endregion


-- painter functions
--#region

---All painter coordinates and sizes are expressed in device-independent pixels.
---Painter does not impose the old `MAX_LAYOUT_SIZE` input cap or silently clamp numeric drawing values. Floating-point inputs are passed to Direct2D/DirectWrite as floats; native APIs may reject extreme, non-finite, or unsupported values, or produce renderer-defined output. Type and API-specific checks still apply.
---@class PainterRect
---@field x number The x-coordinate of the top-left corner.
---@field y number The y-coordinate of the top-left corner.
---@field w number The rectangle width. If negative, the rectangle's left edge moves left by `abs(w)` and `w` becomes `abs(w)`.
---@field h number The rectangle height. If negative, the rectangle's top edge moves up by `abs(h)` and `h` becomes `abs(h)`.

---An RGBA color table.
---@class PainterColorTable
---@field r number The red component, normally in [0, 1].
---@field g number The green component, normally in [0, 1].
---@field b number The blue component, normally in [0, 1].
---@field a number? The alpha component, normally in [0, 1]. Defaults to 1.

---A color, either an RGBA table or a hex string `"#RRGGBBAA"` or `"#RRGGBB"`.
---@alias PainterColor
---| PainterColorTable
---| string

---@class PainterGradientStop
---@field offset number Position in range `[0, 1]`.
---@field color PainterColor

---A linear gradient.
---@class PainterLinearGradient
---@field type "linear_gradient"
---@field x0 number Start x coordinate.
---@field y0 number Start y coordinate.
---@field x1 number End x coordinate.
---@field y1 number End y coordinate.
---@field stops PainterGradientStop[] At least two stops in range `[0, 1]`. Coincident endpoints are separated by 1 pixel. Sorted by offset.

---A centered elliptical radial gradient.
---@class PainterRadialGradient
---@field type "radial_gradient"
---@field center_x number Center x coordinate.
---@field center_y number Center y coordinate.
---@field radius_x number Horizontal radius.
---@field radius_y number Vertical radius.
---@field stops PainterGradientStop[] At least two stops in range `[0, 1]`. Sorted by offset.

---@alias PainterPaint PainterColor|PainterLinearGradient|PainterRadialGradient

---A flat list of coordinates in the form `{ x1, y1, x2, y2, ... }`.
---A flat representation avoids allocating a table for every point and must contain at least two points.
---@alias PainterPoints number[]

---@alias PainterLineCap "butt"|"round"|"square"
---@alias PainterLineJoin "miter"|"round"|"bevel"

---@class PainterStrokeStyle
---@field width number? The stroke width. Defaults to 1.
---@field cap PainterLineCap? The shape of line endpoints. Defaults to `"butt"`.
---@field join PainterLineJoin? The shape of line joins. Defaults to `"miter"`.
---@field miter_limit number? The maximum miter length relative to the stroke width. Defaults to 4.
---@field dashes number[]? Alternating dash and gap lengths. An empty or absent list produces a solid stroke.
---@field dash_offset number? The offset into the dash pattern. Defaults to 0.

---@alias PainterFontSlant "normal"|"italic"|"oblique"

---@class PainterTextStyleParams
---@field family string|string[]? A font family or fallback list. Defaults to the platform UI font.
---@field size number? The font size. Defaults to 12.
---@field weight integer? A font weight from 1 through 1000. 400 is normal and 700 is bold. Defaults to 400.
---@field slant PainterFontSlant? Defaults to `"normal"`.
---@field underline boolean? Defaults to false.
---@field strikethrough boolean? Defaults to false.
---@field letter_spacing number? Extra spacing between characters. Defaults to 0.
---@field line_height number? Line height as a multiplier of the font size. If absent, the font's natural line height is used.
---@field antialiased boolean? Whether to render text with grayscale antialiasing. Defaults to true. ClearType is never used.
---@field fit boolean? Whether to uniformly scale the text down to fit its layout rectangle. Defaults to false.
---@field align_x PainterTextHorizontalAlign? Horizontal alignment. Defaults to "left".
---@field align_y PainterTextVerticalAlign? Vertical alignment. Defaults to "top".
---@field wrap PainterTextWrap? Wrapping mode. Defaults to "word".
---@field overflow PainterTextOverflow? Behavior when text does not fit. Defaults to "clip".
---@field clip boolean? Whether glyphs are clipped to the layout rectangle. Defaults to true.

---@alias PainterTextHorizontalAlign "left"|"center"|"right"|"justify"
---@alias PainterTextVerticalAlign "top"|"center"|"bottom"
---@alias PainterTextWrap "none"|"word"|"character"
---@alias PainterTextOverflow "visible"|"clip"|"ellipsis"


---@class PainterTextConstraints
---@field w number? Maximum layout width. If absent, width is unconstrained.
---@field h number? Maximum layout height. If absent, height is unconstrained.
---@field wrap PainterTextWrap? Wrapping mode. Defaults to `"word"` when `w` is present and `"none"` otherwise.
---@field max_lines integer? Maximum number of laid-out lines. Non-positive values disable this limit.

---@class PainterTextMetrics
---@field w number The width of the laid-out text, including trailing whitespace.
---@field h number The height of the laid-out text.
---@field line_count integer The number of laid-out lines.
---@field baseline number The first line's baseline measured from the top of the layout.
---@field truncated boolean Whether width, height, or `max_lines` truncated the text.

---@class PainterTextHitTestOptions
---@field w number? Layout width. If absent, width is unconstrained.
---@field h number? Layout height. If absent, height is unconstrained.
---@field wrap PainterTextWrap? Wrapping mode. Defaults to `"word"` when `w` is present and `"none"` otherwise.
---@field overflow PainterTextOverflow? Overflow behavior. Defaults to `"clip"`.
---@field clip boolean? Whether hit points outside the layout rectangle are reported as outside. Defaults to true.
---@field fit boolean? Whether to uniformly scale the text to fit the layout rectangle. Defaults to false.
---@field align_x PainterTextHorizontalAlign? Horizontal alignment. Defaults to `"left"`.
---@field align_y PainterTextVerticalAlign? Vertical alignment. Defaults to `"top"`.

---@class PainterTextHitTestResult
---@field index integer 1-based byte index into the original Lua UTF-8 string. The value after the final byte is the string length plus one.
---@field line integer One-based laid-out line number.
---@field inside boolean Whether the point is inside the text layout.

---@class PainterTextPositionResult
---@field x number X-coordinate of the insertion position relative to the layout.
---@field y number Y-coordinate of the insertion position relative to the layout.
---@field line integer One-based laid-out line number.

---@alias PainterSampling "nearest"|"linear"

---@class PainterImageOptions
---@field source PainterRect? The source rectangle in image pixels. Defaults to the whole image. Required when `center` is provided; keep it within the image bounds.
---@field center PainterRect? The center rectangle in image pixels for nine-sliced drawing. Keep it within `source`; the surrounding corners retain their original size and aspect ratio. If the destination cannot fit the corners, only this center is stretched over it.
---@field opacity number? Opacity, normally in [0, 1]. Defaults to 1.
---@field sampling PainterSampling? Sampling used when scaling. Defaults to `"linear"`.
---@field tint PainterColor? A color multiplied with the image pixels before blending.

---A decoded image which can also be used as a drawing target.
---Resources are garbage-collected, but `close` can be used for deterministic release.
---@class PainterImage
---@field w integer The natural width in pixels.
---@field h integer The natural height in pixels.
local PainterImage = {}

---Invokes `callback` immediately with a painter targeting this image.
---Drawing updates the image in place. The painter is only valid for the duration of the callback.
---@param callback fun(p: Painter): nil
function PainterImage:paint(callback) end

---Releases the image's native resources. Calling this more than once has no effect.
---Using the image afterward is an error.
function PainterImage:close() end

---Creates a transparent image which can be drawn into with [PainterImage:paint](lua://PainterImage.paint).
---@nodiscard
---@param width integer The image width in pixels. Must be greater than zero.
---@param height integer The image height in pixels. Must be greater than zero.
---@return PainterImage
function painter.new_image(width, height) end

---Loads and decodes an image from a file.
---@nodiscard
---@param path string
---@return PainterImage? image
---@return string? error_message
function painter.load_image(path) end

---Decodes an image from a binary Lua string.
---The encoded format is detected from the data.
---@nodiscard
---@param data string
---@return PainterImage? image
---@return string? error_message
function painter.decode_image(data) end

---Gets the painter for the currently active painter scope.
---This is valid in an [Window:atpaint](lua://Window.atpaint) or [PainterImage:paint](lua://PainterImage.paint) callback and errors outside one.
---@nodiscard
---@return Painter
function painter.current() end

---Gets the target frame rate for Lua painting.
---Returns `nil` when the renderer uses the monitor refresh rate.
---@return number? target_fps
function painter.get_target_fps() end

---Sets the target frame rate for Lua painting.
---@param target_fps number? The target FPS, or `nil` to use the monitor refresh rate. Non-finite or non-positive values are ignored.
function painter.set_target_fps(target_fps) end

---The short-lived drawing context returned by [painter.current](lua://painter.current).
---Methods must only be called while its painter scope is active.
---@class Painter
local Painter = {}

---@class PainterMatrix3x2
---@field m11 number Transform matrix component.
---@field m12 number Transform matrix component.
---@field m21 number Transform matrix component.
---@field m22 number Transform matrix component.
---@field m31 number X translation component.
---@field m32 number Y translation component.
local PainterMatrix3x2 = {}

---@return number X translation.
function PainterMatrix3x2:dx() end

---@return number Y translation.
function PainterMatrix3x2:dy() end

---@return number X-axis scale.
function PainterMatrix3x2:sx() end

---@return number Y-axis scale.
function PainterMatrix3x2:sy() end

---Returns the current transform.
---@nodiscard
---@return PainterMatrix3x2 transform
function Painter:get_transform() end

---Sets the current transform to `transform`.
---@param transform PainterMatrix3x2
function Painter:set_transform(transform) end

---Clears the entire drawing target to `color`, ignoring the current clip stack.
---When called from [PainterImage:paint](lua://PainterImage.paint), this clears the image rather than the screen.
---@param color PainterColor
function Painter:clear(color) end

---Begins a new drawing path, discarding any current path.
---A path is a sequence of subpaths built by the primitives below. Shape functions such as [Painter:rect](lua://Painter.rect) append subpaths as well.
function Painter:begin_path() end

---Starts a new subpath at `(x, y)`.
---@param x number
---@param y number
function Painter:move_to(x, y) end

---Adds a line from the current point to `(x, y)`, which becomes the current point.
---Starts a new subpath at `(x, y)` if there is no current point.
---@param x number
---@param y number
function Painter:line_to(x, y) end

---Adds a cubic Bézier curve from the current point to `(x, y)` with control points `(c1x, c1y)` and `(c2x, c2y)`. `(x, y)` becomes the current point.
---Starts at `(c1x, c1y)` if there is no current point.
---@param c1x number
---@param c1y number
---@param c2x number
---@param c2y number
---@param x number
---@param y number
function Painter:cubic_to(c1x, c1y, c2x, c2y, x, y) end

---Adds a quadratic Bézier curve from the current point to `(x, y)` with control point `(cx, cy)`. `(x, y)` becomes the current point.
---Starts at `(cx, cy)` if there is no current point.
---@param cx number
---@param cy number
---@param x number
---@param y number
function Painter:quadratic_to(cx, cy, x, y) end

---Adds a circular arc centered at `(x, y)` from `start_angle` to `end_angle` radians. The arc end point becomes the current point.
---Angles start at the positive x axis and increase toward the positive y axis, which is clockwise on screen.
---Adds a line from the current point to the arc start if there is one, otherwise starts a new subpath.
---With `ccw` the arc sweeps counterclockwise. A zero sweep adds nothing and a full turn adds a full circle.
---@param x number
---@param y number
---@param radius number
---@param start_angle number
---@param end_angle number
---@param ccw boolean? Defaults to false.
function Painter:arc(x, y, radius, start_angle, end_angle, ccw) end

---Closes the current subpath with a line back to its start point, which becomes the current point.
---Does nothing if the subpath is empty or already closed. This closes the subpath only. Later primitives start a new subpath.
function Painter:close_path() end

---Returns the current global drawing alpha. Defaults to 1.
---@nodiscard
---@return number alpha
function Painter:get_alpha() end

---Sets the global drawing alpha, which multiplies the alpha of subsequent drawing operations.
---@param alpha number The global alpha. Finite values are clamped to [0, 1]; non-finite values are treated as 1.
function Painter:set_alpha(alpha) end

---Saves the current transform, alpha, and clip state.
function Painter:save() end

---Restores the last saved transform, alpha, and clip state.
function Painter:restore() end

---Merges `rect` with the current clip.
---Can be undone with [Painter:restore](lua://Painter.restore).
---@param rect PainterRect
function Painter:clip(rect) end

---Translates the current transform by `x` and `y`.
---Can be undone with [Painter:restore](lua://Painter.restore).
---@param x number
---@param y number
function Painter:translate(x, y) end

---Rotates the current transform by `angle` radians.
---Can be undone with [Painter:restore](lua://Painter.restore).
---@param angle number
function Painter:rotate(angle) end

---Scales the current transform by `x` and `y`.
---Can be undone with [Painter:restore](lua://Painter.restore).
---@param x number
---@param y number
function Painter:scale(x, y) end

---Strokes the current path.
---The path is not consumed and can be stroked or filled again until [Painter:begin_path](lua://Painter.begin_path) replaces it.
---@param paint PainterPaint
---@param style PainterStrokeStyle?
function Painter:stroke(paint, style) end

---Fills the current path.
---The path is not consumed and can be stroked or filled again until [Painter:begin_path](lua://Painter.begin_path) replaces it.
---@param paint PainterPaint
function Painter:fill(paint) end

---Adds text to the current path.
---@param text string
---@param rect PainterRect
---@param style PainterTextStyleParams
function Painter:text(text, rect, style) end

---Adds a rectangle to the current path.
---@param rect PainterRect
function Painter:rect(rect) end

---Adds a rounded rectangle to the current path.
---@param rect PainterRect
---@param radius number The corner radius. It is passed through to the path geometry.
function Painter:round_rect(rect, radius) end

---Adds a circle to the current path.
---@param rect PainterRect
function Painter:circle(rect) end

---Adds a line to the current path.
---@param x1 number
---@param y1 number
---@param x2 number
---@param y2 number
function Painter:line(x1, y1, x2, y2) end

---Adds connected line segments that don't close a shape to the current path.
---@param points PainterPoints
function Painter:polyline(points) end

---Adds a closed polygon using the non-zero winding rule to the current path.
---@param points PainterPoints
function Painter:polygon(points) end

---Draws an image into `destination`.
---When `options.center` is provided, the image is drawn in nine slices.
---When drawing in nine slices, corners retain their original size even under scale transforms and slice boundaries are snapped to pixels.
---@param image PainterImage
---@param destination PainterRect
---@param options PainterImageOptions?
function Painter:image(image, destination, options) end

---Measures text using the same shaping and wrapping rules as [Painter:text](lua://Painter.text).
---@nodiscard
---@param text string
---@param style PainterTextStyleParams
---@param constraints PainterTextConstraints?
---@return PainterTextMetrics
function painter.measure_text(text, style, constraints) end

---Hittests text at a point.
---@nodiscard
---@param text string
---@param x number
---@param y number
---@param style PainterTextStyleParams
---@param options PainterTextHitTestOptions?
---@return PainterTextHitTestResult
function painter.hittest_text_position(text, x, y, style, options) end

---Returns the layout coordinate for a byte insertion index in a UTF-8 Lua string.
---@nodiscard
---@param text string
---@param index integer 1-based byte index into `text` at a UTF-8 codepoint boundary. The value after the final byte is valid.
---@param style PainterTextStyleParams
---@param options PainterTextHitTestOptions?
---@return PainterTextPositionResult
function painter.hittest_text_index(text, index, style, options) end

---Compatibility alias with the historical misspelling.
function painter.hitest_text_index(text, index, style, options) end

--#endregion


-- input functions
--#region


---@alias Keys {
---leftclick: boolean?,
---rightclick: boolean?,
---middleclick: boolean?,
---backspace: boolean?,
---tab: boolean?,
---enter: boolean?,
---shift: boolean?,
---control: boolean?,
---alt: boolean?,
---pause: boolean?,
---capslock: boolean?,
---escape: boolean?,
---space: boolean?,
---pageup: boolean?,
---pagedown: boolean?,
---end: boolean?,
---home: boolean?,
---left: boolean?,
---up: boolean?,
---right: boolean?,
---down: boolean?,
---insert: boolean?,
---delete: boolean?,
---["0"]: boolean?,
---["1"]: boolean?,
---["2"]: boolean?,
---["3"]: boolean?,
---["4"]: boolean?,
---["5"]: boolean?,
---["6"]: boolean?,
---["7"]: boolean?,
---["8"]: boolean?,
---["9"]: boolean?,
---A: boolean?,
---B: boolean?,
---C: boolean?,
---D: boolean?,
---E: boolean?,
---F: boolean?,
---G: boolean?,
---H: boolean?,
---I: boolean?,
---J: boolean?,
---K: boolean?,
---L: boolean?,
---M: boolean?,
---N: boolean?,
---O: boolean?,
---P: boolean?,
---Q: boolean?,
---R: boolean?,
---S: boolean?,
---T: boolean?,
---U: boolean?,
---V: boolean?,
---W: boolean?,
---X: boolean?,
---Y: boolean?,
---Z: boolean?,
---numpad0: boolean?,
---numpad1: boolean?,
---numpad2: boolean?,
---numpad3: boolean?,
---numpad4: boolean?,
---numpad5: boolean?,
---numpad6: boolean?,
---numpad7: boolean?,
---numpad8: boolean?,
---numpad9: boolean?,
---numpad*: boolean?,
---["numpad+"]: boolean?,
---numpad-: boolean?,
---numpad.: boolean?,
---["numpad/"]: boolean?,
---F1: boolean?,
---F2: boolean?,
---F3: boolean?,
---F4: boolean?,
---F5: boolean?,
---F6: boolean?,
---F7: boolean?,
---F8: boolean?,
---F9: boolean?,
---F10: boolean?,
---F11: boolean?,
---F12: boolean?,
---F13: boolean?,
---F14: boolean?,
---F15: boolean?,
---F16: boolean?,
---F17: boolean?,
---F18: boolean?,
---F19: boolean?,
---F20: boolean?,
---F21: boolean?,
---F22: boolean?,
---F23: boolean?,
---F24: boolean?,
---numlock: boolean?,
---scrolllock: boolean?,
---semicolon: boolean?,
---plus: boolean?,
---comma: boolean?,
---minus: boolean?,
---period: boolean?,
---slash: boolean?,
---tilde: boolean?,
---leftbracket: boolean?,
---backslash: boolean?,
---rightbracket: boolean?,
---quote: boolean?,
---xmouse: integer,
---ymouse: integer,
---ywmouse: integer,
---}

---Returns the state of all keyboard keys and the mouse position in a table.
---Ex: `input.get() -> {xmouse=297, ymouse=120, A=true, B=true}`.
---@nodiscard
---@return Keys
function input.get() end

---Returns the differences between `t1` and `t2`.
---For example, if `t1` is the inputs for this frame, and `t2` is the inputs for last frame, it would return which buttons were pressed this frame, not which buttons are active.
---@nodiscard
---@param t1 table
---@param t2 table
---@return table
function input.diff(t1, t2) end

---Opens a dialog in which the user can input text.
---If the dialog is cancelled, `nil` is returned.
---@nodiscard
---@param title string? The title of the text box. Defaults to `"input:"`.
---@param placeholder string? The text box is filled with this string when it opens. Defaults to `""`.
---@return string|nil
function input.prompt(title, placeholder) end

---Gets the name of a key.
---@deprecated This function shouldn't be used.
---@nodiscard
---@param key VKeycode
---@return string
function input.get_key_name_text(key) end

--#endregion


-- joypad functions
--#region

---@class JoypadInputs
---@field right boolean
---@field left boolean
---@field down boolean
---@field up boolean
---@field start boolean
---@field Z boolean
---@field B boolean
---@field A boolean
---@field Cright boolean
---@field Cleft boolean
---@field Cdown boolean
---@field Cup boolean
---@field R boolean
---@field L boolean
---@field X integer The joystick X value with range [-128, 127].
---@field Y integer The joystick Y value with range [-128, 127].


---Gets the currently pressed game buttons and stick direction for a given port.
---If `port` is nil, the data for port 1 will be returned.
---Note that the `y` coordinate of the stick is the opposite of what is shown on TAS Input.
---@nodiscard
---@param port? 1|2|3|4
---@return JoypadInputs
function joypad.get(port) end

---Sets the input state for port 0 to `inputs`.
---If you do not specify one or more inputs, they will be set to `false` for buttons or `0` for stick coordinates.
---@param inputs JoypadInputs
function joypad.set(inputs) end

---Sets the input state for a given port to `inputs`.
---If you do not specify one or more inputs, they will be set to `false` for buttons or `0` for stick coordinates.
---@param port 1|2|3|4
---@param inputs JoypadInputs
---@return nil
function joypad.set(port, inputs) end

---Returns the number of input frames that have happened since the emulator was
---started. It does not reset when a movie is started. Alias for
---`emu.inputcount`.
---@nodiscard
---@return integer inputcount The number of input frames that have happened since the emulator was started.
function joypad.count() end

--#endregion


-- movie functions
--#region

---Plays a movie.
---This function sets `Read Only` to true.
---@param path string
---@return Result # The operation result.
function movie.play(path) end

---Stops the currently playing movie.
---@return nil
function movie.stop() end

---Returns the filename of the currently playing movie.
---It will error if no movie is playing.
---@nodiscard
---@return string
function movie.get_filename() end

---Returns true if the currently playing movie is read only.
---@nodiscard
---@return boolean
function movie.get_readonly() end

---Set's the currently movie's readonly state to `readonly`.
---@param readonly boolean
function movie.set_readonly(readonly) end

---Begins seeking.
---The seek operation might end before the target frame is reached, so make sure to check the current frame via `movie.get_seek_completion()`.
---@param str string
---@param pause_at_end boolean
---@return integer
function movie.begin_seek(str, pause_at_end) end

---Stops seeking.
function movie.stop_seek() end

---Returns whether the emulator is currently seeking.
---@return boolean
function movie.is_seeking() end

---Gets info about the current seek.
---@return [integer, integer]
function movie.get_seek_completion() end

---Begins a warp modification operation. A "warp modification operation" is the changing of sample data which is
---temporally behind the current sample.
---The VCR engine will find the last common sample between the current input buffer and the provided one.
---Then, the closest savestate prior to that sample will be loaded and recording will be resumed with the
---modified inputs up to the sample the function was called at.
---This operation is long-running and status is reported via the WarpModifyStatusChanged message.
---A successful warp modify operation can be detected by the status changing from warping to none with no errors
---inbetween.
---If the provided buffer is identical to the current input buffer (in both content and size), the operation
---will succeed with no seek.
---If the provided buffer is larger than the current input buffer and the first differing input is after the
---current sample, the operation will succeed with no seek. The input buffer will be overwritten with the
---provided buffer and when the modified frames are reached in the future, they will be "applied" like in
---playback mode.
---If the provided buffer is smaller than the current input buffer, the VCR engine will seek to the last frame
---and otherwise perform the warp modification as normal.
---An empty input buffer will cause the operation to fail.
---@param inputs JoypadInputs[] The new input buffer to use for the warp modification. Note that the X/Y joystick values are mismatched: X is Y and Y is X. This behavior is kept for backwards compatibility.
---@return Result # The operation result.
function movie.begin_warp_modify(inputs) end

--#endregion


-- savestate functions
--#region

---A byte buffer encoded as a string.
---@alias ByteBuffer string

---Represents a callback function for a savestate operation.
---@alias SavestateCallback fun(result: Result, data: ByteBuffer): nil

---Represents a savestate job.
---@alias SavestateJob "save" | "load"

---Executes a savestate operation to a path.
---@param path string The savestate's path.
---@param job SavestateJob The job to set.
---@param callback SavestateCallback The callback to call when the operation is complete.
---@param ignore_warnings boolean | nil Whether warnings, such as those about ROM compatibility, shouldn't be shown. Defaults to `false`.
function savestate.do_file(path, job, callback, ignore_warnings) end

---Executes a savestate operation to a slot.
---@param slot integer The slot to construct the savestate path with.
---@param job SavestateJob The job to set.
---@param callback SavestateCallback The callback to call when the operation is complete.
---@param ignore_warnings boolean | nil Whether warnings, such as those about ROM compatibility, shouldn't be shown. Defaults to `false`.
function savestate.do_slot(slot, job, callback, ignore_warnings) end

---Executes a savestate operation in-memory.
---@param buffer ByteBuffer The buffer to use for the operation. If the `job` is `save`, this parameter is ignored.
---@param job SavestateJob The job to set.
---@param callback SavestateCallback The callback to call when the operation is complete.
---@param ignore_warnings boolean | nil Whether warnings, such as those about ROM compatibility, shouldn't be shown. Defaults to `false`.
function savestate.do_memory(buffer, job, callback, ignore_warnings) end

--#endregion


-- iohelper functions
--#region

---Opens a file dialouge and returns the file path of the file chosen.
---@nodiscard
---@param filter string This string acts as a filter for what files can be chosen. For example `*.*` selects all files, where `*.txt` selects only text files.
---@param type integer 0 for an open file dialog. 1 for a save file dialog.
---@return string
function iohelper.filediag(filter, type) end

--#endregion


-- avi functions
--#region

---Starts recording asynchronously using the configured encoder and saved capture settings.
---If a recording is already active, it is stopped before the new one starts.
---@param path string Output path, with the file extension chosen by the encoder.
---@param callback? fun(success: boolean) Called once when the start request completes.
function avi.start(path, callback) end

---Stops recording asynchronously. Stopping when idle also succeeds.
---@param callback? fun(success: boolean) Called once when the stop request completes.
function avi.stop(callback) end

---Returns whether a recording is currently active.
---@return boolean
function avi.capturing() end

--#endregion


-- hotkey functions
--#region

---@class HotkeyNoTrigger
---@field type "none"
---Represents an unassigned hotkey trigger.

---@class HotkeyKeyCodeTrigger
---@field type "keycode"
---@field value Keycode The SDL keycode that triggers the hotkey.
---Represents a keyboard hotkey trigger.

---@class HotkeyMouseButtonTrigger
---@field type "mousebutton"
---@field value MouseButtonFlags The SDL mouse-button flag that triggers the hotkey.
---Represents a mouse hotkey trigger.

---@alias HotkeyTrigger HotkeyNoTrigger|HotkeyKeyCodeTrigger|HotkeyMouseButtonTrigger

---The window scopes in which a hotkey can trigger. Combine scopes with `|` (logical OR),
---for example `window.builtin.main|window.lua.*`. Whitespace around scopes is ignored.
---@alias HotkeyContext
---| "window.*"
---| "window.builtin.*"
---| "window.builtin.main" -- Main window.
---| "window.builtin.pianoroll" -- Piano roll window.
---| "window.lua.*"
---| "window.builtin.main|window.lua.*" -- Main window and all Lua script windows.
---| string -- A specific window (such as `window.lua.<id>`, as in `Window.id`) or a `|`-separated union of scopes.

---@class HotkeyModifiers
---@field context HotkeyContext? The window scope in which this hotkey can trigger. Defaults to `"window.builtin.main"`.
---@field ctrl boolean? Whether the control modifier is pressed. Defaults to `false`.
---@field shift boolean? Whether the shift modifier is pressed. Defaults to `false`.
---@field alt boolean? Whether the alt modifier is pressed. Defaults to `false`.

---@class Hotkey: HotkeyModifiers
---@field trigger HotkeyTrigger The event that triggers the hotkey.
---@field key nil The deprecated legacy key field cannot be used with `trigger`.
---Represents a trigger and its keyboard modifiers. Can invoke an action.

---@deprecated Use `trigger` instead.
---@class LegacyHotkey: HotkeyModifiers
---@field key VKeycode The deprecated Windows virtual keycode that triggers the hotkey.
---@field trigger nil The legacy key field cannot be used with `trigger`.
---A legacy hotkey returned as the first result by `hotkey.prompt` and accepted by `action.associate_hotkey` for compatibility.

---Shows a dialog prompting the user to enter a hotkey.
---@param caption string The headline to display in the dialog.
---@return LegacyHotkey|nil legacy_hotkey The deprecated legacy hotkey, or `nil` if the user cancelled the dialog.
---@return Hotkey|nil hotkey The modern hotkey, or `nil` if the user cancelled the dialog.
function hotkey.prompt(caption) end

--#endregion


-- action functions
--#region

---@alias ActionFilter string
---An action filter that can be used to match actions in the action registry.
---Uses dot-separated IDs with lowercase kebab-case segments.
---The `*` wildcard can be used to match any child from that segment onwards.
---The wildcard must be the last segment in the filter.
---Example queries:
---`*` - matches all actions.
---`mupen64.file.*` - matches actions such as `mupen64.file.load-rom` and `mupen64.file.recent-roms.load-recent-item-5`.

---@alias ActionPath string
---A fully qualified action ID such as `mupen64.file.load-rom`.
---An action path is a subset of the action filter that contains no wildcards and is used to uniquely identify an action.

---@alias ActionArgumentMap { [string]: string }
---Represents a collection of action parameter keys to their values.

---@class ActionParam
---@field key string The key of the parameter.
---@field name string The display name of the parameter.
---@field validator fun(value: string): string? A validator function that takes in a parameter value and optionally returns an error message if the validation failed.
---@field get_initial_value fun(): string? A function that returns the initial value of the parameter. Can be null.
---@field get_hints fun(value: string): string[]? A function that returns hints for the parameter based on the current input. Can be null.
---Represents an action parameter.

---@class ActionAddParams
---@field path ActionPath The action's ID.
---@field has_separator boolean? Whether to display a separator after the action.
---@field menu_hidden boolean? Whether to hide the action from menus.
---@field params ActionParam[]? The action parameters.
---@field on_press fun(params: ActionArgumentMap)? The callback to be invoked when the action is pressed. If this action has parameters, they will be supplied as an argument map.
---@field on_release fun()? The callback to be invoked when the action is released. Can be null.
---@field get_display_name (fun(): string)? The function used to determine the function's display name. If null, the display name will be derived from the path.
---@field get_enabled (fun(): boolean)? The function used to determine whether the action is enabled. If null, the action will be considered enabled.
---@field get_active (fun(): boolean)? The function used to determine whether the action is "active". The active state usually means a checked or toggled UI state. If null, the action will be considered inactive.

---Adds an action to the action registry.
---If an action with the same path already exists, the operation will fail.
---If adding an action would give another action a child (for example, adding `a.b.c` under `a.b`), remove the parent action first.
---@param params ActionAddParams The action parameters.
---@return boolean # Whether the operation succeeded.
function action.add(params) end

---Removes actions matching the specified filter.
---@param filter ActionFilter A filter.
---@return ActionPath[] # The IDs of the actions that were removed.
function action.remove(filter) end

---Associates a hotkey with an action by its path, while replacing any existing hotkey association for that action.
---@param path ActionPath A path.
---@param hotkey Hotkey|LegacyHotkey The hotkey to associate with the action. `LegacyHotkey` is deprecated; its `key` field is mutually exclusive with `trigger`.
---@param overwrite_existing boolean? Whether the any existing hotkey association will be overwritten. If false, the hotkey will only be associated if the action has no hotkey associated with it already.
---@return boolean # Whether the operation succeeded.
function action.associate_hotkey(path, hotkey, overwrite_existing) end

---Begins a batch operation. Batches all updates caused by [action.add](lua://action.add), [action.remove](lua://action.remove), and [action.associate_hotkey](lua://action.associate_hotkey) into one at the succeeding call to [action.end_batch_work](lua://action.end_batch_work).
function action.begin_batch_work() end

---Ends a batch operation.
function action.end_batch_work() end

---Notifies about the display name of actions matching a filter changing.
---@param filter ActionFilter A filter.
function action.notify_display_name_changed(filter) end

---Notifies about the enabled state of actions matching a filter changing.
---@param filter ActionFilter A filter.
function action.notify_enabled_changed(filter) end

---Notifies about the active state of actions matching a filter changing.
---@param filter ActionFilter A filter.
function action.notify_active_changed(filter) end

---Gets the display name for a given filter.
---@param filter ActionFilter A filter.
---@param ignore_override boolean? Whether to ignore the display name override.
---@return string # The action's display name or an empty string if the display name couldn't be resolved.
function action.get_display_name(filter, ignore_override) end

---Gets whether an action is enabled.
---@param path ActionPath A path.
---@return boolean # The action's enabled state.
function action.get_enabled(path) end

---Gets whether an action is active.
---@param path ActionPath A path.
---@return boolean # The action's active state.
function action.get_active(path) end

---Gets whether an action has been registered with an active state callback.
---@param path ActionPath A path.
---@return boolean # The action's activatability.
function action.get_activatability(path) end

---Gets the parameters associated with an action.
---@param path ActionPath A path.
---@return ActionParam[] # The action's parameters.
function action.get_params(path) end

---Gets all action IDs that match the specified filter.
---@param filter ActionFilter A filter.
---@return ActionPath[] # The IDs of the actions that match the filter.
function action.get_actions_matching_filter(filter) end

---Manually invokes an action by its path. If the action has an up callback, is already pressed down, and `up` is false, only the up callback will be invoked.
---@param path ActionPath A path.
---@param up boolean? If true, the action is considered to be released, otherwise it is considered to be pressed down.
---@param release_on_repress boolean? If true, if the action is already pressed down and `up` is false, the action will first be released before being pressed down again. If false, the action will only be pressed down. Defaults to true.
---@param params ActionArgumentMap? The action parameters.
function action.invoke(path, up, release_on_repress, params) end

---Locks or unlocks action invocations from hotkeys.
---@param lock boolean Whether to lock or unlock action invocations from hotkeys. All hotkeys are affected on unlock.
---@param hotkeys (Hotkey|LegacyHotkey)[]? Locks bindings with the same trigger and modifiers whose contexts overlap these hotkeys. Ignored when unlocking.
function action.lock_hotkeys(lock, hotkeys) end

---Gets the hotkeys locked via `action.lock_hotkeys`.
---@return Hotkey[]? hotkeys The locked hotkeys. An empty table if all hotkeys are locked, or `nil` if no hotkeys are locked.
function action.get_locked_hotkeys() end

---@return boolean # Whether action invocations from any hotkeys are currently locked.
function action.get_hotkeys_locked() end

--#endregion


-- clipboard functions
--#region

---@alias ClipboardContentType "text"

---Gets the clipboard content as UTF-8 text.
---@param type ClipboardContentType["text"] The clipboard content type.
---@return string? The clipboard content in the desired type, or `nil` if the clipboard content isn't of the same type as requested.
function clipboard.get(type) end

---Gets the content type of the current clipboard contents.
---@return "text" | nil # The clipboard content type, or `nil` if the clipboard is empty.
function clipboard.get_content_type() end

---Sets the clipboard content to the specified UTF-8 text.
---@param type ClipboardContentType["text"] The clipboard content type.
---@param value string The new clipboard value.
---@return boolean # Whether the operation succeeded.
function clipboard.set(type, value) end

---Clears the clipboard.
---@return boolean # Whether the operation succeeded.
function clipboard.clear() end

--#endregion

-- dialogs functions
--#region

---@alias DialogMessageTone "error" | "warn" | "info"

---Shows a non-modal notification to the user.
---@param content string The notification text.
---@param title string? The notification title. If nil, no title is shown.
---@param type DialogMessageTone? The notification tone. Defaults to "warn".
function dialogs.show_notification(content, title, type) end

--#endregion

function __mupen_apply_shims()
    -- printx deprecated, forwarded to print
    printx = print

    -- table.getn deprecated, replaced by # prefix
    table.getn = table.getn or function(t)
        return #t
    end

    -- unpack -> table.unpack
    unpack = unpack or table.unpack

    -- math.atan2 shim
    math.atan2 = math.atan2 or function(y, x)
        if x > 0 then
            return math.atan(y / x)
        elseif x < 0 then
            return math.atan(y / x) + (y >= 0 and math.pi or -math.pi)
        elseif y > 0 then
            return math.pi / 2
        elseif y < 0 then
            return -math.pi / 2
        else
            return 0
        end
    end

    -- math.pow shim
    math.pow = math.pow or function(x, y)
        return x ^ y
    end

    ---@deprecated Use `emu.main_window():atpaint(f, unregister)` instead.
    ---@param f fun(): nil
    ---@param unregister boolean?
    ---@return nil
    function emu.atpaint(f, unregister)
        return emu.main_window():atpaint(f, unregister)
    end

    ---@deprecated Use `emu.main_window():atkey(f, unregister)` instead.
    ---@param f fun(args: KeyEventArgs): nil
    ---@param unregister boolean?
    ---@return nil
    function emu.atkey(f, unregister)
        return emu.main_window():atkey(f, unregister)
    end

    ---@deprecated Use `emu.main_window():atmouse(f, unregister)` instead.
    ---@param f fun(args: MouseEventArgs): nil
    ---@param unregister boolean?
    ---@return nil
    function emu.atmouse(f, unregister)
        return emu.main_window():atmouse(f, unregister)
    end

    ---@deprecated Use `emu.main_window():size()` instead.
    ---@return {width: integer, height: integer}
    function wgui.info()
        local size = emu.main_window():size()
        return { width = size.x, height = size.y }
    end

    ---@deprecated Use `emu.main_window():resize(x, y)` instead.
    ---@param x integer
    ---@param y integer
    ---@return nil
    function wgui.resize(x, y)
        return emu.main_window():resize(x, y)
    end

    -- emu.debugview deprecated, forwarded to print
    emu.debugview = print

    -- emu.setgfx deprecated, no-op
    emu.setgfx = function(_) end

    -- emu.isreadonly deprecated, forwarded to movie.get_readonly
    emu.isreadonly = movie.get_readonly

    -- emu.getsystemmetrics is not available anymore due to WinAPI coupling concerns.
    emu.getsystemmetrics = function() print('emu.getsystemmetrics has been deprecated') end

    -- movie.playmovie deprecated, forwarded to movie.play
    movie.playmovie = movie.play

    -- movie.stopmovie deprecated, forwarded to movie.stop
    movie.stopmovie = movie.stop

    -- movie.getmoviefilename deprecated, forwarded to movie.get_filename
    movie.getmoviefilename = movie.get_filename

    -- movie.isreadonly deprecated, forwarded to movie.get_readonly
    movie.isreadonly = movie.get_readonly

    -- movie.begin_seek_to is not available anymore due to fundamental unshimmable changes in the seek API.
    movie.begin_seek_to = function() print('movie.begin_seek_to has been deprecated, use movie.begin_seek instead') end

    -- movie.get_seek_info is not available anymore due to fundamental unshimmable changes in the seek API.
    movie.get_seek_info = function() print('movie.get_seek_info has been deprecated, use movie.begin_seek instead') end

    -- input.map_virtual_key_ex is not available anymore due to WinAPI coupling concerns.
    input.map_virtual_key_ex = function() print('input.map_virtual_key_ex has been deprecated') end

    -- memory.recompilenow deprecated, forwarded to memory.recompile
    memory.recompilenow = memory.recompile

    -- memory.recompilenext deprecated, forwarded to memory.recompile
    memory.recompilenext = memory.recompile

    ---Gets whether fast forward is active.
    ---@deprecated Use `emu.get_speed_mode` instead.
    ---@return boolean
    function emu.get_ff()
        local mode = emu.get_speed_mode()
        return mode ~= Mupen.CoreSpeedMode.Normal
    end

    ---Sets whether fast forward is active.
    ---@deprecated Use `emu.set_speed_mode` instead.
    ---@param fast_forward boolean
    function emu.set_ff(fast_forward)
        emu.set_speed_mode(fast_forward and Mupen.CoreSpeedMode.FastForward or Mupen.CoreSpeedMode.Normal)
    end

    ---Starts recording using the saved capture settings.
    ---@deprecated Use `avi.start` instead.
    ---@param filename string
    function avi.startcapture(filename)
        if avi.capturing() then
            error("Tried to start AVI capture when one was already in progress", 2)
        end
        avi.start(filename)
    end

    ---Stops the active recording.
    ---@deprecated Use `avi.stop` instead.
    function avi.stopcapture()
        if not avi.capturing() then
            error("Tried to end AVI capture when none was in progress", 2)
        end
        avi.stop()
    end

    ---Saves a savestate to `filename`.
    ---@param filename string
    ---@return nil
    ---@deprecated This function is not guaranteed to succeed successfully or at any specific point in time. Use `savestate.do_file` instead.
    function savestate.savefile(filename)
        savestate.do_file(filename, "save", function() end)
    end

    ---Loads a savestate from `filename`.
    ---@param filename string
    ---@return nil
    ---@deprecated This function is not guaranteed to succeed successfully or at any specific point in time. Use `savestate.do_file` instead.
    function savestate.loadfile(filename)
        savestate.do_file(filename, "load", function() end)
    end

    d2d = {}

    local brushes = {}
    local images = {}
    local next_brush = 1
    local next_image = 1
    local active_painter
    local WHITE = { r = 1, g = 1, b = 1, a = 1 }

    local function require_painter()
        if not active_painter then
            error("d2d drawing functions must be called from a Window:atpaint callback", 2)
        end
        return active_painter
    end

    local function require_brush(handle)
        if handle == 0 then
            return WHITE
        end
        local color = brushes[handle]
        if not color then
            error("invalid d2d brush handle", 3)
        end
        return color
    end

    local function require_image(handle)
        local image = images[handle]
        if not image then
            error("invalid d2d image identifier", 3)
        end
        return image
    end

    local function with_path(callback)
        local p = require_painter()
        p:begin_path()
        callback(p)
        return p
    end

    local atdrawd2d_callbacks = {}
    local atdrawd2d_dispatch_registered = false

    local function dispatch_atdrawd2d()
        active_painter = painter.current()
        local callbacks = {}
        for i, callback in ipairs(atdrawd2d_callbacks) do
            callbacks[i] = callback
        end
        local ok, error_message = pcall(function()
            for _, callback in ipairs(callbacks) do
                callback()
            end
        end)
        active_painter = nil
        if not ok then
            error(error_message, 0)
        end
    end

    ---Similar to `emu.atvi`, but for legacy `d2d` and `wgui` drawing commands.
    ---@param f fun(): nil The function to be called after every VI frame.
    ---@param unregister boolean? If true, unregister the function `f`.
    function emu.atdrawd2d(f, unregister)
        if type(f) ~= "function" then
            error("emu.atdrawd2d expects a function", 2)
        end

        if unregister then
            for i, callback in ipairs(atdrawd2d_callbacks) do
                if callback == f then
                    table.remove(atdrawd2d_callbacks, i)
                    return
                end
            end
            error("attempt to unregister an unregistered emu.atdrawd2d callback", 2)
        end

        if not atdrawd2d_dispatch_registered then
            emu.main_window():atpaint(dispatch_atdrawd2d)
            atdrawd2d_dispatch_registered = true
        end
        table.insert(atdrawd2d_callbacks, f)
    end

    ---@deprecated Use [painter.get_target_fps](lua://painter.get_target_fps) instead.
    d2d.get_target_fps = function()
        return painter.get_target_fps()
    end

    ---@deprecated Use [painter.set_target_fps](lua://painter.set_target_fps) instead.
    d2d.set_target_fps = function(fps)
        return painter.set_target_fps(fps)
    end

    ---@deprecated Use painter colors and [Painter:fill](lua://Painter:fill) instead.
    function d2d.create_brush(r, g, b, a)
        local handle = next_brush
        next_brush = next_brush + 1
        brushes[handle] = { r = r, g = g, b = b, a = a }
        return handle
    end

    ---@deprecated Use Lua garbage collection or [PainterImage:close](lua://PainterImage:close) instead.
    function d2d.free_brush(handle)
        if handle ~= 0 and not brushes[handle] then
            error("invalid d2d brush handle", 2)
        end
        brushes[handle] = nil
    end

    ---@deprecated Use [Painter:clear](lua://Painter:clear) instead.
    function d2d.clear(r, g, b, a)
        require_painter():clear({ r = r, g = g, b = b, a = a })
    end

    ---@deprecated Use [Painter:rect](lua://Painter:rect) and [Painter:fill](lua://Painter:fill) instead.
    function d2d.fill_rectangle(x1, y1, x2, y2, brush)
        with_path(function(p)
            p:rect({ x = x1, y = y1, w = x2 - x1, h = y2 - y1 })
            p:fill(require_brush(brush))
        end)
    end

    ---@deprecated Use [Painter:rect](lua://Painter:rect) and [Painter:stroke](lua://Painter:stroke) instead.
    function d2d.draw_rectangle(x1, y1, x2, y2, thickness, brush)
        with_path(function(p)
            p:rect({ x = x1, y = y1, w = x2 - x1, h = y2 - y1 })
            p:stroke(require_brush(brush), { width = thickness })
        end)
    end

    ---@deprecated Use [Painter:circle](lua://Painter:circle) and [Painter:fill](lua://Painter:fill) instead.
    function d2d.fill_ellipse(x, y, radiusX, radiusY, brush)
        with_path(function(p)
            p:circle({ x = x - radiusX, y = y - radiusY, w = radiusX * 2, h = radiusY * 2 })
            p:fill(require_brush(brush))
        end)
    end

    ---@deprecated Use [Painter:circle](lua://Painter:circle) and [Painter:stroke](lua://Painter:stroke) instead.
    function d2d.draw_ellipse(x, y, radiusX, radiusY, thickness, brush)
        with_path(function(p)
            p:circle({ x = x - radiusX, y = y - radiusY, w = radiusX * 2, h = radiusY * 2 })
            p:stroke(require_brush(brush), { width = thickness })
        end)
    end

    ---@deprecated Use [Painter:line](lua://Painter:line) and [Painter:stroke](lua://Painter:stroke) instead.
    function d2d.draw_line(x1, y1, x2, y2, thickness, brush)
        with_path(function(p)
            p:line(x1, y1, x2, y2)
            p:stroke(require_brush(brush), { width = thickness })
        end)
    end

    ---@deprecated Use [Painter:text](lua://Painter:text) with [PainterTextStyleParams](lua://PainterTextStyleParams) instead.
    function d2d.draw_text(x1, y1, x2, y2, text, fontname, fontsize, fontweight, fontstyle, horizalign, vertalign,
                           options, brush)
        local slant = fontstyle == 2 and "italic" or fontstyle == 1 and "oblique" or "normal"
        local align_x = horizalign == 1 and "right" or horizalign == 2 and "center" or horizalign == 3 and "justify" or
            "left"
        local align_y = vertalign == 1 and "bottom" or vertalign == 2 and "center" or "top"
        local clipped = ((options or 0) & 0x2) ~= 0
        with_path(function(p)
            p:text(text, { x = x1, y = y1, w = x2 - x1, h = y2 - y1 }, {
                family = fontname,
                size = fontsize,
                weight = fontweight,
                slant = slant,
                align_x = align_x,
                align_y = align_y,
                overflow = clipped and "clip" or "visible",
                clip = clipped,
            })
            p:fill(require_brush(brush or 0))
        end)
    end

    ---@deprecated Use [painter.measure_text](lua://painter.measure_text) instead.
    function d2d.get_text_size(text, fontname, fontsize, max_width, max_height)
        local metrics = painter.measure_text(text, { family = fontname, size = fontsize }, {
            w = max_width,
            h = max_height,
            wrap = "word",
        })
        return { width = math.ceil(metrics.w), height = math.ceil(metrics.h) }
    end

    ---@deprecated Use [Painter:save](lua://Painter:save) and [Painter:clip](lua://Painter:clip) instead.
    function d2d.push_clip(x1, y1, x2, y2)
        local p = require_painter()
        p:save()
        p:clip({ x = x1, y = y1, w = x2 - x1, h = y2 - y1 })
    end

    ---@deprecated Use [Painter:restore](lua://Painter:restore) instead.
    function d2d.pop_clip()
        require_painter():restore()
    end

    ---@deprecated Use [Painter:round_rect](lua://Painter:round_rect) and [Painter:fill](lua://Painter:fill) instead.
    function d2d.fill_rounded_rectangle(x1, y1, x2, y2, radiusX, radiusY, brush)
        with_path(function(p)
            p:round_rect({ x = x1, y = y1, w = x2 - x1, h = y2 - y1 }, math.min(radiusX, radiusY))
            p:fill(require_brush(brush))
        end)
    end

    ---@deprecated Use [Painter:round_rect](lua://Painter:round_rect) and [Painter:stroke](lua://Painter:stroke) instead.
    function d2d.draw_rounded_rectangle(x1, y1, x2, y2, radiusX, radiusY, thickness, brush)
        with_path(function(p)
            p:round_rect({ x = x1, y = y1, w = x2 - x1, h = y2 - y1 }, math.min(radiusX, radiusY))
            p:stroke(require_brush(brush), { width = thickness })
        end)
    end

    ---@deprecated There's no alternative to this function in the painter API.
    function d2d.set_antialias_mode(_)
    end

    ---@deprecated There's no alternative to this function in the painter API.
    function d2d.set_text_antialias_mode(_)
    end

    ---@deprecated Use [painter.load_image](lua://painter.load_image) instead.
    function d2d.load_image(path)
        local image, error_message = painter.load_image(path)
        if not image then
            return nil, error_message
        end
        local identifier = next_image
        next_image = next_image + 1
        images[identifier] = image
        return identifier
    end

    ---@deprecated Use [PainterImage:close](lua://PainterImage:close) instead.
    function d2d.free_image(identifier)
        local image = require_image(identifier)
        image:close()
        images[identifier] = nil
    end

    ---@deprecated Use [PainterImage:paint](lua://PainterImage:paint) and [painter.new_image](lua://painter.new_image) instead.
    function d2d.draw_to_image(width, height, callback)
        local image = painter.new_image(math.max(1, width), math.max(1, height))
        image:paint(function(p)
            local previous = active_painter
            active_painter = p
            local ok, error_message = pcall(callback)
            active_painter = previous
            if not ok then
                error(error_message, 0)
            end
        end)
        local identifier = next_image
        next_image = next_image + 1
        images[identifier] = image
        return identifier
    end

    ---@deprecated Use [Painter:image](lua://Painter:image) instead.
    function d2d.draw_image2(params)
        local image = require_image(params.identifier)
        local destx2 = params.destx2 or params.destx1 + image.w
        local desty2 = params.desty2 or params.desty1 + image.h
        local srcx1 = params.srcx1 or 0
        local srcy1 = params.srcy1 or 0
        local srcx2 = params.srcx2 or srcx1 + image.w
        local srcy2 = params.srcy2 or srcy1 + image.h
        local options = {
            source = { x = srcx1, y = srcy1, w = srcx2 - srcx1, h = srcy2 - srcy1 },
            sampling = params.interpolation == 0 and "nearest" or "linear",
        }
        if params.color then
            options.tint = { r = params.color.r, g = params.color.g, b = params.color.b, a = 1 }
            options.opacity = params.color.a
        end
        local p = require_painter()
        p:image(image, { x = params.destx1, y = params.desty1, w = destx2 - params.destx1, h = desty2 - params.desty1 },
            options)
    end

    ---@deprecated Use [d2d.draw_image2](lua://d2d.draw_image2) instead.
    ---@param destx1 integer
    ---@param desty1 integer
    ---@param destx2 integer
    ---@param desty2 integer
    ---@param srcx1 integer
    ---@param srcy1 integer
    ---@param srcx2 integer
    ---@param srcy2 integer
    ---@param opacity number
    ---@param interpolation integer 0: nearest neighbor, 1: linear
    ---@param identifier number
    ---@return nil
    function d2d.draw_image(destx1, desty1, destx2, desty2, srcx1, srcy1, srcx2,
                            srcy2, opacity, interpolation, identifier)
        d2d.draw_image2({
            identifier = identifier,
            destx1 = destx1,
            desty1 = desty1,
            destx2 = destx2,
            desty2 = desty2,
            srcx1 = srcx1,
            srcy1 = srcy1,
            srcx2 = srcx2,
            srcy2 = srcy2,
            color = opacity == 1 and nil or { r = 1, g = 1, b = 1, a = opacity },
            interpolation = interpolation,
        })
    end

    ---@deprecated Use [PainterImage.w](lua://PainterImage.w) and [PainterImage.h](lua://PainterImage.h) instead.
    function d2d.get_image_info(identifier)
        local image = require_image(identifier)
        return { width = image.w, height = image.h }
    end
end
