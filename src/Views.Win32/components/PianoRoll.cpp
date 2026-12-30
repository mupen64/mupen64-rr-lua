/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Common.Views/ActionManager.hpp"
#include "Common.Views/App.hpp"
#include "Common.Win32/JoystickControl.hpp"
#include "Common.Win32/ResizeAnchor.hpp"
#include "Common.Win32/WinUtils.hpp"
#include "Common.hpp"
#include "PianoRoll.hpp"
#include "Common/MiscHelpers.hpp"
#include "Core/Types.hpp"
#include "Main.hpp"
#include "ThreadPool.hpp"
#include <Common.Views/Config.hpp>
#include <Common/I18n.hpp>
#include <Common.Views/Messages.hpp>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <components/CoreUtils.hpp>
#include <components/HotkeyTracker.hpp>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "../action/ActionMenu.hpp"
#include "WinDarkMode.h"

struct piano_roll_history_state
{
    // The input buffer for the piano roll, which is a copy of the inputs from the core and is modified by the user.
    // When editing operations end, this buffer is provided to begin_warp_modify and thereby applied to the core,
    // changing the resulting emulator state.
    std::vector<Core::CoreButtons> inputs;

    // Selected indicies in the piano roll listview.
    std::vector<size_t> selected_indicies;
};

struct piano_roll_state
{
    HWND hwnd{};
    HWND lv_hwnd{};

    // The clipboard buffer for piano roll copy/paste operations. Must be sorted ascendingly.
    //
    // Due to allowing sparse ("extended") selections, we might have gaps in the clipboard buffer as well as the
    // selected indicies when pasting. When a gap-containing clipboard buffer is pasted into the piano roll, the
    // selection acts as a mask.
    //
    // A----
    // -----
    // @@@@@ << Gap!
    // -B---
    // A----
    //
    // results in...
    //
    // $$$$$ << Unaffected, outside of selection!
    // ----- [[[ Selection start
    // $$$$$ << Unaffected
    // -B---
    // $$$$$ <<< Unaffected ]]] Selection end
    //
    // This also applies for the inverse (gapless clipboard buffer and g_piano_roll_state.selected_indicies with gaps).
    //
    std::vector<std::optional<Core::CoreButtons>> clipboard{};

    // Whether the current copy of the VCR inputs is desynced from the remote one.
    bool inputs_different{};

    // Whether a drag operation is happening
    bool lv_dragging{};

    // The value of the cell under the mouse at the time when the drag operation started
    bool lv_drag_initial_value{};

    // The column index of the drag operation.
    size_t lv_drag_column{};

    // Whether the drag operation should unset the affected buttons regardless of the initial value
    bool lv_drag_unset{};

    // The current piano roll state.
    piano_roll_history_state current_state{};

    // State history for the piano roll. Used by undo/redo.
    std::deque<piano_roll_history_state> piano_roll_history{};

    // Stack index for the piano roll undo/redo stack. 0 = top, 1 = 2nd from top, etc...
    size_t state_index{};

    // Copy of seek savestate frame map from VCR.
    std::unordered_map<size_t, bool> seek_savestate_frames{};

    bool apply_pending{};
    bool seek_start_pending{};
    std::optional<size_t> pending_seek_sample{};
    std::optional<size_t> last_seek_sample{};
    size_t input_revision{};

    bool readwrite = false;

    size_t current_sample{};
    size_t previous_sample{};
    std::optional<Core::CoreVCRTask> previous_task{};
};

static piano_roll_state piano_roll{};
static std::atomic<size_t> active_session{};
static size_t next_session{};

static void post_to_piano_roll(size_t session, const std::function<void()> &callback)
{
    if (!session) return;
    g_main_ctx.dispatcher->post([=] {
        if (active_session.load() == session && piano_roll.hwnd) callback();
    });
}

template <Messenger::Message M, typename F> static void subscribe_on_ui(F callback)
{
    Messenger::subscribe<M>([=](auto... args) {
        const auto session = active_session.load();
        post_to_piano_roll(session, [=] { callback(args...); });
    });
}

static bool can_joystick_be_modified();

static void update_can_modify_inputs()
{
    const Core::CoreVCRSeekInfo info = g_main_ctx.core_ctx->vcr_get_seek_info();
    const auto readwrite = piano_roll.hwnd && !piano_roll.apply_pending &&
                           !g_main_ctx.core_ctx->vcr_get_warp_modify_status() && info.seek_target_sample == SIZE_MAX &&
                           g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Recording &&
                           !g_main_ctx.core_ctx->vcr_is_seeking() && !g_config.core.vcr_readonly &&
                           g_config.core.seek_savestate_interval > 0 && g_config.selected_input_plugin.empty() &&
                           g_main_ctx.core_ctx->vr_get_paused();
    if (piano_roll.readwrite != readwrite)
    {
        piano_roll.readwrite = readwrite;
        ActionManager::notify_enabled_changed(PianoRoll::BASE + ".*");
    }
}

static void start_pending_playhead_seek()
{
    if (piano_roll.seek_start_pending || !piano_roll.pending_seek_sample || g_main_ctx.core_ctx->vcr_is_seeking())
        return;

    const auto sample = *piano_roll.pending_seek_sample;
    const auto session = active_session.load();
    piano_roll.pending_seek_sample.reset();
    piano_roll.seek_start_pending = true;
    ThreadPool::submit_task([=] {
        if (active_session.load() != session) return;
        const auto result = g_main_ctx.core_ctx->vcr_begin_seek(std::to_string(sample), true);
        post_to_piano_roll(session, [=] {
            piano_roll.seek_start_pending = false;
            if (result != Core::CoreResult::Res_Ok)
                g_view_logger->warn("[PianoRoll] Playhead seek failed: {}", static_cast<int32_t>(result));
            start_pending_playhead_seek();
        });
    });
}

