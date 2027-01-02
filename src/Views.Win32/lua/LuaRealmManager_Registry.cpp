/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "lua/LuaRealmManager.hpp"

#include <sol/sol.hpp>

#include <lua/LuaWindow.hpp>
#include <lua/modules/AVI.hpp>
#include <lua/modules/Action.hpp>
#include <lua/modules/Clipboard.hpp>
#include <lua/modules/Dialogs.hpp>
#include <lua/modules/Painter.hpp>
#include <lua/modules/Emu.hpp>
#include <lua/modules/Global.hpp>
#include <lua/modules/Hotkey.hpp>
#include <lua/modules/IOHelper.hpp>
#include <lua/modules/Input.hpp>
#include <lua/modules/Joypad.hpp>
#include <lua/modules/Memory.hpp>
#include <lua/modules/Debugger.h>
#include <lua/modules/Movie.hpp>
#include <lua/modules/Savestate.hpp>
#include <lua/modules/WGUI.hpp>

void LuaRealmManager::register_functions(lua_State *L)
{
    sol::state_view lua(L);
    LuaCore::Painter::register_types(L);
    LuaCore::Window::register_types(L);

    auto global = lua.globals();
    sol::table os = lua["os"];
    os.set_function("exit", LuaCore::Global::Exit);
    global.set_function("print", LuaCore::Global::print);
    global.set_function("tostringex", LuaCore::Global::tostringexs);
    global.set_function("stop", LuaCore::Global::StopScript);

    auto emu = lua.create_named_table("emu");
    emu.set_function("console", LuaCore::Emu::ConsoleWriteLua);
    emu.set_function("statusbar", LuaCore::Emu::StatusbarWrite);
    emu.set_function("get_hint", LuaCore::Emu::get_hint);
    emu.set_function("set_hint", LuaCore::Emu::set_hint);
    emu.set_function("get_pref", LuaCore::Emu::get_pref);
    emu.set_function("atvi", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATVI>);
    emu.set_function("atupdatescreen", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATUPDATESCREEN>);
    emu.set_function("atinput", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATINPUT>);
    emu.set_function("atstop", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATSTOP>);
    emu.set_function("atwindowmessage", LuaCore::Emu::subscribe<LuaRealmManager::REG_WINDOWMESSAGE>);
    emu.set_function("atinterval", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATINTERVAL>);
    emu.set_function("atplaymovie", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATPLAYMOVIE>);
    emu.set_function("atstopmovie", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATSTOPMOVIE>);
    emu.set_function("atloadstate", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATLOADSTATE>);
    emu.set_function("atsavestate", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATSAVESTATE>);
    emu.set_function("atreset", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATRESET>);
    emu.set_function("atseekcompleted", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATSEEKCOMPLETED>);
    emu.set_function(
        "atwarpmodifystatuschanged", LuaCore::Emu::subscribe<LuaRealmManager::REG_ATWARPMODIFYSTATUSCHANGED>);
    emu.set_function("create_window", LuaCore::Window::create);
    emu.set_function("main_window", LuaCore::Window::main);
    emu.set_function("framecount", LuaCore::Emu::GetVICount);
    emu.set_function("samplecount", LuaCore::Emu::GetSampleCount);
    emu.set_function("inputcount", LuaCore::Emu::GetInputCount);
    emu.set_function("getversion", LuaCore::Emu::GetMupenVersion);
    emu.set_function("pause", LuaCore::Emu::EmuPause);
    emu.set_function("getpause", LuaCore::Emu::GetEmuPause);
    emu.set_function("getspeed", LuaCore::Emu::GetSpeed);
    emu.set_function("get_speed_mode", LuaCore::Emu::get_speed_mode);
    emu.set_function("set_speed_mode", LuaCore::Emu::set_speed_mode);
    emu.set_function("speed", LuaCore::Emu::SetSpeed);
    emu.set_function("speedmode", LuaCore::Emu::SetSpeedMode);
    emu.set_function("getaddress", LuaCore::Emu::GetAddress);
    emu.set_function("screenshot", LuaCore::Emu::Screenshot);
    emu.set_function("play_sound", LuaCore::Emu::LuaPlaySound);
    emu.set_function("ismainwindowinforeground", LuaCore::Emu::IsMainWindowInForeground);

    auto memory = lua.create_named_table("memory");
    memory.set_function("inttofloat", LuaCore::Memory::int_to_float);
    memory.set_function("inttodouble", LuaCore::Memory::int_to_double);
    memory.set_function("floattoint", LuaCore::Memory::float_to_int);
    memory.set_function("doubletoint", LuaCore::Memory::double_to_int);
    memory.set_function("qwordtonumber", LuaCore::Memory::qword_to_number);
    memory.set_function("readbyte", LuaCore::Memory::read_byte);
    memory.set_function("readbytesigned", LuaCore::Memory::read_byte_signed);
    memory.set_function("readword", LuaCore::Memory::read_word);
    memory.set_function("readwordsigned", LuaCore::Memory::read_word_signed);
    memory.set_function("readdword", LuaCore::Memory::read_dword);
    memory.set_function("readdwordsigned", LuaCore::Memory::read_dword_signed);
    memory.set_function("readqword", LuaCore::Memory::read_qword<false>);
    memory.set_function("readqwordsigned", LuaCore::Memory::read_qword_signed);
    memory.set_function("readqword2", LuaCore::Memory::read_qword<>);
    memory.set_function("readfloat", LuaCore::Memory::read_float);
    memory.set_function("readdouble", LuaCore::Memory::read_double<false>);
    memory.set_function("readdouble2", LuaCore::Memory::read_double<>);
    memory.set_function("readsize", LuaCore::Memory::read_size);
    memory.set_function("writebyte", LuaCore::Memory::write_byte);
    memory.set_function("writeword", LuaCore::Memory::write_word);
    memory.set_function("writedword", LuaCore::Memory::write_dword);
    memory.set_function("writeqword", LuaCore::Memory::write_qword<false>);
    memory.set_function("writeqword2", LuaCore::Memory::write_qword<>);
    memory.set_function("writefloat", LuaCore::Memory::write_float);
    memory.set_function("writedouble", LuaCore::Memory::write_double<false>);
    memory.set_function("writedouble2", LuaCore::Memory::write_double<>);
    memory.set_function("writesize", LuaCore::Memory::write_size);
    memory.set_function("recompile", LuaCore::Memory::recompile);
    memory.set_function("recompilenextall", LuaCore::Memory::recompile_all);

    auto debugger = lua.create_named_table("debugger");
    debugger.set_function("add_breakpoint", LuaCore::Debugger::add_breakpoint);
    debugger.set_function("remove_breakpoint", LuaCore::Debugger::remove_breakpoint);
    debugger.set_function("disassemble", LuaCore::Debugger::disassemble);

    auto wgui = lua.create_named_table("wgui");
    wgui.set_function("setbrush", LuaCore::Wgui::set_brush);
    wgui.set_function("setpen", LuaCore::Wgui::set_pen);
    wgui.set_function("setcolor", LuaCore::Wgui::set_text_color);
    wgui.set_function("setbk", LuaCore::Wgui::SetBackgroundColor);
    wgui.set_function("setfont", LuaCore::Wgui::SetFont);
    wgui.set_function("text", LuaCore::Wgui::LuaTextOut);
    wgui.set_function("drawtext", LuaCore::Wgui::LuaDrawText);
    wgui.set_function("drawtextalt", LuaCore::Wgui::LuaDrawTextAlt);
    wgui.set_function("gettextextent", LuaCore::Wgui::GetTextExtent);
    wgui.set_function("rect", LuaCore::Wgui::DrawRect);
    wgui.set_function("fillrect", LuaCore::Wgui::FillRect);
    wgui.set_function("fillrecta", LuaCore::Wgui::FillRectAlpha);
    wgui.set_function("fillellipsea", LuaCore::Wgui::FillEllipseAlpha);
    wgui.set_function("fillpolygona", LuaCore::Wgui::FillPolygonAlpha);
    wgui.set_function("loadimage", LuaCore::Wgui::LuaLoadImage);
    wgui.set_function("deleteimage", LuaCore::Wgui::DeleteImage);
    wgui.set_function("saveimage", LuaCore::Wgui::save_image);
    wgui.set_function("drawimage", LuaCore::Wgui::DrawImage);
    wgui.set_function("loadscreen", LuaCore::Wgui::LoadScreen);
    wgui.set_function("loadscreenreset", LuaCore::Wgui::LoadScreenReset);
    wgui.set_function("getimageinfo", LuaCore::Wgui::GetImageInfo);
    wgui.set_function("ellipse", LuaCore::Wgui::DrawEllipse);
    wgui.set_function("polygon", LuaCore::Wgui::DrawPolygon);
    wgui.set_function("line", LuaCore::Wgui::DrawLine);
    wgui.set_function("setclip", LuaCore::Wgui::SetClip);
    wgui.set_function("resetclip", LuaCore::Wgui::ResetClip);

    auto painter = lua.create_named_table("painter");
    painter.set_function("current", LuaCore::Painter::current);
    painter.set_function("new_image", LuaCore::Painter::new_image);
    painter.set_function("load_image", LuaCore::Painter::load_image);
    painter.set_function("decode_image", LuaCore::Painter::decode_image);
    painter.set_function("image_formats", LuaCore::Painter::image_formats);
    painter.set_function("get_target_fps", LuaCore::Painter::get_target_fps);
    painter.set_function("set_target_fps", LuaCore::Painter::set_target_fps);
    painter.set_function("measure_text", LuaCore::Painter::measure_text);
    painter.set_function("hittest_text_position", LuaCore::Painter::hittest_text_position);
    painter.set_function("hittest_text_index", LuaCore::Painter::hittest_text_index);
    painter["hitest_text_index"] = painter["hittest_text_index"];

    auto input = lua.create_named_table("input");
    input.set_function("get", LuaCore::Input::get_keys);
    input.set_function("diff", LuaCore::Input::GetKeyDifference);
    input.set_function("prompt", LuaCore::Input::prompt);
    input.set_function("get_key_name_text", LuaCore::Input::LuaGetKeyNameText);

    auto joypad = lua.create_named_table("joypad");
    joypad.set_function("get", LuaCore::Joypad::lua_get_joypad);
    joypad.set_function("set", LuaCore::Joypad::lua_set_joypad);
    joypad["count"] = emu["inputcount"];

    auto movie = lua.create_named_table("movie");
    movie.set_function("play", LuaCore::Movie::play);
    movie.set_function("stop", LuaCore::Movie::stop);
    movie.set_function("get_filename", LuaCore::Movie::GetMovieFilename);
    movie.set_function("get_readonly", LuaCore::Movie::GetVCRReadOnly);
    movie.set_function("set_readonly", LuaCore::Movie::SetVCRReadOnly);
    movie.set_function("begin_seek", LuaCore::Movie::begin_seek);
    movie.set_function("stop_seek", LuaCore::Movie::stop_seek);
    movie.set_function("is_seeking", LuaCore::Movie::is_seeking);
    movie.set_function("get_seek_completion", LuaCore::Movie::get_seek_completion);
    movie.set_function("begin_warp_modify", LuaCore::Movie::begin_warp_modify);

    auto savestate = lua.create_named_table("savestate");
    savestate.set_function("do_file", LuaCore::Savestate::do_file);
    savestate.set_function("do_slot", LuaCore::Savestate::do_slot);
    savestate.set_function("do_memory", LuaCore::Savestate::do_memory);

    auto iohelper = lua.create_named_table("iohelper");
    iohelper.set_function("filediag", LuaCore::IOHelper::LuaFileDialog);

    auto avi = lua.create_named_table("avi");
    avi.set_function("startcapture", LuaCore::Avi::StartCapture);
    avi.set_function("stopcapture", LuaCore::Avi::StopCapture);

    auto hotkey = lua.create_named_table("hotkey");
    hotkey.set_function("prompt", LuaCore::Hotkey::prompt);

    auto action = lua.create_named_table("action");
    action.set_function("add", LuaCore::Action::add);
    action.set_function("remove", LuaCore::Action::matching_actions<ActionManager::remove>);
    action.set_function("associate_hotkey", LuaCore::Action::associate_hotkey);
    action.set_function("set_presentation_parameters", LuaCore::Action::set_presentation_parameters);
    action.set_function("get_presentation_parameters", LuaCore::Action::get_presentation_parameters);
    action.set_function("begin_batch_work", LuaCore::Action::begin_batch_work);
    action.set_function("end_batch_work", LuaCore::Action::end_batch_work);
    action.set_function(
        "notify_display_name_changed", LuaCore::Action::query<ActionManager::notify_display_name_changed, true>);
    action.set_function("notify_enabled_changed", LuaCore::Action::query<ActionManager::notify_enabled_changed, true>);
    action.set_function("notify_active_changed", LuaCore::Action::query<ActionManager::notify_active_changed, true>);
    action.set_function("get_display_name", LuaCore::Action::get_display_name);
    action.set_function("get_enabled", LuaCore::Action::query<ActionManager::get_enabled>);
    action.set_function("get_active", LuaCore::Action::query<ActionManager::get_active>);
    action.set_function("get_activatability", LuaCore::Action::query<ActionManager::get_activatability>);
    action.set_function("get_params", LuaCore::Action::get_params);
    action.set_function(
        "get_actions_matching_filter", LuaCore::Action::matching_actions<ActionManager::get_actions_matching_filter>);
    action.set_function("invoke", LuaCore::Action::invoke);
    action.set_function("lock_hotkeys", LuaCore::Action::lock_hotkeys);
    action.set_function("get_hotkeys_locked", LuaCore::Action::get_hotkeys_locked);
    action.set_function("get_locked_hotkeys", LuaCore::Action::get_locked_hotkeys);

    auto clipboard = lua.create_named_table("clipboard");
    clipboard.set_function("get", LuaCore::Clipboard::get);
    clipboard.set_function("get_content_type", LuaCore::Clipboard::get_content_type);
    clipboard.set_function("set", LuaCore::Clipboard::set);
    clipboard.set_function("clear", LuaCore::Clipboard::clear);

    auto dialogs = lua.create_named_table("dialogs");
    dialogs.set_function("show_notification", LuaCore::Dialogs::show_notification);
}
