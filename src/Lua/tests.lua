--
-- Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

---
--- Describes the automated testing suite for the Mupen64 Lua API.
--- Assumes no Lua trust. Native test library loading requires a build in the "build" directory.
---

dofile(assert(debug.getinfo(1).source:sub(2):gsub("\\", "/"):match("^(.-)[^/]*$")) .. "test_prelude.lua")

local is_windows = package.config:sub(1, 1) == "\\"
local testlib_path = path_root .. "build/test/out/"
local testlib_dll_path = testlib_path .. (is_windows and "luatestlib.dll" or "libluatestlib.so")
package.cpath = testlib_path .. (is_windows and "?.dll;" or "lib?.so;") .. package.cpath

retest.attach_coverage(
    {
        { "emu",       emu },
        { "memory",    memory },
        { "wgui",      wgui },
        { "painter",   painter },
        { "input",     input },
        { "joypad",    joypad },
        { "movie",     movie },
        { "savestate", savestate },
        { "iohelper",  iohelper },
        { "avi",       avi },
        { "hotkey",    hotkey },
        { "action",    action },
        { "clipboard", clipboard },
        { "dialogs",   dialogs },
    }
)

retest.describe('mupen64', function()
    retest.describe('printx', function()
        retest.it('forwarded_to_print', function()
            retest.expect(printx).to.equal(print)
        end)
    end)
    retest.describe('unpack', function()
        retest.it('works', function()
            local t = { 1, 2 }

            local function sum(a, b)
                return a + b
            end

            local result = sum(unpack(t))
            retest.expect(result).to.equal(3)
        end)
    end)
    retest.describe('math', function()
        retest.describe('atan2', function()
            retest.it('works', function()
                local y, x = 1, 1
                local result = math.atan2(y, x)
                retest.expect(result).to.equal(math.pi / 4)
            end)
        end)
        retest.describe('pow', function()
            retest.it('works', function()
                retest.expect(math.pow(5, 6)).to.equal(5 ^ 6)
            end)
        end)
    end)
    retest.describe('table', function()
        retest.describe('getn', function()
            retest.it('works', function()
                retest.expect(table.getn({ 1, 2, 3 })).to.equal(3)
            end)
        end)
    end)
    retest.describe('emu', function()
        retest.describe('windows', function()
            retest.it('returns_the_same_main_window', function()
                retest.expect(emu.main_window()).to.equal(emu.main_window())
                retest.expect(type(emu.atpaint)).to.equal('function')
                retest.expect(type(emu.atkey)).to.equal('function')
                retest.expect(type(emu.atmouse)).to.equal('function')
            end)

            retest.it('scopes_registration_to_each_window', function()
                local main = emu.main_window()
                local aux = emu.create_window({ id = 'window-api-test', size = { x = 200, y = 100 } })
                retest.expect(aux == main).to.equal(false)
                for _, event in ipairs({ 'atpaint', 'atkey', 'atmouse' }) do
                    local callback = function() end
                    main[event](main, callback)
                    retest.expect(function() aux[event](aux, callback, true) end).to.fail()
                    aux[event](aux, callback)
                    main[event](main, callback, true)
                    aux[event](aux, callback, true)
                    retest.expect(function() aux[event](aux, callback, true) end).to.fail()
                    retest.expect(function() aux[event](aux, 'invalid') end).to.fail()
                end
                retest.expect(function()
                    emu.create_window({ id = 'window-api-test', size = { x = 200, y = 100 } })
                end).to.fail()
            end)

            retest.it('rejects_invalid_window_options', function()
                local invalid = {
                    {},
                    { id = '',               size = { x = 200, y = 100 } },
                    { id = 'invalid-size',   size = { x = 1.5, y = 100 } },
                    { id = 'invalid-anchor', anchor = 'center',          size = { x = 200, y = 100 } },
                }
                for _, options in ipairs(invalid) do
                    retest.expect(function() emu.create_window(options) end).to.fail()
                end
            end)
        end)

        retest.describe('get_pref', function()
            retest.it('returns_resolved_theme', function()
                local theme = emu.get_pref('theme')
                retest.expect(theme == 'light' or theme == 'dark').to.equal(true)
            end)

            retest.it('returns_normalized_accent_color', function()
                local color = emu.get_pref('accent_color')
                retest.expect(type(color)).to.equal('table')
                for _, channel in ipairs({ 'r', 'g', 'b', 'a' }) do
                    retest.expect(type(color[channel])).to.equal('number')
                    retest.expect(color[channel] >= 0 and color[channel] <= 1).to.equal(true)
                end
                retest.expect(color.a).to.equal(1)
            end)

            retest.it('returns_frontend_language', function()
                retest.expect(emu.get_pref('lang')).to.equal('en_US')
            end)

            retest.it('returns_reduced_motion_preference', function()
                retest.expect(type(emu.get_pref('reduced_motion'))).to.equal('boolean')
            end)

            retest.it('returns_high_contrast_preference', function()
                retest.expect(type(emu.get_pref('high_contrast'))).to.equal('boolean')
            end)

            retest.it('returns_caret_blink_time_preference', function()
                local blink_time = emu.get_pref('caret_blink_time')
                if blink_time ~= false then
                    retest.expect(type(blink_time)).to.equal('number')
                    retest.expect(blink_time > 0).to.equal(true)
                    retest.expect(blink_time % 1).to.equal(0)
                end
            end)

            retest.it('rejects_unknown_preferences', function()
                retest.expect(function() emu.get_pref('unknown') end).to.fail()
            end)

            retest.it('rejects_missing_or_invalid_arguments', function()
                retest.expect(function() emu.get_pref() end).to.fail()
                retest.expect(function() emu.get_pref({}) end).to.fail()
            end)
        end)

        retest.describe('callbacks', function()
            retest.it('unregisters_the_original_function_only', function()
                local function make_callback()
                    local calls = 0
                    return function() calls = calls + 1 end
                end

                local callback = make_callback()
                local other = make_callback()
                emu.atinput(callback)
                retest.expect(function() emu.atinput(other, true) end).to.fail()
                retest.expect(function() emu.atvi(callback, true) end).to.fail()
                emu.atinput(callback, true)
                retest.expect(function() emu.atinput(callback, true) end).to.fail()
            end)

            retest.it('removes_one_registration_at_a_time', function()
                local callback = function() end
                emu.atinput(callback)
                emu.atinput(callback, false)
                emu.atinput(callback, true)
                emu.atinput(callback, true)
                retest.expect(function() emu.atinput(callback, true) end).to.fail()
            end)

            retest.it('ignores_registering_nil', function()
                retest.expect(function() emu.atvi(nil) end).to_not.fail()
                retest.expect(function() emu.atvi(nil, true) end).to.fail()
            end)

            retest.it('unregistering_nonregistered_callback_doesnt_crash', function()
                local success = pcall(emu.atinput, function() end, true)
                retest.expect(success).to.equal(false)
            end)
        end)

        retest.describe('play_sound', function()
            retest.it('converts_numeric_paths', function()
                retest.expect(emu.play_sound(1)).to.equal("1")
            end)
        end)

        retest.describe('debugview', function()
            retest.it('forwarded_to_print', function()
                retest.expect(emu.debugview).to.equal(print)
            end)
        end)

        retest.describe('setgfx', function()
            retest.it('exists_and_is_noop', function()
                local func = function()
                    emu.setgfx("anything")
                end
                retest.expect(func).to_not.fail()
            end)
        end)

        retest.describe('isreadonly', function()
            retest.it('forwarded_to_movie_get_readonly', function()
                retest.expect(emu.isreadonly).to.equal(movie.get_readonly)
            end)
        end)

        retest.describe('getsystemmetrics', function()
            retest.it('exists_and_prints_deprecation_warning', function()
                __prev_print = print
                local printed_str
                print = function(str) printed_str = str end

                emu.getsystemmetrics()

                print = __prev_print
                retest.expect(printed_str:find("deprecated") ~= nil).to.equal(true)
            end)
        end)

        retest.describe('getversion', function()
            retest.it('full_version_equals_meta_version_with_prefix', function()
                local version = emu.getversion(0)
                retest.expect(version).to.equal("Mupen 64 " .. Mupen._VERSION)
            end)
            retest.it('short_version_equals_meta_version', function()
                local version = emu.getversion(1)
                retest.expect(version).to.equal(Mupen._VERSION)
            end)
        end)
        retest.describe('get_speed_mode', function()
            retest.it('returns_a_number', function()
                local mode = emu.get_speed_mode()
                retest.expect(mode).to.be.a('number')
            end)
        end)

        retest.describe('set_speed_mode', function()
            retest.it('sets_normal_mode', function()
                local previous = emu.get_speed_mode()

                emu.set_speed_mode(Mupen.CoreSpeedMode.Normal)
                retest.expect(emu.get_speed_mode()).to.equal(Mupen.CoreSpeedMode.Normal)

                emu.set_speed_mode(previous)
            end)
            retest.it('sets_fast_forward_mode', function()
                local previous = emu.get_speed_mode()

                emu.set_speed_mode(Mupen.CoreSpeedMode.FastForward)
                retest.expect(emu.get_speed_mode()).to.equal(Mupen.CoreSpeedMode.FastForward)

                emu.set_speed_mode(previous)
            end)
            retest.it('sets_ultra_fast_forward_mode', function()
                local previous = emu.get_speed_mode()

                emu.set_speed_mode(Mupen.CoreSpeedMode.UltraFastForward)
                retest.expect(emu.get_speed_mode()).to.equal(Mupen.CoreSpeedMode.UltraFastForward)

                emu.set_speed_mode(previous)
            end)
        end)

        retest.describe('get_ff', function()
            retest.it('returns_false_when_normal', function()
                local previous = emu.get_speed_mode()

                emu.set_speed_mode(Mupen.CoreSpeedMode.Normal)
                retest.expect(emu.get_ff()).to.equal(false)

                emu.set_speed_mode(previous)
            end)
            retest.it('returns_true_when_fast_forward', function()
                local previous = emu.get_speed_mode()

                emu.set_speed_mode(Mupen.CoreSpeedMode.FastForward)
                retest.expect(emu.get_ff()).to.equal(true)

                emu.set_speed_mode(previous)
            end)
            retest.it('returns_true_when_ultra_fast_forward', function()
                local previous = emu.get_speed_mode()

                emu.set_speed_mode(Mupen.CoreSpeedMode.UltraFastForward)
                retest.expect(emu.get_ff()).to.equal(true)

                emu.set_speed_mode(previous)
            end)
        end)

        retest.describe('set_ff', function()
            retest.it('sets_fast_forward_when_true', function()
                local previous = emu.get_speed_mode()

                emu.set_ff(true)
                retest.expect(emu.get_speed_mode()).to.equal(Mupen.CoreSpeedMode.FastForward)

                emu.set_speed_mode(previous)
            end)
            retest.it('sets_normal_when_false', function()
                local previous = emu.get_speed_mode()

                emu.set_ff(false)
                retest.expect(emu.get_speed_mode()).to.equal(Mupen.CoreSpeedMode.Normal)

                emu.set_speed_mode(previous)
            end)
        end)
    end)
    retest.describe('movie', function()
        retest.describe('playmovie', function()
            retest.it('forwarded_to_play', function()
                retest.expect(movie.playmovie).to.equal(movie.play)
            end)
        end)

        retest.describe('stopmovie', function()
            retest.it('forwarded_to_stop', function()
                retest.expect(movie.stopmovie).to.equal(movie.stop)
            end)
        end)

        retest.describe('getmoviefilename', function()
            retest.it('forwarded_to_get_filename', function()
                retest.expect(movie.getmoviefilename).to.equal(movie.get_filename)
            end)
        end)

        retest.describe('isreadonly', function()
            retest.it('forwarded_to_get_readonly', function()
                retest.expect(movie.isreadonly).to.equal(movie.get_readonly)
            end)
        end)

        retest.describe('begin_seek_to', function()
            retest.it('exists_and_prints_deprecation_warning', function()
                __prev_print = print
                local printed_str
                print = function(str) printed_str = str end

                movie.begin_seek_to()

                print = __prev_print
                retest.expect(printed_str:find("deprecated") ~= nil).to.equal(true)
            end)
        end)

        retest.describe('get_seek_completion', function()
            retest.it('returns_minus_one_target_when_not_seeking', function()
                retest.expect(movie.is_seeking()).to.equal(false)
                local completion = movie.get_seek_completion()
                retest.expect(math.type(completion[1])).to.equal("integer")
                retest.expect(completion[2]).to.equal(-1)
            end)
        end)

        retest.describe('begin_warp_modify', function()
            retest.it('rejects_userdata', function()
                retest.expect(function() movie.begin_warp_modify(emu.main_window()) end).to.fail()
                retest.expect(function() movie.begin_warp_modify({ emu.main_window() }) end).to.fail()
            end)
        end)

        retest.describe('get_seek_info', function()
            retest.it('exists_and_prints_deprecation_warning', function()
                __prev_print = print
                local printed_str
                print = function(str) printed_str = str end

                movie.get_seek_info()

                print = __prev_print
                retest.expect(printed_str:find("deprecated") ~= nil).to.equal(true)
            end)
        end)
    end)

    retest.describe('savestate', function()
        retest.it('errors_when_callback_is_nil', function()
            retest.expect(function() savestate.do_memory('', 'save', nil) end).to.fail()
        end)

        retest.describe('savefile', function()
            retest.it('calls_dofile', function()
                local FILENAME = "test.st"

                __prev_savestate_do_file = savestate.do_file
                savestate.do_file = function(filename, mode, callback)
                    retest.expect(filename).to.equal(FILENAME)
                    retest.expect(mode).to.equal("save")
                    retest.expect(callback).to.be.a('function')
                end

                savestate.savefile(FILENAME)

                savestate.do_file = __prev_savestate_do_file
            end)
        end)

        retest.describe('loadfile', function()
            retest.it('calls_dofile', function()
                local FILENAME = "test.st"

                __prev_savestate_do_file = savestate.do_file
                savestate.do_file = function(filename, mode, callback)
                    retest.expect(filename).to.equal(FILENAME)
                    retest.expect(mode).to.equal("load")
                    retest.expect(callback).to.be.a('function')
                end

                savestate.loadfile(FILENAME)

                savestate.do_file = __prev_savestate_do_file
            end)
        end)
    end)

    retest.describe('input', function()
        retest.describe('diff', function()
            retest.it('returns_keys_missing_from_the_second_table', function()
                local diff = input.diff({ A = true, B = true }, { A = true })
                retest.expect(diff.A).to.equal(nil)
                retest.expect(diff.B).to.equal(true)
            end)

            retest.it('treats_nil_first_table_as_empty', function()
                retest.expect(next(input.diff(nil, { A = true }))).to.equal(nil)
            end)

            retest.it('rejects_userdata', function()
                retest.expect(function() input.diff(emu.main_window(), {}) end).to.fail()
                retest.expect(function() input.diff({}, emu.main_window()) end).to.fail()
            end)
        end)

        retest.describe('map_virtual_key_ex', function()
            retest.it('exists_and_prints_deprecation_warning', function()
                __prev_print = print
                local printed_str
                print = function(str) printed_str = str end

                input.map_virtual_key_ex()

                print = __prev_print
                retest.expect(printed_str:find("deprecated") ~= nil).to.equal(true)
            end)
        end)
    end)

    retest.describe('api_errors', function()
        retest.it('include_the_script_location', function()
            local ok, err = pcall(function() emu.get_hint('nonexistent') end)
            retest.expect(ok).to.equal(false)
            retest.expect(err:match("tests%.lua:%d+: (.*)$")).to.equal("Unknown hint 'nonexistent'")
        end)
    end)

    retest.describe('memory', function()
        local RDRAM_SIZE <const> = 0x800000
        local TEST_ADDR_IB <const> = 0x100
        local TEST_ADDR_OOB <const> = RDRAM_SIZE + TEST_ADDR_IB

        local function write_unaligned_test_pattern()
            memory.writedword(TEST_ADDR_IB, 0x00010203)
            memory.writedword(TEST_ADDR_IB + 4, 0x04050607)
            memory.writedword(TEST_ADDR_IB + 8, 0x08090A0B)
        end

        retest.before(function()
            memory.writeqword(TEST_ADDR_IB, { 0xEEEEEEEE, 0xEEEEEEEE })
        end)

        retest.describe('readbyte', function()
            retest.it('roundtrip_works', function()
                memory.writebyte(TEST_ADDR_OOB, 0x80)
                retest.expect(memory.readbyte(TEST_ADDR_OOB)).to.equal(0x80)
                retest.expect(memory.readbyte(TEST_ADDR_IB)).to.equal(0x80)
            end)
            -- OOB case doesn't exist
        end)

        retest.describe('readbytesigned', function()
            retest.it('roundtrip_works', function()
                memory.writebyte(TEST_ADDR_OOB, 0x80)
                retest.expect(memory.readbytesigned(TEST_ADDR_OOB)).to.equal(-128)
                retest.expect(memory.readbytesigned(TEST_ADDR_IB)).to.equal(-128)
            end)
            -- OOB case doesn't exist
        end)

        retest.describe('readword', function()
            retest.it('roundtrip_works', function()
                memory.writeword(TEST_ADDR_OOB, 0xFFFF)
                retest.expect(memory.readword(TEST_ADDR_OOB)).to.equal(0xFFFF)
                retest.expect(memory.readword(TEST_ADDR_IB)).to.equal(0xFFFF)
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.readword(0x007FFFFD)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('writeword', function()
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.writeword(0x007FFFFD, 0)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readwordsigned', function()
            retest.it('roundtrip_works', function()
                memory.writeword(TEST_ADDR_OOB, 0xFFFF)
                retest.expect(memory.readwordsigned(TEST_ADDR_OOB)).to.equal(-1)
                retest.expect(memory.readwordsigned(TEST_ADDR_IB)).to.equal(-1)
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.readwordsigned(0x007FFFFD)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('writewordsigned', function()
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.writewordsigned(0x007FFFFD, 0)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readdword', function()
            retest.it('roundtrip_works', function()
                memory.writeword(TEST_ADDR_OOB, 0xFFFF)
                retest.expect(memory.readword(TEST_ADDR_OOB)).to.equal(0xFFFF)
                retest.expect(memory.readword(TEST_ADDR_IB)).to.equal(0xFFFF)
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.readdword(0x007FFFFD)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('writedword', function()
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.writedword(0x007FFFFD, 0)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readdwordsigned', function()
            retest.it('roundtrip_works', function()
                memory.writeword(TEST_ADDR_OOB, 0xFFFF)
                retest.expect(memory.readwordsigned(TEST_ADDR_OOB)).to.equal(-1)
                retest.expect(memory.readwordsigned(TEST_ADDR_IB)).to.equal(-1)
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.readdwordsigned(0x007FFFFD)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('writedwordsigned', function()
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.writedwordsigned(0x007FFFFD, 0)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readqword', function()
            retest.it('reads_in_legacy_order', function()
                memory.writedword(TEST_ADDR_IB, 0x89ABCDEF)
                memory.writedword(TEST_ADDR_IB + 4, 0x01234567)
                retest.expect(memory.readqword(TEST_ADDR_IB)).to.equal({ 0x01234567, 0x89ABCDEF })
            end)
            retest.it('reads_unaligned_bytes_in_legacy_order', function()
                write_unaligned_test_pattern()
                retest.expect(memory.readqword(TEST_ADDR_IB + 1)).to.equal({ 0x0B040506, 0x07000102 })
            end)
            retest.it('roundtrip_works', function()
                memory.writeqword(TEST_ADDR_OOB, { 0x80000000, 0x00000000 })
                retest.expect(memory.readqword(TEST_ADDR_OOB)).to.equal({ 0x80000000, 0 })
                retest.expect(memory.readqword(TEST_ADDR_IB)).to.equal({ 0x80000000, 0 })
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.readqword(0x007FFFF9)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readqword2', function()
            retest.it('reads_in_n64_word_order', function()
                memory.writedword(TEST_ADDR_IB, 0x89ABCDEF)
                memory.writedword(TEST_ADDR_IB + 4, 0x01234567)
                retest.expect(memory.readqword2(TEST_ADDR_OOB)).to.equal({ 0x89ABCDEF, 0x01234567 })
            end)
            retest.it('reads_unaligned_bytes_in_n64_order', function()
                write_unaligned_test_pattern()
                retest.expect(memory.readqword2(TEST_ADDR_IB + 1)).to.equal({ 0x01020304, 0x05060708 })
            end)
            retest.it('errors_on_oob', function()
                retest.expect(function() memory.readqword2(0x007FFFF9) end).to.fail()
            end)
        end)

        retest.describe('writeqword2', function()
            retest.it('writes_in_n64_word_order', function()
                memory.writeqword2(TEST_ADDR_OOB, { 0x89ABCDEF, 0x01234567 })
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0x89ABCDEF)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0x01234567)
            end)
            retest.it('writes_only_the_requested_unaligned_bytes', function()
                write_unaligned_test_pattern()
                memory.writeqword2(TEST_ADDR_IB + 1, { 0xA1A2A3A4, 0xA5A6A7A8 })
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0x00A1A2A3)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0xA4A5A6A7)
                retest.expect(memory.readdword(TEST_ADDR_IB + 8)).to.equal(0xA8090A0B)
            end)
            retest.it('errors_on_oob', function()
                retest.expect(function() memory.writeqword2(0x007FFFF9, { 0, 0 }) end).to.fail()
            end)
        end)

        retest.describe('readdouble', function()
            retest.it('reads_in_legacy_order', function()
                memory.writedword(TEST_ADDR_IB, 0x3FF80000)
                memory.writedword(TEST_ADDR_IB + 4, 0)
                retest.expect(memory.doubletoint(memory.readdouble(TEST_ADDR_IB))).to.equal({ 0, 0x3FF80000 })
            end)
        end)

        retest.describe('readdouble2', function()
            retest.it('reads_in_n64_word_order', function()
                memory.writedword(TEST_ADDR_IB, 0x3FF80000)
                memory.writedword(TEST_ADDR_IB + 4, 0)
                retest.expect(memory.readdouble2(TEST_ADDR_IB)).to.equal(1.5)
            end)
            retest.it('reads_unaligned_bytes_in_n64_order', function()
                memory.writedword(TEST_ADDR_IB, 0x00BFF800)
                memory.writedword(TEST_ADDR_IB + 4, 0)
                memory.writedword(TEST_ADDR_IB + 8, 0x00090A0B)
                retest.expect(memory.readdouble2(TEST_ADDR_IB + 1)).to.equal(-1.5)
            end)
            retest.it('errors_on_oob', function()
                retest.expect(function() memory.readdouble2(0x007FFFF9) end).to.fail()
            end)
        end)

        retest.describe('writedouble', function()
            retest.it('writes_in_legacy_order', function()
                memory.writedouble(TEST_ADDR_IB, 1.5)
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0x3FF80000)
            end)
        end)

        retest.describe('writedouble2', function()
            retest.it('writes_in_n64_word_order', function()
                memory.writedouble2(TEST_ADDR_IB, -1.5)
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0xBFF80000)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0)
            end)
            retest.it('writes_only_the_requested_unaligned_bytes', function()
                write_unaligned_test_pattern()
                memory.writedouble2(TEST_ADDR_IB + 1, -1.5)
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0x00BFF800)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0)
                retest.expect(memory.readdword(TEST_ADDR_IB + 8)).to.equal(0x00090A0B)
            end)
            retest.it('errors_on_oob', function()
                retest.expect(function() memory.writedouble2(0x007FFFF9, 1.5) end).to.fail()
            end)
        end)

        retest.describe('writeqword', function()
            retest.it('writes_in_legacy_order', function()
                memory.writeqword(TEST_ADDR_IB, { 0x89ABCDEF, 0x01234567 })
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0x01234567)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0x89ABCDEF)
            end)
            retest.it('writes_unaligned_bytes_in_legacy_order', function()
                write_unaligned_test_pattern()
                memory.writeqword(TEST_ADDR_IB + 1, { 0xA1A2A3A4, 0xA5A6A7A8 })
                retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0xA6A7A803)
                retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0xA2A3A4A5)
                retest.expect(memory.readdword(TEST_ADDR_IB + 8)).to.equal(0x08090AA1)
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.writeqword(0x007FFFF9, { 0, 0 })
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readqwordsigned', function()
            retest.it('reads_in_legacy_order', function()
                memory.writedword(TEST_ADDR_IB, 0x89ABCDEF)
                memory.writedword(TEST_ADDR_IB + 4, 0x01234567)
                retest.expect(memory.readqwordsigned(TEST_ADDR_IB)).to.equal({ 0x01234567, 0x89ABCDEF })
            end)
            retest.it('reads_unaligned_bytes_in_legacy_order', function()
                write_unaligned_test_pattern()
                retest.expect(memory.readqwordsigned(TEST_ADDR_IB + 1)).to.equal({ 0x0B040506, 0x07000102 })
            end)
            retest.it('roundtrip_works', function()
                memory.writeqword(TEST_ADDR_OOB, { 0x80000000, 0x00000000 })
                -- NOTE: This behavior is inconsistent with what you'd expect. We're intentionally testing for the compat-preserving case.
                local v = memory.readqwordsigned(TEST_ADDR_OOB)
                retest.expect(v[1]).to.equal(2147483648)
                retest.expect(v[2]).to.equal(0)
            end)
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.readqwordsigned(0x007FFFF9)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('writedwordsigned', function()
            retest.it('errors_on_oob', function()
                local func = function()
                    memory.writedwordsigned(0x007FFFFD, 0)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('readsize', function()
            retest.it('reads_qwords_in_legacy_order', function()
                memory.writedword(TEST_ADDR_IB, 0x89ABCDEF)
                memory.writedword(TEST_ADDR_IB + 4, 0x01234567)
                for _, size in ipairs({ 8, -8 }) do
                    retest.expect(memory.readsize(TEST_ADDR_IB, size)).to.equal({ 0x01234567, 0x89ABCDEF })
                end
            end)
            retest.it('reads_unaligned_qwords_in_legacy_order', function()
                write_unaligned_test_pattern()
                for _, size in ipairs({ 8, -8 }) do
                    retest.expect(memory.readsize(TEST_ADDR_IB + 1, size)).to.equal({ 0x0B040506, 0x07000102 })
                end
            end)
            retest.it('roundtrip_works_1', function()
                memory.writesize(TEST_ADDR_OOB, 1, 0x80)
                retest.expect(memory.readsize(TEST_ADDR_OOB, 1)).to.equal(0x80)
                retest.expect(memory.readsize(TEST_ADDR_IB, 1)).to.equal(0x80)
            end)
            retest.it('roundtrip_works_-1', function()
                memory.writesize(TEST_ADDR_OOB, -1, 0x80)
                retest.expect(memory.readsize(TEST_ADDR_OOB, -1)).to.equal(-128)
                retest.expect(memory.readsize(TEST_ADDR_IB, -1)).to.equal(-128)
            end)
            retest.it('roundtrip_works_2', function()
                memory.writesize(TEST_ADDR_OOB, 2, 0xFFFF)
                retest.expect(memory.readsize(TEST_ADDR_OOB, 2)).to.equal(0xFFFF)
                retest.expect(memory.readsize(TEST_ADDR_IB, 2)).to.equal(0xFFFF)
            end)
            retest.it('roundtrip_works_-2', function()
                memory.writesize(TEST_ADDR_OOB, -2, 0xFFFF)
                retest.expect(memory.readsize(TEST_ADDR_OOB, -2)).to.equal(-1)
                retest.expect(memory.readsize(TEST_ADDR_IB, -2)).to.equal(-1)
            end)
            retest.it('roundtrip_works_4', function()
                memory.writesize(TEST_ADDR_OOB, 4, 0xFFFFFFFF)
                retest.expect(memory.readsize(TEST_ADDR_OOB, 4)).to.equal(0xFFFFFFFF)
                retest.expect(memory.readsize(TEST_ADDR_IB, 4)).to.equal(0xFFFFFFFF)
            end)
            retest.it('roundtrip_works_-4', function()
                memory.writesize(TEST_ADDR_OOB, -4, 0xFFFFFFFF)
                retest.expect(memory.readsize(TEST_ADDR_OOB, -4)).to.equal(-1)
                retest.expect(memory.readsize(TEST_ADDR_IB, -4)).to.equal(-1)
            end)
            retest.it('roundtrip_works_8', function()
                memory.writesize(TEST_ADDR_OOB, 8, { 0x80000000, 0x00000000 })
                local v = memory.readsize(TEST_ADDR_OOB, 8)
                retest.expect(v[1]).to.equal(0x80000000)
                retest.expect(v[2]).to.equal(0x00000000)
                v = memory.readsize(TEST_ADDR_IB, 8)
                retest.expect(v[1]).to.equal(0x80000000)
                retest.expect(v[2]).to.equal(0x00000000)
            end)
            retest.it('roundtrip_works_-8', function()
                memory.writesize(TEST_ADDR_OOB, -8, { 0x80000000, 0x00000000 })
                local v = memory.readsize(TEST_ADDR_OOB, -8)
                retest.expect(v[1]).to.equal(2147483648)
                retest.expect(v[2]).to.equal(0)
                v = memory.readsize(TEST_ADDR_IB, -8)
                retest.expect(v[1]).to.equal(2147483648)
                retest.expect(v[2]).to.equal(0)
            end)
            retest.it('errors_on_oob_2', function()
                local func = function()
                    memory.readsize(0x007FFFFD, 2)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_-2', function()
                local func = function()
                    memory.readsize(0x007FFFFD, -2)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_4', function()
                local func = function()
                    memory.readsize(0x007FFFFD, 4)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_-4', function()
                local func = function()
                    memory.readsize(0x007FFFFD, -4)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_8', function()
                local func = function()
                    memory.readsize(0x007FFFF9, 8)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_-8', function()
                local func = function()
                    memory.readsize(0x007FFFF9, -8)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('writesize', function()
            retest.it('writes_qwords_in_legacy_order', function()
                for _, size in ipairs({ 8, -8 }) do
                    memory.writedword(TEST_ADDR_IB, 0x89ABCDEF)
                    memory.writedword(TEST_ADDR_IB + 4, 0x01234567)
                    memory.writesize(TEST_ADDR_IB, size, { 0x89ABCDEF, 0x01234567 })
                    retest.expect(memory.readdword(TEST_ADDR_IB)).to.equal(0x01234567)
                    retest.expect(memory.readdword(TEST_ADDR_IB + 4)).to.equal(0x89ABCDEF)
                end
            end)
            retest.it('errors_on_oob_2', function()
                local func = function()
                    memory.writesize(0x007FFFFD, 2)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_-2', function()
                local func = function()
                    memory.writesize(0x007FFFFD, -2)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_4', function()
                local func = function()
                    memory.writesize(0x007FFFFD, 4)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_-4', function()
                local func = function()
                    memory.writesize(0x007FFFFD, -4)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_8', function()
                local func = function()
                    memory.writesize(0x007FFFF9, 8)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_on_oob_-8', function()
                local func = function()
                    memory.writesize(0x007FFFF9, -8)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('recompilenow', function()
            retest.it('forwarded_to_recompile', function()
                retest.expect(memory.recompilenow).to.equal(memory.recompile)
            end)
        end)
        retest.describe('recompilenext', function()
            retest.it('forwarded_to_recompile', function()
                retest.expect(memory.recompilenext).to.equal(memory.recompile)
            end)
        end)
    end)

    retest.describe('wgui', function()
        local VALID_IMAGE = cpath .. "image.png"
        local NONEXISTENT_IMAGE = cpath .. "nonexistent.png"
        local OUTPUT_IMAGE_PNG = cpath .. "output.png"

        retest.describe('loadimage', function()
            retest.it('loads_valid_image', function()
                local idx = wgui.loadimage(VALID_IMAGE)
                retest.expect(idx).to.be.a('number')
            end)
            retest.it('errors_loading_nonexistent_image', function()
                local func = function()
                    wgui.loadimage(NONEXISTENT_IMAGE)
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('saveimage', function()
            retest.it('saves_loaded_image', function()
                local idx = wgui.loadimage(VALID_IMAGE)
                local result = wgui.saveimage(idx, OUTPUT_IMAGE_PNG)
                retest.expect(result).to.equal(true)
            end)
            retest.it('errors_saving_non_loaded_image', function()
                local func = function()
                    wgui.saveimage(9999, OUTPUT_IMAGE_PNG)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_saving_unsupported_format', function()
                local idx = wgui.loadimage(VALID_IMAGE)
                local result = wgui.saveimage(idx, cpath .. "output_image.abcdefxyz")
                retest.expect(result).to.equal(false)
            end)
        end)
    end)

    retest.describe('painter', function()
        local VALID_IMAGE = cpath .. "image.png"
        local NONEXISTENT_IMAGE = cpath .. "nonexistent.png"

        retest.it('returns_a_caret_position_for_empty_text', function()
            local style = { size = 14 }
            local position = painter.hittest_text_index("", 1, style)
            retest.expect(position.x).to.equal(0)
            retest.expect(position.y).to.equal(0)
            retest.expect(position.line).to.equal(1)

            local centered = painter.hittest_text_index("", 1, style, { w = 100, h = 40, align_x = "center", fit = true })
            retest.expect(centered.x).to.equal(50)
        end)

        retest.it('hit_tests_empty_text_at_the_first_insertion_index', function()
            local hit = painter.hittest_text_position("", -1, 0, { size = 14 }, { w = 100, h = 40 })
            retest.expect(hit.index).to.equal(1)
            retest.expect(hit.line).to.equal(1)
            retest.expect(hit.inside).to.equal(false)
        end)

        retest.it('rejects_invalid_nine_slice_options', function()
            local source = painter.new_image(32, 32)
            local target = painter.new_image(32, 32)

            retest.expect(function()
                target:paint(function(p)
                    p:image(source, { x = 0, y = 0, w = 32, h = 32 }, {
                        center = { x = 15, y = 15, w = 2, h = 2 },
                    })
                end)
            end).to.fail()
            retest.expect(function()
                target:paint(function(p)
                    p:image(source, { x = 0, y = 0, w = 32, h = 32 }, {
                        source = { x = 0, y = 0, w = 32, h = 32 },
                        center = { x = 31, y = 31, w = 2, h = 2 },
                    })
                end)
            end).to.fail()

            target:close()
            source:close()
        end)

        retest.it('rejects_invalid_image_sizes', function()
            retest.expect(function() painter.new_image(0, 1) end).to.fail()
            retest.expect(function() painter.new_image(1, -1) end).to.fail()
        end)

        retest.it('restores_the_painter_after_a_non_string_error', function()
            local image = painter.new_image(4, 4)
            local marker = {}
            local ok, err = pcall(function()
                image:paint(function() error(marker) end)
            end)
            retest.expect(ok).to.equal(false)
            retest.expect(rawequal(err, marker)).to.equal(true)
            image:paint(function(p) retest.expect(painter.current() == p).to.equal(true) end)
            image:close()
        end)

        retest.it('rejects_userdata_points', function()
            local image = painter.new_image(4, 4)
            image:paint(function(p)
                retest.expect(function() p:polyline(image) end).to.fail()
                retest.expect(function() p:polygon(image) end).to.fail()
            end)
            image:close()
        end)

        retest.it('invalidates_callback_scoped_painters', function()
            local image = painter.new_image(1, 1)
            local retained
            image:paint(function(p) retained = p end)
            retest.expect(function() retained:clear({ r = 0, g = 0, b = 0 }) end).to.fail()
            image:close()
        end)

        retest.it('loads_images_from_disk', function()
            local image, message = painter.load_image(VALID_IMAGE)
            retest.expect(message).to.equal(nil)
            image = assert(image)
            retest.expect(image.w > 0).to.equal(true)
            retest.expect(image.h > 0).to.equal(true)
            image:close()
        end)

        retest.it('returns_a_message_when_loading_fails', function()
            local image, message = painter.load_image(NONEXISTENT_IMAGE)
            retest.expect(image).to.equal(nil)
            retest.expect(type(message)).to.equal("string")
            retest.expect(#message > 0).to.equal(true)
        end)
    end)

    retest.describe('trust', function()
        local function print_test_wrapper(func)
            __prev_print = print
            local printed_str = ""
            print = function(str) printed_str = printed_str .. tostring(str) .. "\n" end

            func()

            print = __prev_print
            retest.expect(printed_str:find("malicious") ~= nil).to.equal(true)
        end
        local function print_suppression_wrapper_begin()
            __prev_print = print
            print = function() end
        end
        local function print_suppression_wrapper_end()
            print = __prev_print
        end

        retest.describe('os.execute', function()
            retest.it('returns_correct_values_in_untrusted_environment', function()
                print_suppression_wrapper_begin()
                local suc, exitcode, code = os.execute("start calc.exe")
                print_suppression_wrapper_end()

                retest.expect(suc).to.equal(false)
                retest.expect(exitcode).to.equal(nil)
                retest.expect(code).to.equal(nil)
            end)
            retest.it('prints_warning_message_in_untrusted_environment', function()
                print_test_wrapper(function()
                    os.execute("start calc.exe")
                end)
            end)
        end)
        retest.describe('io.popen', function()
            retest.it('returns_correct_values_in_untrusted_environment', function()
                print_suppression_wrapper_begin()
                local file, err = io.popen("start calc.exe")
                print_suppression_wrapper_end()

                retest.expect(file).to.equal(nil)
                retest.expect(err).to.equal(nil)
            end)
            retest.it('prints_warning_message_in_untrusted_environment', function()
                print_test_wrapper(function()
                    local file, err = io.popen("start calc.exe")
                end)
            end)
        end)
        retest.describe('os.remove', function()
            retest.it('returns_correct_values_in_untrusted_environment', function()
                print_suppression_wrapper_begin()
                local suc, err = os.remove("a.txt")
                print_suppression_wrapper_end()

                retest.expect(suc).to.equal(false)
                retest.expect(err).to.equal(nil)
            end)
            retest.it('prints_warning_message_in_untrusted_environment', function()
                print_test_wrapper(function()
                    local suc, err = os.remove("a.txt")
                end)
            end)
        end)
        retest.describe('os.rename', function()
            retest.it('returns_correct_values_in_untrusted_environment', function()
                print_suppression_wrapper_begin()
                local suc, err = os.rename("a.txt", "b.txt")
                print_suppression_wrapper_end()

                retest.expect(suc).to.equal(false)
                retest.expect(err).to.equal(nil)
            end)
            retest.it('prints_warning_message_in_untrusted_environment', function()
                print_test_wrapper(function()
                    local suc, err = os.rename("a.txt", "b.txt")
                end)
            end)
        end)
        retest.describe('package.loadlib', function()
            retest.it('returns_correct_values_in_untrusted_environment', function()
                print_suppression_wrapper_begin()
                local lib = package.loadlib(testlib_dll_path, "luaopen_testlib")
                print_suppression_wrapper_end()

                retest.expect(lib).to.equal(nil)
            end)
            retest.it('prints_warning_message_in_untrusted_environment', function()
                print_test_wrapper(function()
                    local lib = package.loadlib(testlib_dll_path, "luaopen_testlib")
                end)
            end)
        end)
        -- retest.describe('require', function()
        --     retest.it('returns_correct_values_in_untrusted_environment', function()
        --         print_suppression_wrapper_begin()
        --         local lib = require("socket.core")
        --         print_suppression_wrapper_end()

        --         retest.expect(lib).to.equal(nil)
        --     end)
        --     retest.it('prints_warning_message_in_untrusted_environment', function()
        --         print_test_wrapper(function()
        --             local lib = require("socket.core")
        --         end)
        --     end)
        -- end)
    end)

    retest.describe('movie', function()
        retest.describe('play', function()
            retest.it('returns_ok_result_with_non_nil_path', function()
                local result = movie.play("i_dont_exist_but_whatever.m64")
                retest.expect(result).to.equal(Mupen.result.res_ok)
            end)
            retest.it('returns_bad_file_result_with_nil_path', function()
                local result = movie.play(nil)
                retest.expect(result).to.equal(Mupen.result.vcr_bad_file)
            end)
        end)
        retest.describe('stop', function()
            retest.it('returns_anything', function()
                local result = movie.stop()
                retest.expect(result).to.exist()
            end)
        end)
    end)

    retest.describe('input', function()
        retest.describe('get_key_name_text', function()
            -- NOTE: This test only works on an en-us locale.
            retest.it('returns_correct_value', function()
                retest.expect(input.get_key_name_text(Mupen.VKeycodes.VK_1)).to.equal("1")
                retest.expect(input.get_key_name_text(Mupen.VKeycodes.VK_RETURN)).to.equal("Enter")
                retest.expect(input.get_key_name_text(Mupen.VKeycodes.VK_SPACE)).to.equal("Space")
                retest.expect(input.get_key_name_text(Mupen.VKeycodes.VK_DOWN)).to.equal("Down")
                retest.expect(input.get_key_name_text(Mupen.VKeycodes.VK_W)).to.equal("W")
            end)
        end)
    end)

    retest.describe('actions', function()
        retest.describe('add', function()
            retest.it('registers_distinct_legacy_paths', function()
                local paths = {
                    "Legacy Test > Tools --- > Value +1",
                    "Legacy Test > Tools --- > Value -1",
                    "Legacy Test > Tools --- > Value +2",
                    "Legacy Test > Tools --- > Value & 1",
                    "Legacy Test > Tools --- > Café",
                    "Legacy Test > Tools --- > # Hidden ---",
                }
                for _, path in ipairs(paths) do
                    retest.expect(action.add({ path = path })).to.equal(true)
                end
                retest.expect(action.add({ path = paths[1] })).to.equal(false)
                retest.expect(action.get_actions_matching_filter("Legacy Test > Tools --- > *")).to.equal(paths)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)

            retest.it('errors_when_params_are_nil', function()
                local func = function()
                    action.add(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_false_when_params_are_not_table', function()
                local func = function()
                    action.add(4)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_missing', function()
                local func = function()
                    action.add({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_false_when_path_malformed', function()
                local result = action.add({
                    path = "test",
                })
                retest.expect(result).to.equal(false)
            end)
            retest.it('returns_true_when_params_valid', function()
                local result = action.add({
                    path = "test.something",
                })
                retest.expect(result).to.equal(true)
            end)
            retest.it('rejects_inline_presentation_flags_in_modern_ids', function()
                for _, path in ipairs({ "test.#something", "test.something---" }) do
                    retest.expect(function() action.add({ path = path }) end).to.fail()
                end
            end)
            retest.it('errors_when_params_malformed', function()
                local func = function()
                    action.add({
                        path = "test.something",
                        params = "not_a_table",
                    })
                end
                retest.expect(func).to.fail()
            end)
            retest.it('fails_if_action_already_exists', function()
                action.add({
                    path = "test.something",
                })

                local result = action.add({
                    path = "test.something",
                })

                retest.expect(result).to.equal(false)
            end)
            retest.it('fails_if_causes_action_to_have_child', function()
                local result = action.add({
                    path = "test.a",
                })

                retest.expect(result).to.equal(true)

                result = action.add({
                    path = "test.a.b",
                })

                retest.expect(result).to.equal(false)

                action.remove("test.*")

                local result = action.add({
                    path = "test.a.b",
                })

                retest.expect(result).to.equal(true)

                result = action.add({
                    path = "test.a.b.c.d",
                })

                retest.expect(result).to.equal(false)
            end)
        end)
        retest.describe('remove', function()
            retest.it('returns_legacy_paths_when_removing_a_subtree', function()
                local paths = { "Legacy Test > Group > One", "Legacy Test > Group > Two ---" }
                for _, path in ipairs(paths) do
                    retest.expect(action.add({ path = path })).to.equal(true)
                end
                retest.expect(action.remove("Legacy Test > Group > *")).to.equal(paths)
                retest.expect(action.get_actions_matching_filter("Legacy Test > Group > *")).to.equal({})
                retest.expect(action.remove(paths[1])).to.equal({})
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)

            retest.it('errors_when_filter_is_nil', function()
                local func = function()
                    action.remove(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_matched_actions_correctly', function()
                local actions = {
                    "test.1",
                    "test.2.a",
                    "test.3",
                    "test.4.b.c",
                }

                for _, value in pairs(actions) do
                    action.add({
                        path = value,
                    })
                end

                local result = action.remove("test.*")

                retest.expect(result).to.equal(actions)
            end)
            retest.it('doesnt_crash_when_action_is_removed_twice', function()
                for i = 1, 2, 1 do
                    action.add({
                        path = "test.something",
                    })
                    retest.expect(action.remove("test.something")).to.equal({ "test.something" })
                end
                -- Can't test for crashes in Lua, so this is just a smoke test.
                retest.expect(true).to.be.truthy()
            end)
        end)

        retest.describe('associate_hotkey', function()
            retest.it('associates_a_hotkey_with_a_legacy_path', function()
                local path = "Legacy Test > Hotkey ---"
                retest.expect(action.add({ path = path })).to.equal(true)
                retest.expect(action.associate_hotkey(path, {
                    trigger = { type = "none" },
                }, true)).to.equal(true)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)

            retest.it('errors_when_path_is_nil', function()
                local func = function()
                    action.associate_hotkey(nil, {})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_is_not_string', function()
                local func = function()
                    action.associate_hotkey({}, {})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_hotkey_is_nil', function()
                local func = function()
                    action.add({
                        path = "test.something",
                    })
                    action.associate_hotkey("test.something", nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_hotkey_is_not_table', function()
                local func = function()
                    action.add({
                        path = "test.something",
                    })
                    action.associate_hotkey("test.something", 5)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_overwrite_existing_is_not_boolean', function()
                local func = function()
                    action.add({
                        path = "test.something",
                    })
                    action.associate_hotkey("test.something", 5, 5)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_false_when_action_doesnt_exist', function()
                local result = action.associate_hotkey("test.something", {
                    trigger = { type = "none" },
                })
                retest.expect(result).to.equal(false)
            end)
            retest.it('rejects_wildcards_in_action_ids', function()
                retest.expect(function()
                    action.associate_hotkey("test.*", { trigger = { type = "none" } })
                end).to.fail()
            end)
            retest.it('errors_when_trigger_is_missing', function()
                action.add({
                    path = "test.something",
                })
                local func = function()
                    action.associate_hotkey("test.something", {})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('works_with_legacy_key', function()
                action.add({
                    path = "test.something",
                })
                local result = action.associate_hotkey("test.something", {
                    key = Mupen.VKeycodes.VK_F1,
                    alt = true,
                }, true)
                retest.expect(result).to.be.truthy()
            end)
            retest.it('errors_when_key_and_trigger_are_both_present', function()
                action.add({
                    path = "test.something",
                })
                local func = function()
                    action.associate_hotkey("test.something", {
                        key = Mupen.VKeycodes.VK_F1,
                        trigger = {
                            type = "keycode",
                            value = Mupen.keycode.SDLK_F1,
                        },
                    })
                end
                retest.expect(func).to.fail()
            end)
            retest.it('works_with_keycode_trigger', function()
                action.add({
                    path = "test.something",
                })
                local result = action.associate_hotkey("test.something", {
                    trigger = {
                        type = "keycode",
                        value = Mupen.keycode.SDLK_F1,
                    },
                    alt = true,
                }, true)
                retest.expect(result).to.be.truthy()
            end)
            retest.it('works_with_mousebutton_trigger', function()
                action.add({
                    path = "test.something",
                })
                local result = action.associate_hotkey("test.something", {
                    trigger = {
                        type = "mousebutton",
                        value = Mupen.mousebutton.SDL_BUTTON_X1MASK,
                    },
                }, true)
                retest.expect(result).to.be.truthy()
            end)
            retest.it('works_with_no_trigger', function()
                action.add({
                    path = "test.something",
                })
                local result = action.associate_hotkey("test.something", {
                    trigger = { type = "none" },
                }, true)
                retest.expect(result).to.be.truthy()
            end)
        end)

        retest.describe('batch_work', function()
            retest.it('doesnt_error', function()
                action.begin_batch_work()
                action.end_batch_work()
            end)
        end)

        retest.describe('callback_notifications', function()
            local ACTIONS_FILTER = "test.callback-stack.*"
            local ACTION_PATH_PREFIX = "test.callback-stack.item-"

            retest.after(function()
                action.remove(ACTIONS_FILTER)
            end)

            retest.it('many_action_notifications_dont_crash', function()
                action.remove(ACTIONS_FILTER)

                for i = 1, 40 do
                    local item = i
                    retest.expect(action.add({
                        path = ACTION_PATH_PREFIX .. item,
                        get_display_name = function() return "Item " .. item end,
                        get_enabled = function() error("intentional get_enabled error") end,
                        get_active = function() return {} end,
                    })).to.equal(true)
                end

                action.notify_display_name_changed(ACTIONS_FILTER)
                action.notify_enabled_changed(ACTIONS_FILTER)
                action.notify_active_changed(ACTIONS_FILTER)

                retest.expect(true).to.equal(true)
            end)
        end)

        retest.describe('notify_enabled_changed', function()
            retest.it('refreshes_enabled_state_for_legacy_filter', function()
                local enabled = true
                local path = "Legacy Test > State > Enabled"
                retest.expect(action.add({ path = path, get_enabled = function() return enabled end })).to.equal(true)
                retest.expect(action.get_enabled(path)).to.equal(true)
                enabled = false
                action.notify_enabled_changed("Legacy Test > State > *")
                retest.expect(action.get_enabled(path)).to.equal(false)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_filter_is_nil', function()
                local func = function()
                    action.notify_enabled_changed(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_filter_is_not_string', function()
                local func = function()
                    action.notify_enabled_changed({})
                end
                retest.expect(func).to.fail()
            end)
            -- A test like "calls_callback_on_affected_actions" is not applicable because we can't know when the callback will be called.
        end)

        retest.describe('notify_active_changed', function()
            retest.it('refreshes_active_state_for_legacy_filter', function()
                local active = false
                local path = "Legacy Test > State > Active"
                retest.expect(action.add({ path = path, get_active = function() return active end })).to.equal(true)
                retest.expect(action.get_active(path)).to.equal(false)
                active = true
                action.notify_active_changed("Legacy Test > State > *")
                retest.expect(action.get_active(path)).to.equal(true)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_filter_is_nil', function()
                local func = function()
                    action.notify_active_changed(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_filter_is_not_string', function()
                local func = function()
                    action.notify_active_changed({})
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('notify_display_name_changed', function()
            retest.it('refreshes_display_name_for_legacy_filter', function()
                local name = "Before"
                local path = "Legacy Test > Names > Item"
                retest.expect(action.add({ path = path, get_display_name = function() return name end })).to.equal(true)
                retest.expect(action.get_display_name(path)).to.equal("Before")
                name = "After"
                action.notify_display_name_changed("Legacy Test > Names > *")
                retest.expect(action.get_display_name(path)).to.equal("After")
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_filter_is_nil', function()
                local func = function()
                    action.notify_display_name_changed(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_filter_is_not_string', function()
                local func = function()
                    action.notify_display_name_changed({})
                end
                retest.expect(func).to.fail()
            end)
        end)

        retest.describe('set_presentation_parameters', function()
            local function expect_presentation(path, has_separator, menu_hidden)
                local params = action.get_presentation_parameters(path)
                retest.expect(params.has_separator).to.equal(has_separator)
                retest.expect(params.menu_hidden).to.equal(menu_hidden)
            end
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)

            retest.it('defaults_to_no_separator_and_visible', function()
                action.add({ path = "test.defaults.item" })
                expect_presentation("test.defaults.item", false, false)
                expect_presentation("test.defaults", false, false)
                expect_presentation("test.nothing", false, false)
            end)
            retest.it('reads_parameters_passed_to_add', function()
                action.add({ path = "test.added", has_separator = true, menu_hidden = true })
                expect_presentation("test.added", true, true)
            end)
            retest.it('sets_action_parameters', function()
                action.add({ path = "test.item" })
                action.set_presentation_parameters("test.item", { has_separator = true, menu_hidden = true })
                expect_presentation("test.item", true, true)
            end)
            retest.it('replaces_all_previous_parameters', function()
                action.add({ path = "test.replaced", has_separator = true })
                action.set_presentation_parameters("test.replaced", { menu_hidden = true })
                expect_presentation("test.replaced", false, true)
                action.set_presentation_parameters("test.replaced", {})
                expect_presentation("test.replaced", false, false)
            end)
            retest.it('sets_parent_parameters_without_changing_its_children', function()
                action.add({ path = "test.parent.item" })
                action.set_presentation_parameters("test.parent", { has_separator = true })
                expect_presentation("test.parent", true, false)
                expect_presentation("test.parent.item", false, false)
                action.set_presentation_parameters("test.parent", { menu_hidden = true })
                expect_presentation("test.parent", false, true)
                expect_presentation("test.parent.item", false, false)
            end)
            retest.it('keeps_parameters_set_before_the_action_has_children', function()
                action.set_presentation_parameters("test.later", { has_separator = true })
                action.add({ path = "test.later.item" })
                expect_presentation("test.later", true, false)
            end)
            retest.it('keeps_parent_parameters_while_it_has_children', function()
                action.add({ path = "test.kept.first" })
                action.add({ path = "test.kept.second" })
                action.set_presentation_parameters("test.kept", { has_separator = true })
                action.remove("test.kept.first")
                expect_presentation("test.kept", true, false)
            end)
            retest.it('forgets_parent_parameters_once_its_children_are_removed', function()
                action.add({ path = "test.forgotten.item" })
                action.set_presentation_parameters("test.forgotten", { has_separator = true })
                action.remove("test.forgotten.*")
                action.add({ path = "test.forgotten.item" })
                expect_presentation("test.forgotten", false, false)
            end)
            retest.it('accepts_legacy_paths', function()
                -- Legacy IDs include the suffixes, so the parent has to be named as the child's path names it.
                local item = "Legacy Test > Presentation --- > Item"
                action.add({ path = item })
                expect_presentation("Legacy Test > Presentation ---", true, false)
                action.set_presentation_parameters("Legacy Test > Presentation ---", { menu_hidden = true })
                expect_presentation("Legacy Test > Presentation ---", false, true)
                action.set_presentation_parameters(item, { has_separator = true })
                expect_presentation(item, true, false)
            end)
            retest.it('errors_when_path_is_nil', function()
                retest.expect(function() action.set_presentation_parameters(nil, {}) end).to.fail()
                retest.expect(function() action.get_presentation_parameters(nil) end).to.fail()
            end)
            retest.it('errors_when_path_is_a_filter', function()
                retest.expect(function() action.set_presentation_parameters("test.*", {}) end).to.fail()
                retest.expect(function() action.get_presentation_parameters("test.*") end).to.fail()
            end)
            retest.it('errors_when_params_are_not_a_table', function()
                retest.expect(function() action.set_presentation_parameters("test.item") end).to.fail()
                retest.expect(function() action.set_presentation_parameters("test.item", true) end).to.fail()
            end)
        end)

        retest.describe('get_display_name', function()
            retest.it('uses_legacy_labels_and_ignores_presentation_markers', function()
                local path = "Legacy Test > Menu --- > # Special +1 ---"
                retest.expect(action.add({ path = path })).to.equal(true)
                retest.expect(action.get_display_name(path)).to.equal("Special +1")
                retest.expect(action.get_display_name("Legacy Test > Menu ---")).to.equal("Menu")
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_filter_is_nil', function()
                local func = function()
                    action.get_display_name(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_filter_is_not_string', function()
                local func = function()
                    action.get_display_name({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_correct_name_when_no_action_matched', function()
                local name = action.get_display_name("test.something")
                retest.expect(name).to.equal("something")
            end)
            retest.it('returns_correct_name_when_action_matched', function()
                action.add({
                    path = "test.something",
                })
                local name = action.get_display_name("test.something")
                retest.expect(name).to.equal("something")
            end)
            retest.it('derives_name_from_id_when_presentation_flags_are_set', function()
                retest.expect(action.add({
                    path = "test.something",
                    has_separator = true,
                    menu_hidden = true,
                })).to.equal(true)
                local name = action.get_display_name("test.something")
                retest.expect(name).to.equal("something")
            end)
            retest.it('uses_display_name', function()
                action.add({
                    path = "test.something",
                    get_display_name = function()
                        return "Hi!"
                    end
                })
                local name = action.get_display_name("test.something")
                retest.expect(name).to.equal("Hi!")
            end)
            retest.it('falls_back_to_the_path_name_for_non_string_display_name', function()
                action.add({
                    path = "test.bad-display-name",
                    get_display_name = function() return {} end,
                })
                local name = action.get_display_name("test.bad-display-name")
                retest.expect(name).to.equal("bad-display-name")
            end)
            retest.it('doesnt_use_display_name_when_ignore_override_true', function()
                action.add({
                    path = "test.something",
                    get_display_name = function()
                        return "Hi!"
                    end
                })
                local name = action.get_display_name("test.something", true)
                retest.expect(name).to.equal("something")
            end)
        end)

        retest.describe('get_enabled', function()
            retest.it('reads_enabled_state_using_a_legacy_path', function()
                local path = "Legacy Test > Enabled?"
                retest.expect(action.add({ path = path, get_enabled = function() return false end })).to.equal(true)
                retest.expect(action.get_enabled(path)).to.equal(false)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_path_is_nil', function()
                local func = function()
                    action.get_enabled(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_is_table', function()
                local func = function()
                    action.get_enabled({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_false_when_action_doesnt_exist', function()
                local result = action.get_enabled("test.something")
                retest.expect(result).to.equal(false)
            end)
            retest.it('returns_enabled_state', function()
                action.add({
                    path = "test.a",
                    get_enabled = function()
                        return true
                    end
                })
                action.add({
                    path = "test.b",
                    get_enabled = function()
                        return false
                    end
                })
                retest.expect(action.get_enabled("test.a")).to.equal(true)
                retest.expect(action.get_enabled("test.b")).to.equal(false)
            end)
        end)

        retest.describe('get_active', function()
            retest.it('reads_active_state_using_a_legacy_path', function()
                local path = "Legacy Test > Active?"
                retest.expect(action.add({ path = path, get_active = function() return true end })).to.equal(true)
                retest.expect(action.get_active(path)).to.equal(true)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_path_is_nil', function()
                local func = function()
                    action.get_active(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_is_table', function()
                local func = function()
                    action.get_active({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_false_when_action_doesnt_exist', function()
                local result = action.get_active("test.something")
                retest.expect(result).to.equal(false)
            end)
            retest.it('returns_active_state', function()
                action.add({
                    path = "test.a",
                    get_active = function()
                        return true
                    end
                })
                action.add({
                    path = "test.b",
                    get_active = function()
                        return false
                    end
                })
                retest.expect(action.get_active("test.a")).to.equal(true)
                retest.expect(action.get_active("test.b")).to.equal(false)
            end)
        end)

        retest.describe('get_activatability', function()
            retest.it('reads_activatability_using_a_legacy_path', function()
                local path = "Legacy Test > Active?"
                retest.expect(action.add({ path = path, get_active = function() return true end })).to.equal(true)
                retest.expect(action.get_activatability(path)).to.equal(true)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_path_is_nil', function()
                local func = function()
                    action.get_activatability(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_is_table', function()
                local func = function()
                    action.get_activatability({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_false_when_action_doesnt_exist', function()
                local result = action.get_activatability("test.something")
                retest.expect(result).to.equal(false)
            end)
            retest.it('returns_true_when_get_active_callback_present', function()
                action.add({
                    path = "test.something",
                    get_active = function()
                        return true
                    end
                })
                local result = action.get_activatability("test.something")
                retest.expect(result).to.equal(true)
            end)
            retest.it('returns_false_when_get_active_callback_absent', function()
                action.add({
                    path = "test.something",
                })
                local result = action.get_activatability("test.something")
                retest.expect(result).to.equal(false)
            end)
        end)

        retest.describe('get_params', function()
            retest.it('keeps_coroutine_callbacks_alive_until_removal', function()
                local path = "test.coroutine"
                local refs = setmetatable({}, { __mode = "v" })
                local function register()
                    local fn = function() return "value" end
                    refs[1] = fn
                    local params = { { key = "a", name = "First", get_initial_value = fn } }
                    assert(action.add({ path = path, params = params }))
                    assert(action.get_params(path)[1].get_initial_value == fn)
                end
                local ok = coroutine.resume(coroutine.create(register))
                retest.expect(ok).to.equal(true)
                collectgarbage()
                retest.expect(action.get_params(path)[1].get_initial_value()).to.equal("value")
                action.remove(path)
                collectgarbage()
                retest.expect(refs[1]).to.equal(nil)
            end)
            retest.it('preserves_callbacks_across_copies_and_replacement', function()
                local path = "test.callback-identity"
                local params = {
                    {
                        key = "a", name = "First",
                        validator = function(value) return value end,
                        get_initial_value = function() return "first" end,
                        get_hints = function(prefix) return { prefix .. "a" } end,
                    },
                    { key = "b", name = "Second" },
                }
                retest.expect(action.add({ path = path, params = params })).to.equal(true)
                retest.expect(action.add({ path = path, params = {} })).to.equal(false)
                local copy = action.get_params(path)
                retest.expect(copy).to.equal(params)
                copy[1].validator = nil
                collectgarbage()
                retest.expect(action.get_params(path)).to.equal(params)
                action.remove(path)
                local replacement = { { key = "a", name = "New", get_initial_value = function() return "new" end } }
                retest.expect(action.add({ path = path, params = replacement })).to.equal(true)
                retest.expect(action.get_params(path)).to.equal(replacement)
                retest.expect(copy[1].get_initial_value()).to.equal("first")
            end)
            retest.it('returns_params_using_a_legacy_path', function()
                local path = "Legacy Test > Set value... ---"
                local params = { { key = "value", name = "Value", validator = function() end } }
                retest.expect(action.add({ path = path, params = params })).to.equal(true)
                retest.expect(action.get_params(path)).to.equal(params)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_path_is_nil', function()
                local func = function()
                    action.get_params(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_is_table', function()
                local func = function()
                    action.get_params({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_empty_list_when_action_doesnt_exist', function()
                local result = action.get_params("test.something")
                retest.expect(result).to.equal({})
            end)
            retest.it('returns_params', function()
                local params = {
                    {
                        key = "param1",
                        name = "Parameter 1",
                        validator = function() end
                    }
                }
                action.add({
                    path = "test.something",
                    params = params
                })
                local result = action.get_params("test.something")
                retest.expect(result).to.equal(params)
            end)
        end)

        retest.describe('get_actions_matching_filter', function()
            retest.it('round_trips_legacy_paths_through_filters', function()
                local paths = { "Legacy Test > Group > A+B", "Legacy Test > Group > A-B" }
                for _, path in ipairs(paths) do
                    retest.expect(action.add({ path = path })).to.equal(true)
                end
                retest.expect(action.get_actions_matching_filter("Legacy Test > Group > *")).to.equal(paths)
                retest.expect(action.get_actions_matching_filter(paths[1])).to.equal({ paths[1] })
                retest.expect(action.get_actions_matching_filter("Legacy Test > Group > A B")).to.equal({})
                retest.expect(action.get_actions_matching_filter("Legacy Test > Group")).to.equal({})
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)
            retest.it('errors_when_filter_is_nil', function()
                local func = function()
                    action.get_actions_matching_filter(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_filter_is_not_string', function()
                local func = function()
                    action.get_actions_matching_filter({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('rejects_malformed_filters', function()
                for _, filter in ipairs({ "Legacy Test > * > Item", " test.* ", "test..*", "test.*.x" }) do
                    retest.expect(function() action.get_actions_matching_filter(filter) end).to.fail()
                end
            end)
            retest.it('wildcard_requires_additional_segments', function()
                action.add({
                    path = "test.x",
                })

                local result = action.get_actions_matching_filter("test.*")
                retest.expect(result).to.equal({ "test.x" })

                result = action.get_actions_matching_filter("test.x.*")
                retest.expect(result).to.equal({})
            end)
            retest.it('returns_empty_for_empty_filter', function()
                local result = action.get_actions_matching_filter("")
                retest.expect(result).to.equal({})
            end)
            retest.it('does_not_match_partial_paths_without_wildcard', function()
                action.add({
                    path = "test.x",
                })

                local result = action.get_actions_matching_filter("test")
                retest.expect(result).to.equal({})
            end)
            retest.it('returns_correct_actions_wildcard_special_case', function()
                local result = action.get_actions_matching_filter("*")
                -- Flaky: we can't guarantee the number of actions, but we can check that there are roughly enough to be the entire built-in menu.
                retest.expect(#result > 50).to.be.truthy()
            end)
            retest.it('returns_correct_actions', function()
                local actions = {
                    "test.something.a",
                    "test.b"
                }

                for _, path in pairs(actions) do
                    action.add({
                        path = path,
                    })
                end

                local result

                result = action.get_actions_matching_filter("test")
                retest.expect(result).to.equal({})

                result = action.get_actions_matching_filter("test.*")
                retest.expect(result).to.equal(actions)

                result = action.get_actions_matching_filter("test.something")
                retest.expect(result).to.equal({})

                result = action.get_actions_matching_filter("test.something.*")
                retest.expect(result).to.equal({
                    "test.something.a"
                })
            end)
        end)

        retest.describe('invoke', function()
            retest.it('invokes_legacy_path_with_arguments_and_release', function()
                local path = "Legacy Test > Set value... ---"
                local received
                local released = false
                retest.expect(action.add({
                    path = path,
                    params = { { key = "value", name = "Value", validator = function() end } },
                    on_press = function(args) received = args end,
                    on_release = function() released = true end,
                })).to.equal(true)
                action.invoke(path, false, false, { value = "hello" })
                retest.expect(received).to.equal({ value = "hello" })
                action.invoke(path, true, nil, { value = "hello" })
                retest.expect(released).to.equal(true)
            end)
            retest.after(function()
                action.remove("test.*")
                action.remove("Legacy Test > *")
            end)

            retest.it('errors_when_path_is_nil', function()
                local func = function()
                    action.invoke(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_path_is_not_string', function()
                local func = function()
                    action.invoke({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('calls_on_press', function()
                local called = false
                action.add({
                    path = "test.something",
                    on_press = function()
                        called = true
                    end
                })

                action.invoke("test.something")
                retest.expect(called).to.be.truthy()
            end)
            retest.it('calls_on_release', function()
                local called = false
                action.add({
                    path = "test.something",
                    on_release = function()
                        called = true
                    end
                })

                action.invoke("test.something", true)
                retest.expect(called).to.be.truthy()
            end)

            retest.it('calls_on_release_when_pressing_again_while_pressed', function()
                local down = 0
                local up = 0

                action.add({
                    path = "test.something",
                    on_press = function()
                        down = down + 1
                    end,
                    on_release = function()
                        up = up + 1
                    end,
                })

                action.invoke("test.something")
                retest.expect(down).to.equal(1)
                retest.expect(up).to.equal(0)

                action.invoke("test.something")
                retest.expect(down).to.equal(1)
                retest.expect(up).to.equal(1)
            end)
            retest.it('doesnt_call_release_when_pressing_again_while_pressed_if_release_on_repress_is_false', function()
                local down = 0
                local up = 0

                action.add({
                    path = "test.something",
                    on_press = function()
                        down = down + 1
                    end,
                    on_release = function()
                        up = up + 1
                    end,
                })

                action.invoke("test.something")
                retest.expect(down).to.equal(1)
                retest.expect(up).to.equal(0)

                action.invoke("test.something", false, false)
                retest.expect(down).to.equal(2)
                retest.expect(up).to.equal(0)
            end)
            retest.it('doesnt_call_onpress_when_parameter_count_mismatched', function()
                local called = false
                action.add({
                    path = "test.something",
                    params = {
                        {
                            key = "param1",
                            name = "Parameter 1",
                            validator = function() end
                        },
                    },
                    on_press = function()
                        called = true
                    end
                })

                action.invoke("test.something", nil, nil, {})

                retest.expect(called).to.equal(false)
            end)
            retest.it('doesnt_call_onpress_when_validation_fails', function()
                local called = false
                action.add({
                    path = "test.something",
                    params = {
                        {
                            key = "param1",
                            name = "Parameter 1",
                            validator = function() return "error" end
                        },
                    },
                    on_press = function()
                        called = true
                    end
                })

                action.invoke("test.something", nil, nil, { param1 = "aaa" })

                retest.expect(called).to.equal(false)
            end)
            retest.it('calls_onpress_with_correct_params', function()
                local received_params
                action.add({
                    path = "test.something",
                    params = {
                        {
                            key = "param1",
                            name = "Parameter 1",
                            validator = function() end
                        },
                        {
                            key = "param2",
                            name = "Parameter 2",
                            validator = function() end
                        },
                    },
                    on_press = function(params)
                        received_params = params
                    end
                })

                action.invoke("test.something", nil, nil, { param1 = "aaa", param2 = "" })

                retest.expect(received_params).to.equal({ param1 = "aaa", param2 = "" })
            end)
        end)

        retest.describe('lock_hotkeys', function()
            retest.it('errors_when_lock_nil', function()
                local func = function()
                    action.lock_hotkeys(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_lock_not_bool', function()
                local func = function()
                    action.lock_hotkeys({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('succeeds_when_lock_bool', function()
                local func = function()
                    action.lock_hotkeys(false)
                end
                retest.expect(func).to_not.fail()
            end)
            retest.it('succeeds_when_hotkeys_given', function()
                local func = function()
                    action.lock_hotkeys(true, {
                        { trigger = { type = 'keycode', value = Mupen.keycode.SDLK_1 } },
                        { trigger = { type = 'keycode', value = Mupen.keycode.SDLK_C }, ctrl = true },
                    })
                end
                retest.expect(func).to_not.fail()
                action.lock_hotkeys(false)
            end)
            retest.it('errors_when_hotkeys_not_table', function()
                local func = function()
                    action.lock_hotkeys(true, 5)
                end
                retest.expect(func).to.fail()
                action.lock_hotkeys(false)
            end)
            retest.it('errors_when_hotkey_invalid', function()
                local func = function()
                    action.lock_hotkeys(true, { {} })
                end
                retest.expect(func).to.fail()
                action.lock_hotkeys(false)
            end)
        end)

        retest.describe('get_locked_hotkeys', function()
            retest.it('defaults_modern_and_legacy_hotkeys_to_main', function()
                action.lock_hotkeys(true, {
                    { trigger = { type = 'keycode', value = Mupen.keycode.SDLK_A } },
                    { key = Mupen.VKeycodes.VK_A },
                })
                local locked = action.get_locked_hotkeys()
                action.lock_hotkeys(false)
                retest.expect(locked[1].context).to.equal('window.builtin.main')
                retest.expect(locked[2].context).to.equal('window.builtin.main')
                retest.expect(locked[1].trigger).to.equal(locked[2].trigger)
            end)
            retest.it('preserves_context_for_modern_and_legacy_hotkeys', function()
                for _, context in ipairs({ 'window.*', 'window.builtin.*', 'window.builtin.main', 'window.builtin.pianoroll', 'window.lua.*', 'window.lua.test', 'window.builtin.main|window.lua.*' }) do
                    action.lock_hotkeys(true, {
                        { trigger = { type = 'keycode', value = Mupen.keycode.SDLK_A }, context = context },
                        { key = Mupen.VKeycodes.VK_A, context = context },
                    })
                    local locked = action.get_locked_hotkeys()
                    action.lock_hotkeys(false)
                    retest.expect(locked[1].context).to.equal(context)
                    retest.expect(locked[2].context).to.equal(context)
                end
            end)
        end)

        retest.describe('get_hotkeys_locked', function()
            retest.it('returns_locked_state', function()
                action.lock_hotkeys(true)
                retest.expect(action.get_hotkeys_locked()).to.equal(true)
                action.lock_hotkeys(false)
                retest.expect(action.get_hotkeys_locked()).to.equal(false)
            end)
            retest.it('returns_locked_state_when_some_hotkeys_locked', function()
                action.lock_hotkeys(true, { { trigger = { type = 'keycode', value = Mupen.keycode.SDLK_1 } } })
                retest.expect(action.get_hotkeys_locked()).to.equal(true)
                action.lock_hotkeys(false)
                retest.expect(action.get_hotkeys_locked()).to.equal(false)
            end)
        end)
    end)

    retest.describe('hotkeys', function()
        retest.describe('prompt', function()
            retest.it('errors_when_caption_nil', function()
                local func = function()
                    hotkeys.prompt(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_when_caption_not_string', function()
                local func = function()
                    hotkeys.prompt({})
                end
                retest.expect(func).to.fail()
            end)
        end)
    end)

    retest.describe('dialogs', function()
        retest.describe('show_notification', function()
            retest.it('accepts_defaults', function()
                dialogs.show_notification('Lua notification test')
            end)
            retest.it('accepts_all_tones', function()
                for _, tone in ipairs({ 'error', 'warn', 'info' }) do
                    dialogs.show_notification('Lua notification test', 'Lua API tests', tone)
                end
            end)
            retest.it('accepts_nil_title', function()
                dialogs.show_notification('Lua notification test', nil, 'info')
            end)
            retest.it('errors_if_content_nil', function()
                retest.expect(function() dialogs.show_notification(nil) end).to.fail()
            end)
            retest.it('errors_if_content_not_string', function()
                retest.expect(function() dialogs.show_notification({}) end).to.fail()
            end)
            retest.it('errors_if_title_not_string', function()
                retest.expect(function() dialogs.show_notification('test', {}) end).to.fail()
            end)
            retest.it('errors_if_type_unknown', function()
                retest.expect(function() dialogs.show_notification('test', nil, 'unknown') end).to.fail()
            end)
            retest.it('errors_if_type_not_string', function()
                retest.expect(function() dialogs.show_notification('test', nil, {}) end).to.fail()
            end)
        end)
    end)

    retest.describe('clipboard', function()
        retest.describe('get', function()
            retest.it('errors_if_type_nil', function()
                clipboard.clear()
                local func = function()
                    clipboard.get(nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_if_type_not_string', function()
                clipboard.clear()
                local func = function()
                    clipboard.get({})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_if_type_doesnt_exist', function()
                clipboard.clear()
                local func = function()
                    clipboard.get("blah blah blah")
                end
                retest.expect(func).to.fail()
            end)
            retest.it('returns_nil_if_clipboard_empty', function()
                clipboard.clear()
                retest.expect(clipboard.get("text")).to.equal(nil)
            end)
            retest.it('returns_clipboard_value', function()
                clipboard.set("text", "test")
                retest.expect(clipboard.get("text")).to.equal("test")
            end)
        end)
        retest.describe('get_content_type', function()
            retest.it('returns_nil_if_empty', function()
                clipboard.clear()
                retest.expect(clipboard.get_content_type()).to.equal(nil)
            end)
            retest.it('returns_content_type', function()
                clipboard.set("text", "test")
                retest.expect(clipboard.get_content_type()).to.equal("text")
            end)
        end)
        retest.describe('set', function()
            retest.it('errors_if_type_nil', function()
                clipboard.clear()
                local func = function()
                    clipboard.set(nil, "test")
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_if_type_not_string', function()
                clipboard.clear()
                local func = function()
                    clipboard.set({}, "test")
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_if_type_doesnt_exist', function()
                clipboard.clear()
                local func = function()
                    clipboard.set("blah blah blah", "test")
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_if_value_nil', function()
                clipboard.clear()
                local func = function()
                    clipboard.set("text", nil)
                end
                retest.expect(func).to.fail()
            end)
            retest.it('errors_if_value_not_string', function()
                clipboard.clear()
                local func = function()
                    clipboard.set("text", {})
                end
                retest.expect(func).to.fail()
            end)
            retest.it('get_returns_set_value_after', function()
                local text = "éあ✓😀"
                retest.expect(clipboard.set("text", text)).to.equal(true)
                retest.expect(clipboard.get("text")).to.equal(text)
            end)
            retest.it('overwrites_existing_text', function()
                clipboard.set("text", "test")
                retest.expect(clipboard.get("text")).to.equal("test")

                clipboard.set("text", "test2")
                retest.expect(clipboard.get("text")).to.equal("test2")
            end)
        end)
        retest.describe('clear', function()
            retest.it('get_returns_nil_after', function()
                clipboard.clear()
                retest.expect(clipboard.get("text")).to.equal(nil)
            end)
        end)
    end)
end)

retest.run()

local report = retest.report()
emu.console(report)