static void request_playhead_seek(size_t sample)
{
    if (piano_roll.last_seek_sample == sample) return;
    piano_roll.last_seek_sample = sample;
    piano_roll.pending_seek_sample = sample;
    start_pending_playhead_seek();
}

/**
 * Gets whether a seek operation can be initiated.
 */
static bool can_seek()
{
    return g_config.core.seek_savestate_interval > 0;
}

static void update_joystick()
{
    if (!g_config.selected_input_plugin.empty() || piano_roll.current_state.selected_indicies.empty() ||
        piano_roll.current_state.selected_indicies[0] >= piano_roll.current_state.inputs.size())
        return;

    const auto sample_index = piano_roll.current_state.selected_indicies[0];
    const auto input = piano_roll.current_state.inputs[sample_index];

    const auto session = active_session.load();
    ThreadPool::submit_task([=] {
        if (active_session.load() != session) return;
        const auto controller_index = g_main_ctx.core_ctx->vcr_controller_index_for_sample(sample_index);
        if (controller_index >= 0) g_main_ctx.core.input_set_keys(controller_index, input);
    });
}

static void apply_input(const std::pair<uint8_t, Core::CoreButtons> &data)
{
    if (!can_joystick_be_modified()) return;

    const auto [controller_index, input] = data;
    SetWindowRedraw(piano_roll.lv_hwnd, false);
    for (auto selected_index : piano_roll.current_state.selected_indicies)
    {
        piano_roll.current_state.inputs[selected_index] = input;
        ListView_Update(piano_roll.lv_hwnd, selected_index);
    }
    SetWindowRedraw(piano_roll.lv_hwnd, true);
    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;
}

/**
 * Refreshes the piano roll listview and the joystick, re-querying the current inputs from the core.
 */
static void update_inputs()
{
    if (!piano_roll.hwnd)
    {
        return;
    }

    // If VCR is idle, we can't really show anything.
    if (g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Idle)
    {
        ListView_DeleteAllItems(piano_roll.lv_hwnd);
        ++piano_roll.input_revision;
        piano_roll.current_state.inputs.clear();
        piano_roll.inputs_different = false;
    }

    // In playback mode, the input buffer can't change so we're safe to only pull it once.
    if (g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Playback)
    {
        SetWindowRedraw(piano_roll.lv_hwnd, false);

        ListView_DeleteAllItems(piano_roll.lv_hwnd);

        ++piano_roll.input_revision;
        piano_roll.current_state.inputs = g_main_ctx.core_ctx->vcr_get_inputs();
        piano_roll.inputs_different = false;
        ListView_SetItemCount(piano_roll.lv_hwnd, piano_roll.current_state.inputs.size());
        g_view_logger->info(
            "[PianoRoll] Pulled inputs from core for playback mode, count: {}", piano_roll.current_state.inputs.size());

        SetWindowRedraw(piano_roll.lv_hwnd, true);
    }

    update_joystick();
}

/**
 * Gets a button value from a BUTTONS struct at a given column index.
 * \param btn The BUTTONS struct to get the value from
 * \param i The column index. Must be in the range [4, 16] inclusive.
 * \return The button value at the given column index
 */
static unsigned get_input_value_from_column_index(Core::CoreButtons btn, size_t i)
{
    switch (i)
    {
    case 4:
        return btn.a;
    case 5:
        return btn.b;
    case 6:
        return btn.z;
    case 7:
        return btn.r;
    case 8:
        return btn.start;
    case 9:
        return btn.cu;
    case 10:
        return btn.cl;
    case 11:
        return btn.cr;
    case 12:
        return btn.cd;
    case 13:
        return btn.du;
    case 14:
        return btn.dl;
    case 15:
        return btn.dr;
    case 16:
        return btn.dd;
    default:
        assert(false);
        return -1;
    }
}

/**
 * Sets a button value in a BUTTONS struct at a given column index.
 * \param btn The BUTTONS struct to set the value in
 * \param i The column index. Must be in the range [4, 16] inclusive.
 * \param value The button value to set
 */
static void set_input_value_from_column_index(Core::CoreButtons *btn, size_t i, bool value)
{
    switch (i)
    {
    case 4:
        btn->a = value;
        break;
    case 5:
        btn->b = value;
        break;
    case 6:
        btn->z = value;
        break;
    case 7:
        btn->r = value;
        break;
    case 8:
        btn->start = value;
        break;
    case 9:
        btn->cu = value;
        break;
    case 10:
        btn->cl = value;
        break;
    case 11:
        btn->cr = value;
        break;
    case 12:
        btn->cd = value;
        break;
    case 13:
        btn->du = value;
        break;
    case 14:
        btn->dl = value;
        break;
    case 15:
        btn->dr = value;
        break;
    case 16:
        btn->dd = value;
        break;
    default:
        assert(false);
        break;
    }
}

/**
 * Gets the button name from a column index.
 * \param i The column index. Must be in the range [4, 16] inclusive.
 * \return The name of the button at the specified column index.
 */
static const char *get_button_name_from_column_index(size_t i)
{
    switch (i)
    {
    case 4:
        return "A";
    case 5:
        return "B";
    case 6:
        return "Z";
    case 7:
        return "R";
    case 8:
        return "S";
    case 9:
        return "C^";
    case 10:
        return "C<";
    case 11:
        return "C>";
    case 12:
        return "Cv";
    case 13:
        return "D^";
    case 14:
        return "D<";
    case 15:
        return "D>";
    case 16:
        return "Dv";
    default:
        assert(false);
        return nullptr;
    }
}

/**
 * Prints a dump of the clipboard
 */
static void print_clipboard_dump()
{
    g_view_logger->info("[PianoRoll] ------------- Dump Begin -------------");
    g_view_logger->info("[PianoRoll] Clipboard of length {}", piano_roll.clipboard.size());
    for (auto item : piano_roll.clipboard)
    {
        item.has_value() ? g_view_logger->info("[PianoRoll] {:#06x}", item.value().value)
                         : g_view_logger->info("[PianoRoll] ------");
    }
    g_view_logger->info("[PianoRoll] ------------- Dump End -------------");
}

/**
 * Ensures that the currently relevant item is visible in the piano roll listview.
 */
static void ensure_relevant_item_visible()
{
    const int32_t i = ListView_GetNextItem(piano_roll.lv_hwnd, -1, LVNI_SELECTED);
    const Core::CoreVCRSeekInfo info = g_main_ctx.core_ctx->vcr_get_seek_info();

    const auto current_sample =
        std::min(ListView_GetItemCount(piano_roll.lv_hwnd), static_cast<int32_t>(info.current_sample) + 10);
    const auto playhead_sample =
        g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Recording ? current_sample - 1 : current_sample;

    if (g_config.piano_roll_keep_playhead_visible)
    {
        ListView_EnsureVisible(piano_roll.lv_hwnd, playhead_sample, false);
    }

    if (g_config.piano_roll_keep_selection_visible && i != -1)
    {
        ListView_EnsureVisible(piano_roll.lv_hwnd, i, false);
    }
}

/**
 * Copies the selected inputs to the clipboard.
 */
static void copy_inputs()
{
    if (piano_roll.current_state.selected_indicies.empty())
    {
        return;
    }

    if (piano_roll.current_state.selected_indicies.size() == 1)
    {
        piano_roll.clipboard = {piano_roll.current_state.inputs[piano_roll.current_state.selected_indicies[0]]};
        return;
    }

    const size_t min = piano_roll.current_state.selected_indicies[0];
    const size_t max =
        piano_roll.current_state.selected_indicies[piano_roll.current_state.selected_indicies.size() - 1];

    piano_roll.clipboard.clear();
    piano_roll.clipboard.reserve(max - min);

    for (auto i = min; i <= max; ++i)
    {
        // FIXME: Precompute this, create a map, do anything but not this bru
        const bool gap = std::ranges::find(piano_roll.current_state.selected_indicies, i) ==
                         piano_roll.current_state.selected_indicies.end();
        // HACK: nullopt acquired via explicit constructor call...
        std::optional<Core::CoreButtons> opt;
        piano_roll.clipboard.push_back(gap ? opt : piano_roll.current_state.inputs[i]);
    }

    print_clipboard_dump();
}

/**
 * Pushes the successfully applied snapshot to the history.
 */
static void push_state_to_history(const piano_roll_history_state &state)
{
    g_view_logger->info("[PianoRoll] Pushing state to undo stack...");

    if (piano_roll.piano_roll_history.size() > g_config.piano_roll_undo_stack_size)
    {
        piano_roll.piano_roll_history.pop_back();
    }

    piano_roll.piano_roll_history.push_back(state);
    piano_roll.state_index = std::min(piano_roll.state_index + 1, piano_roll.piano_roll_history.size() - 1);

    g_view_logger->info("[PianoRoll] Undo stack size: {}. Current index: {}.", piano_roll.piano_roll_history.size(),
        piano_roll.state_index);
}

/**
 * Applies the g_piano_roll_state.inputs buffer to the core.
 */
static void apply_input_buffer(bool push_to_history = true)
{
    if (!piano_roll.inputs_different)
    {
        g_view_logger->trace("[PianoRoll] Ignoring apply_input_buffer because inputs didn't change.");
        return;
    }

    if (!piano_roll.readwrite)
    {
        g_view_logger->warn("[PianoRoll] Tried to call apply_input_buffer, but g_can_modify_inputs == false.");
        return;
    }

    const auto session = active_session.load();
    const auto revision = piano_roll.input_revision;
    const auto state = piano_roll.current_state;
    piano_roll.apply_pending = true;
    update_can_modify_inputs();
    ThreadPool::submit_task([=] {
        if (active_session.load() != session) return;
        const auto result = g_main_ctx.core_ctx->vcr_begin_warp_modify(state.inputs);
        const auto inputs = g_main_ctx.core_ctx->vcr_get_inputs();

        post_to_piano_roll(session, [=] {
            piano_roll.apply_pending = false;
            update_can_modify_inputs();
            if (revision != piano_roll.input_revision) return;
            piano_roll.inputs_different = false;
            if (result == Core::CoreResult::Res_Ok)
            {
                if (push_to_history)
                {
                    push_state_to_history(state);
                }
            }
            else
            {
                // Since we do optimistic updates, we need to revert the changes we made to the input buffer to avoid
                // visual desync
                SetWindowRedraw(piano_roll.lv_hwnd, false);

                ListView_DeleteAllItems(piano_roll.lv_hwnd);

                ++piano_roll.input_revision;
                piano_roll.current_state.inputs = inputs;
                ListView_SetItemCount(piano_roll.lv_hwnd, piano_roll.current_state.inputs.size());
                g_view_logger->info(
                    "[PianoRoll] Pulled inputs from core for recording mode due to warp modify failing, count: {}",
                    piano_roll.current_state.inputs.size());

                SetWindowRedraw(piano_roll.lv_hwnd, true);

                CoreUtils::show_error_dialog_for_result(result, piano_roll.hwnd);
            }
        });
    });
}

/**
 * Sets the piano roll state to the specified value, updating everything accordingly and also applying the input buffer.
 * This is an expensive and slow operation.
 */
static void set_piano_roll_state(const piano_roll_history_state state)
{
    piano_roll.current_state = state;

    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;
    ListView_SetItemCountEx(piano_roll.lv_hwnd, piano_roll.current_state.inputs.size(), LVSICF_NOSCROLL);
    set_listview_selection(piano_roll.lv_hwnd, piano_roll.current_state.selected_indicies);
    apply_input_buffer(false);
}

/**
 * Shifts the history index by the specified offset and applies the changes.
 */
static bool shift_history(int offset)
{
    if (!piano_roll.readwrite) return false;
    auto new_index = piano_roll.state_index + offset;

    if (new_index < 0 || new_index >= piano_roll.piano_roll_history.size())
    {
        return false;
    }

    piano_roll.state_index = new_index;
    set_piano_roll_state(piano_roll.piano_roll_history[piano_roll.state_index]);

    return true;
}

/**
 * Restores the piano roll state to the last stored state.
 */
static bool undo()
{
    return shift_history(-1);
}

/**
 * Restores the piano roll state to the next stored state.
 */
static bool redo()
{
    return shift_history(1);
}

/**
 * Pastes the selected inputs from the clipboard into the piano roll.
 */
static void paste_inputs(bool merge)
{
    if (piano_roll.clipboard.empty() || piano_roll.current_state.selected_indicies.empty() || !piano_roll.readwrite)
    {
        return;
    }

    bool clipboard_has_gaps = false;
    for (auto item : piano_roll.clipboard)
    {
        if (!item.has_value())
        {
            clipboard_has_gaps = true;
            break;
        }
    }

    bool selection_has_gaps = false;
    if (piano_roll.current_state.selected_indicies.size() > 1)
    {
        for (int i = 1; i < piano_roll.current_state.selected_indicies.size(); ++i)
        {
            if (piano_roll.current_state.selected_indicies[i] - piano_roll.current_state.selected_indicies[i - 1] > 1)
            {
                selection_has_gaps = true;
                break;
            }
        }
    }

    g_view_logger->info("[PianoRoll] Clipboard/selection gaps: {}, {}", clipboard_has_gaps, selection_has_gaps);

    SetWindowRedraw(piano_roll.lv_hwnd, false);

    if (piano_roll.current_state.selected_indicies.size() == 1)
    {
        // 1-sized selection indicates a bulk copy, where copy all the inputs over (and ignore the clipboard gaps)
        size_t i = piano_roll.current_state.selected_indicies[0];

        for (auto item : piano_roll.clipboard)
        {
            if (item.has_value() && i < piano_roll.current_state.inputs.size())
            {
                piano_roll.current_state.inputs[i] =
                    merge ? Core::CoreButtons{piano_roll.current_state.inputs[i].value | item.value().value}
                          : item.value();
                ListView_Update(piano_roll.lv_hwnd, i);
            }

            i++;
        }
    }
    else
    {
        // Standard case: selection is a mask
        size_t i = piano_roll.current_state.selected_indicies[0];

        for (auto item : piano_roll.clipboard)
        {
            const bool included = std::ranges::find(piano_roll.current_state.selected_indicies, i) !=
                                  piano_roll.current_state.selected_indicies.end();

            if (item.has_value() && i < piano_roll.current_state.inputs.size() && included)
            {
                piano_roll.current_state.inputs[i] =
                    merge ? Core::CoreButtons{piano_roll.current_state.inputs[i].value | item.value().value}
                          : item.value();
                ListView_Update(piano_roll.lv_hwnd, i);
            }

            i++;
        }
    }

    // Move selection to allow cool block-wise pasting
    const size_t offset =
        piano_roll.current_state.selected_indicies[piano_roll.current_state.selected_indicies.size() - 1] -
        piano_roll.current_state.selected_indicies[0] + 1;
    shift_listview_selection(piano_roll.lv_hwnd, offset);

    ensure_relevant_item_visible();

    SetWindowRedraw(piano_roll.lv_hwnd, true);

    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;
    apply_input_buffer();
}

/**
 * Zeroes out all inputs in the current selection
 */
static void clear_inputs_in_selection()
{
    if (piano_roll.current_state.selected_indicies.empty() || !piano_roll.readwrite)
    {
        return;
    }

    SetWindowRedraw(piano_roll.lv_hwnd, false);

    for (auto i : piano_roll.current_state.selected_indicies)
    {
        piano_roll.current_state.inputs[i] = {0};
        ListView_Update(piano_roll.lv_hwnd, i);
    }

    SetWindowRedraw(piano_roll.lv_hwnd, true);

    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;
    apply_input_buffer();
}

/**
 * Deletes all inputs in the current selection, removing them from the input buffer.
 */
static void delete_inputs_in_selection()
{
    if (piano_roll.current_state.selected_indicies.empty() || !piano_roll.readwrite)
    {
        return;
    }

    std::vector selected_indicies(
        piano_roll.current_state.selected_indicies.begin(), piano_roll.current_state.selected_indicies.end());
    piano_roll.current_state.inputs = MiscHelpers::erase_indices(piano_roll.current_state.inputs, selected_indicies);
    ListView_RedrawItems(piano_roll.lv_hwnd, 0, ListView_GetItemCount(piano_roll.lv_hwnd));
    const int32_t offset =
        piano_roll.current_state.selected_indicies[piano_roll.current_state.selected_indicies.size() - 1] -
        piano_roll.current_state.selected_indicies[0] + 1;
    shift_listview_selection(piano_roll.lv_hwnd, -offset);

    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;
    apply_input_buffer();
}

/**
 * Appends the specified amount of empty frames at the start of the current selection.
 */
static bool insert_frames(size_t count)
{
    if (!piano_roll.readwrite || piano_roll.current_state.selected_indicies.empty())
    {
        return false;
    }

    for (int i = 0; i < count; ++i)
    {
        piano_roll.current_state.inputs.insert(
            piano_roll.current_state.inputs.begin() + piano_roll.current_state.selected_indicies[0] + 1, {0});
    }

    ListView_SetItemCountEx(piano_roll.lv_hwnd, piano_roll.current_state.inputs.size(), LVSICF_NOSCROLL);

    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;
    apply_input_buffer();

    return true;
}

static void update_groupbox_status_text()
{
    const auto warp_modify_active = g_main_ctx.core_ctx->vcr_get_warp_modify_status();
    const auto paused = g_main_ctx.core_ctx->vr_get_paused();

    auto set_title = [](std::string title) {
        if (g_config.core.seek_savestate_interval == 0)
        {
            title += " (read-only: enable seek savestates)";
        }

        if (!g_config.selected_input_plugin.empty())
        {
            title += " (read-only: use TAS Input plugin)";
        }

        SetWindowText(piano_roll.hwnd, title.c_str());
    };

    if (warp_modify_active)
    {
        set_title("Piano Roll - Warping...");
        return;
    }

    if (!paused)
    {
        set_title("Piano Roll - Resumed (readonly)");
        return;
    }

    if (piano_roll.current_state.selected_indicies.empty())
    {
        set_title("Piano Roll");
    }
    else if (piano_roll.current_state.selected_indicies.size() == 1)
    {
        set_title(std::format("Piano Roll - Frame {}", piano_roll.current_state.selected_indicies[0]));
    }
    else
    {
        set_title(std::format("Piano Roll - {} frames selected", piano_roll.current_state.selected_indicies.size()));
    }
}

/**
 * Gets whether the joystick control can be interacted with by the user.
 */
static bool can_joystick_be_modified()
{
    return !piano_roll.current_state.selected_indicies.empty() && piano_roll.readwrite;
}

static void on_task_changed(Core::CoreVCRTask value)
{
    update_can_modify_inputs();

    const auto previous_value = piano_roll.previous_task;

    if (!previous_value || value != *previous_value)
    {
        g_view_logger->info("[PianoRoll] Processing TaskChanged from {} to {}",
            (int32_t)previous_value.value_or(Core::CoreVCRTask::Idle), (int32_t)value);
        update_inputs();
    }

    piano_roll.previous_task = value;
    update_groupbox_status_text();
}

static void on_current_sample_changed(int32_t sample)
{
    piano_roll.previous_sample = piano_roll.current_sample;
    piano_roll.current_sample = static_cast<size_t>(sample);

    if (g_main_ctx.core_ctx->vcr_get_warp_modify_status() || g_main_ctx.core_ctx->vcr_is_seeking())
    {
        return;
    }

    if (g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Idle)
    {
        return;
    }

    if (g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Recording && !piano_roll.apply_pending &&
        !piano_roll.inputs_different)
    {
        ++piano_roll.input_revision;
        piano_roll.current_state.inputs = g_main_ctx.core_ctx->vcr_get_inputs();
        ListView_SetItemCountEx(piano_roll.lv_hwnd, piano_roll.current_state.inputs.size(), LVSICF_NOSCROLL);
    }

    ListView_Update(piano_roll.lv_hwnd, piano_roll.previous_sample);
    ListView_Update(piano_roll.lv_hwnd, piano_roll.current_sample);

    ensure_relevant_item_visible();
}

static void on_unfreeze_completed()
{
    if (piano_roll.apply_pending) return;

    if (g_main_ctx.core_ctx->vcr_get_warp_modify_status() || g_main_ctx.core_ctx->vcr_is_seeking())
    {
        return;
    }

    SetWindowRedraw(piano_roll.lv_hwnd, false);

    ListView_DeleteAllItems(piano_roll.lv_hwnd);

    ++piano_roll.input_revision;
    piano_roll.current_state.inputs = g_main_ctx.core_ctx->vcr_get_inputs();
    const Core::CoreVCRSeekInfo info = g_main_ctx.core_ctx->vcr_get_seek_info();

    const auto item_count = g_main_ctx.core_ctx->vcr_get_task() == Core::CoreVCRTask::Recording
                                ? std::min(info.current_sample, piano_roll.current_state.inputs.size())
                                : piano_roll.current_state.inputs.size();

    g_view_logger->info("[PianoRoll] Setting item count to {} (input count: {})...", item_count,
        piano_roll.current_state.inputs.size());
    ListView_SetItemCountEx(piano_roll.lv_hwnd, item_count, LVSICF_NOSCROLL);

    SetWindowRedraw(piano_roll.lv_hwnd, true);

    piano_roll.inputs_different = false;
    ensure_relevant_item_visible();
}

static void on_warp_modify_status_changed(bool)
{
    update_can_modify_inputs();

    update_groupbox_status_text();
    update_joystick();
}

static void on_seek_completed()
{
    start_pending_playhead_seek();
    update_can_modify_inputs();

    update_joystick();
}

static void on_seek_savestate_changed(size_t value)
{
    g_main_ctx.core_ctx->vcr_get_seek_savestate_frames(piano_roll.seek_savestate_frames);
    ListView_Update(piano_roll.lv_hwnd, value);
}

static void on_emu_paused_changed(bool)
{
    // Redrawing during frame advance (paused on, then off next frame) causes ugly flicker, so we'll just not do that
    if (g_main_ctx.core_ctx->vr_get_frame_advance() && !g_main_ctx.core_ctx->vr_get_paused())
    {
        return;
    }

    update_can_modify_inputs();

    update_groupbox_status_text();
    update_joystick();
}

/**
 * Called when the selection in the piano roll listview changes.
 */
static void on_piano_roll_selection_changed()
{
    piano_roll.current_state.selected_indicies = get_listview_selection(piano_roll.lv_hwnd);
    update_groupbox_status_text();
    update_joystick();
}

/**
 * The window procedure for the listview control.
 */
static LRESULT CALLBACK list_view_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR sId, DWORD_PTR)
{
    switch (msg)
    {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        LVHITTESTINFO lplvhtti{};
        GetCursorPos(&lplvhtti.pt);
        ScreenToClient(hwnd, &lplvhtti.pt);
        ListView_SubItemHitTest(hwnd, &lplvhtti);

        if (lplvhtti.iItem < 0 || lplvhtti.iItem >= piano_roll.current_state.inputs.size())
        {
            g_view_logger->info("[PianoRoll] iItem out of range");
            goto def;
        }

        // Don't start a dragging operation if we're trying to modify read-only inputs
        if (!piano_roll.readwrite && lplvhtti.iSubItem >= 4)
        {
            break;
        }

        piano_roll.lv_dragging = true;
        piano_roll.lv_drag_column = lplvhtti.iSubItem;
        if (piano_roll.lv_drag_column == 0) piano_roll.last_seek_sample.reset();

        // Case for button dragging: store some info about the clicked button
        if (lplvhtti.iSubItem >= 4)
        {
            auto input = piano_roll.current_state.inputs[lplvhtti.iItem];

            piano_roll.lv_drag_initial_value = !get_input_value_from_column_index(input, piano_roll.lv_drag_column);
            piano_roll.lv_drag_unset = GetKeyState(VK_RBUTTON) & 0x100;
        }

        goto handle_mouse_move;
    }
    case WM_MOUSEMOVE:
        goto handle_mouse_move;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        if (piano_roll.lv_dragging)
        {
            piano_roll.lv_dragging = false;
            apply_input_buffer();
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, list_view_proc, sId);
        break;
    case WM_KEYDOWN: {
        if (wParam == VK_BACK)
        {
            clear_inputs_in_selection();
            break;
        }

        if (wParam == VK_DELETE)
        {
            delete_inputs_in_selection();
            break;
        }

        if (wParam == VK_INSERT)
        {
            insert_frames(1);
            break;
        }

        if (!(GetKeyState(VK_CONTROL) & 0x8000))
        {
            break;
        }

        if (wParam == 'C')
        {
            copy_inputs();
            break;
        }

        if (wParam == 'V')
        {
            paste_inputs(GetKeyState(VK_SHIFT) & 0x8000);
            break;
        }

        if (wParam == 'Z')
        {
            undo();
            break;
        }

        if (wParam == 'Y')
        {
            redo();
            break;
        }

        break;
    }

    default:
        break;
    }

def:
    return DefSubclassProc(hwnd, msg, wParam, lParam);

handle_mouse_move:

    // Disable dragging if the corresponding mouse button was released. More reliable to do this here instead of
    // MOUSE_XBUTTONDOWN.
    const bool prev_lv_dragging = piano_roll.lv_dragging;

    if (!piano_roll.lv_drag_unset && !(GetKeyState(VK_LBUTTON) & 0x100))
    {
        piano_roll.lv_dragging = false;
    }

    if (piano_roll.lv_drag_unset && !(GetKeyState(VK_RBUTTON) & 0x100))
    {
        piano_roll.lv_dragging = false;
    }

    if (!piano_roll.lv_dragging)
    {
        if (prev_lv_dragging)
        {
            apply_input_buffer();
        }
        goto def;
    }

    LVHITTESTINFO lplvhtti{};
    GetCursorPos(&lplvhtti.pt);
    ScreenToClient(hwnd, &lplvhtti.pt);
    ListView_SubItemHitTest(hwnd, &lplvhtti);

    if (lplvhtti.iItem < 0 || lplvhtti.iItem >= piano_roll.current_state.inputs.size())
    {
        g_view_logger->info("[PianoRoll] iItem out of range");
        goto def;
    }

    // Case for dragging the playhead: seek to the desired frame
    if (piano_roll.lv_drag_column == 0)
    {
        if (!can_seek())
        {
            goto def;
        }

        request_playhead_seek(static_cast<size_t>(lplvhtti.iItem));
        return 0;
    }

    if (!piano_roll.readwrite)
    {
        goto def;
    }

    if (!g_config.piano_roll_constrain_edit_to_column && lplvhtti.iSubItem < 4)
    {
        goto def;
    }

    // During a drag operation, we just mutate the input vector in memory and update the listview without doing anything
    // with the core. Only when the drag ends do we actually apply the changes to the core via begin_warp_modify

    const auto column = g_config.piano_roll_constrain_edit_to_column ? piano_roll.lv_drag_column : lplvhtti.iSubItem;
    const auto new_value = piano_roll.lv_drag_unset ? 0 : piano_roll.lv_drag_initial_value;

    SetWindowRedraw(piano_roll.lv_hwnd, false);

    set_input_value_from_column_index(&piano_roll.current_state.inputs[lplvhtti.iItem], column, new_value);
    ListView_Update(hwnd, lplvhtti.iItem);

    // If we are editing a row inside the selection, we want to apply the same modify operation to the other selected
    // rows.
    if (std::ranges::find(piano_roll.current_state.selected_indicies, lplvhtti.iItem) !=
        piano_roll.current_state.selected_indicies.end())
    {
        for (const auto &i : piano_roll.current_state.selected_indicies)
        {
            set_input_value_from_column_index(&piano_roll.current_state.inputs[i], column, new_value);
            ListView_Update(hwnd, i);
        }
    }

    SetWindowRedraw(piano_roll.lv_hwnd, true);
    ++piano_roll.input_revision;
    piano_roll.inputs_different = true;

    goto def;
}

static BOOL CALLBACK set_child_font_proc(HWND hwnd, LPARAM font)
{
    SendMessage(hwnd, WM_SETFONT, (WPARAM)font, 0);
    return TRUE;
}

static BOOL CALLBACK destroy_child_proc(HWND hwnd, LPARAM)
{
    DestroyWindow(hwnd);
    return TRUE;
}

/**
 * The window procedure for the piano roll dialog.
 */
static INT_PTR CALLBACK dialog_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG: {
        // We create all the child controls here because windows dialog scaling would mess our stuff up when mixing
        // dialog manager and manual creation
        piano_roll.hwnd = hwnd;
        HotkeyTracker::attach(hwnd, "window.builtin.pianoroll");

        // Some controls don't get the font set by default, so we do it manually
        EnumChildWindows(hwnd, set_child_font_proc, SendMessage(hwnd, WM_GETFONT, 0, 0));

        const auto lv_style = WS_TABSTOP | WS_VISIBLE | WS_CHILD | LVS_REPORT | LVS_ALIGNTOP | LVS_NOSORTHEADER |
                              LVS_SHOWSELALWAYS | LVS_OWNERDATA;

        RECT grid_rect = get_window_rect_client_space(hwnd, GetDlgItem(hwnd, IDC_LIST_PIANO_ROLL));

        piano_roll.lv_hwnd = CreateWindowEx(WS_EX_CLIENTEDGE, WC_LISTVIEW, nullptr, lv_style, grid_rect.left,
            grid_rect.top, grid_rect.right - grid_rect.left, grid_rect.bottom - grid_rect.top, hwnd,
            (HMENU)IDC_PIANO_ROLL_LV, g_main_ctx.hinst, nullptr);
        SetWindowSubclass(piano_roll.lv_hwnd, list_view_proc, 0, 0);

        ListView_SetExtendedListViewStyle(
            piano_roll.lv_hwnd, LVS_EX_GRIDLINES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

        HIMAGELIST image_list = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 1, 0);
        ImageList_AddMaskedFromBitmap(image_list, g_main_ctx.hinst, IDB_CURRENT);
        ImageList_AddMaskedFromBitmap(image_list, g_main_ctx.hinst, IDB_MARKER);
        ListView_SetImageList(piano_roll.lv_hwnd, image_list, LVSIL_SMALL);

        LVCOLUMN lv_column{};
        lv_column.mask = LVCF_FMT | LVCF_WIDTH | LVCF_TEXT | LVCF_SUBITEM;
        lv_column.fmt = LVCFMT_CENTER;

        // HACK: Insert and then delete dummy column to have all columns center-aligned
        lv_column.cx = 1;
        lv_column.pszText = const_cast<LPSTR>("");
        ListView_InsertColumn(piano_roll.lv_hwnd, 0, &lv_column);

        lv_column.cx = 26;
        lv_column.pszText = const_cast<LPSTR>("");
        ListView_InsertColumn(piano_roll.lv_hwnd, 1, &lv_column);

        lv_column.cx = 65;
        lv_column.pszText = const_cast<LPSTR>("Frame");
        ListView_InsertColumn(piano_roll.lv_hwnd, 2, &lv_column);

        lv_column.cx = 40;
        lv_column.pszText = const_cast<LPSTR>("X");
        ListView_InsertColumn(piano_roll.lv_hwnd, 3, &lv_column);
        lv_column.pszText = const_cast<LPSTR>("Y");
        ListView_InsertColumn(piano_roll.lv_hwnd, 4, &lv_column);

        lv_column.cx = 30;
        for (int i = 4; i <= 16; ++i)
        {
            lv_column.pszText = const_cast<LPSTR>(get_button_name_from_column_index(i));
            ListView_InsertColumn(piano_roll.lv_hwnd, i + 1, &lv_column);
        }

        ListView_DeleteColumn(piano_roll.lv_hwnd, 0);

        // Manually call all the setup-related callbacks
        update_inputs();
        on_task_changed(g_main_ctx.core_ctx->vcr_get_task());

        const Core::CoreVCRSeekInfo info = g_main_ctx.core_ctx->vcr_get_seek_info();

        // ReSharper disable once CppRedundantCastExpression
        on_current_sample_changed(static_cast<int32_t>(info.current_sample));
        update_groupbox_status_text();

        ResizeAnchor::add_anchors(piano_roll.hwnd, {{piano_roll.lv_hwnd, ResizeAnchor::full_anchor}});

        ActionMenu::add_managed_menu(hwnd, PianoRoll::BASE + ".*", std::nullopt, PianoRoll::BASE);
        WinDarkMode::attach(hwnd);
        break;
    }
    case WM_DESTROY:
        active_session.store(0);
        piano_roll.readwrite = false;
        ActionManager::notify_enabled_changed(PianoRoll::BASE + ".*");

        EnumChildWindows(hwnd, destroy_child_proc, 0);
        piano_roll.lv_hwnd = nullptr;
        piano_roll.hwnd = nullptr;
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        break;
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDCANCEL:
            DestroyWindow(hwnd);
            break;
        default:
            break;
        }

        break;
    case WM_NOTIFY: {
        if (wParam != IDC_PIANO_ROLL_LV)
        {
            break;
        }

        switch (((LPNMHDR)lParam)->code)
        {
        case LVN_ITEMCHANGED: {
            const auto nmlv = (NMLISTVIEW *)lParam;

            if ((nmlv->uNewState ^ nmlv->uOldState) & LVIS_SELECTED)
            {
                on_piano_roll_selection_changed();
            }

            break;
        }
        case LVN_ODSTATECHANGED:
            on_piano_roll_selection_changed();
            break;
        case LVN_GETDISPINFOA:
        case LVN_GETDISPINFOW: {
            auto fill = [&](auto *plvdi) {
                if (plvdi->item.iItem < 0 || plvdi->item.iItem >= piano_roll.current_state.inputs.size())
                {
                    g_view_logger->info("[PianoRoll] iItem out of range");
                    return;
                }
                if (!(plvdi->item.mask & LVIF_TEXT)) return;

                auto input = piano_roll.current_state.inputs[plvdi->item.iItem];
                if (plvdi->item.iSubItem == 0)
                {
                    if (piano_roll.current_sample == plvdi->item.iItem)
                        plvdi->item.iImage = 0;
                    else if (piano_roll.seek_savestate_frames.contains(plvdi->item.iItem))
                        plvdi->item.iImage = 1;
                    else
                        plvdi->item.iImage = 999;
                    return;
                }

                std::string text;
                switch (plvdi->item.iSubItem)
                {
                case 1:
                    text = std::to_string(plvdi->item.iItem);
                    break;
                case 2:
                    text = std::to_string(input.x);
                    break;
                case 3:
                    text = std::to_string(input.y);
                    break;
                default: {
                    const auto value = get_input_value_from_column_index(input, plvdi->item.iSubItem);
                    text = value ? get_button_name_from_column_index(plvdi->item.iSubItem) : "";
                    break;
                }
                }
                copy_listview_text(plvdi->item.pszText, plvdi->item.cchTextMax, text);
            };

            if (((LPNMHDR)lParam)->code == LVN_GETDISPINFOA)
                fill(reinterpret_cast<NMLVDISPINFOA *>(lParam));
            else
                fill(reinterpret_cast<NMLVDISPINFOW *>(lParam));
            break;
        }

        break;
        }
    }
    default:
        break;
    }
    return FALSE;
}

static bool enabled_when_editable()
{
    return piano_roll.readwrite;
}

void PianoRoll::init()
{
    I18n::get().add(BASE, "Piano Roll", "en-us");
    I18n::get().add(BASE + ".edit", "Edit", "en-us");
    I18n::get().add(COPY, "Copy", "en-us");
    I18n::get().add(PASTE, "Paste", "en-us");
    I18n::get().add(UNDO, "Undo", "en-us");
    I18n::get().add(REDO, "Redo", "en-us");
    I18n::get().add(INSERT_FRAME, "Insert Frame", "en-us");
    I18n::get().add(CLEAR, "Clear", "en-us");
    I18n::get().add(DELETE, "Delete", "en-us");

    ActionManager::add({.path = PianoRoll::COPY,
        .on_press = [](const auto &...) { copy_inputs(); },
        .get_enabled = enabled_when_editable});
    ActionManager::add({.path = PianoRoll::PASTE,
        .on_press = [](const auto &...) { paste_inputs(false); },
        .get_enabled = enabled_when_editable,
        .has_separator = true});
    ActionManager::add(
        {.path = PianoRoll::UNDO, .on_press = [](const auto &...) { undo(); }, .get_enabled = enabled_when_editable});
    ActionManager::add({.path = PianoRoll::REDO,
        .on_press = [](const auto &...) { redo(); },
        .get_enabled = enabled_when_editable,
        .has_separator = true});
    ActionManager::add({.path = PianoRoll::CLEAR,
        .on_press = [](const auto &...) { clear_inputs_in_selection(); },
        .get_enabled = enabled_when_editable});
    ActionManager::add({.path = PianoRoll::DELETE,
        .on_press = [](const auto &...) { delete_inputs_in_selection(); },
        .get_enabled = enabled_when_editable});
    ActionManager::add({.path = PianoRoll::INSERT_FRAME,
        .on_press = [](const auto &...) { insert_frames(1); },
        .get_enabled = enabled_when_editable});

    subscribe_on_ui<Messenger::Message::ConfigLoaded>([] {
        update_can_modify_inputs();
        update_groupbox_status_text();
    });
    subscribe_on_ui<Messenger::Message::TaskChanged>(on_task_changed);
    subscribe_on_ui<Messenger::Message::CurrentSampleChanged>(on_current_sample_changed);
    subscribe_on_ui<Messenger::Message::InputApplied>(
        [](std::pair<uint8_t, Core::CoreButtons> data) { apply_input(data); });
    subscribe_on_ui<Messenger::Message::UnfreezeCompleted>(on_unfreeze_completed);
    subscribe_on_ui<Messenger::Message::WarpModifyStatusChanged>(on_warp_modify_status_changed);
    subscribe_on_ui<Messenger::Message::SeekCompleted>(on_seek_completed);
    subscribe_on_ui<Messenger::Message::SeekSavestateChanged>(on_seek_savestate_changed);
    subscribe_on_ui<Messenger::Message::EmuPausedChanged>(on_emu_paused_changed);
}

void PianoRoll::show()
{
    if (piano_roll.hwnd)
    {
        BringWindowToTop(piano_roll.hwnd);
        return;
    }

    piano_roll = {};
    active_session.store(++next_session);

    piano_roll.hwnd = CreateDialog(g_main_ctx.hinst, MAKEINTRESOURCE(IDD_PIANO_ROLL), g_main_ctx.hwnd, dialog_proc);
    if (!piano_roll.hwnd) active_session.store(0);
    ShowWindow(piano_roll.hwnd, SW_SHOW);
}

HWND PianoRoll::hwnd()
{
    return piano_roll.hwnd;
}
